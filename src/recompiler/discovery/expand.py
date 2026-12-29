"""Append bounded connected map regions without recompiling retained native units."""
import argparse
import copy
from collections import deque
import gzip
import json
from pathlib import Path
from roots import ROOT,read,jsonl,identity,digest,physical,verify_build
from map import Walker,decoder,constant_walk,exact_constants
from sh4 import decode
from graph import build,emit
from graph_split import slot_source,delay_slot_pairs,cmake_sources
from live_pilot import emit_static
from live import emit_control
from driving_fast import refresh_hooks
from dream_live.fp import descriptor,generate as generate_fp


def select(nodes,roots,admitted,fp_ops,limit,*,deferred=()):
    """Traverse checked map edges; gaps stay explicit and slots are atomic."""
    pending=deque(roots);seen=set();selected=set();gaps=[]
    def acceptable(pc,slot=False):
        n=nodes.get(pc)
        if not n or n.get('classification') or pc in deferred:return False
        i=decode(pc,n['opcode'],host=True)
        return i.kind!='unsupported' and (i.kind!='external_fp' or i.op in fp_ops) and (
            not slot or (i.flow=='linear' and i.kind not in ('pcload','mova')))
    while pending and len(selected)<limit:
        pc=pending.popleft()
        if pc in seen:continue
        seen.add(pc)
        if not acceptable(pc):
            gaps.append(dict(pc=pc,reason='unmapped_or_unsupported'));continue
        node=nodes[pc];i=decode(pc,node['opcode'],host=True)
        needed={pc} if pc not in admitted else set()
        if i.delayed:
            if not acceptable(pc+2,True):
                gaps.append(dict(pc=pc,reason='unsupported_delay_slot'));continue
            if pc+2 not in admitted:needed.add(pc+2)
        if len(selected)+len(needed-selected)>limit:
            gaps.append(dict(pc=pc,reason='batch_limit'));continue
        selected.update(needed)
        # Direct transfers and their continuations are preferred. Existing
        # locations remain traversable so the batch fills surrounding holes.
        for kind,target,evidence in node.get('edges',[]):
            if target is not None and kind!='delay_slot':pending.append(target)
    return sorted(selected),gaps,sorted(set(pending)-seen)


def captured_seeds(events,nodes,admitted):
    """Retained block bytes are candidate evidence, never execution proof."""
    candidates=set()
    for e in events:
        if e['type']!='compiled' or e['mmu']:continue
        pc=physical(e['pc'])
        if pc is None:continue
        data=bytes.fromhex(e['source_hex'])
        if len(data)&1:raise ValueError('Odd captured instruction span')
        for off in range(0,len(data),2):
            p=pc+off;n=nodes.get(p)
            if p not in admitted and n and not n.get('classification') and n['opcode']==int.from_bytes(data[off:off+2],'little'):
                candidates.add(p)
    return sorted(candidates)


def checked_coverage(events):
    """Require a closed byte-bearing capture before selecting observed roots."""
    if (not events or events[0].get('type')!='header' or events[0].get('schema')!=2
        or events[0].get('mode')!='dynarec_block_entry' or events[0].get('backend')!='x64'
        or events[-1].get('type')!='end'):
        raise ValueError('Incomplete or unsupported coverage capture')
    end=events[-1]
    if any(end.get(k)!=0 for k in ('compile_drops','source_drops')) or end.get('snapshot_failed') is not False:
        raise ValueError('Coverage lost instruction bytes')
    missing=[e for e in events if e['type']=='compiled' and not e.get('source_hex')]
    # HLE BIOS entry at a0000000 has no RAM bytes and cannot seed game code.
    # Missing source inside canonical main RAM remains an error.
    if len(missing)!=end.get('missing_source_blocks') or any(physical(e['pc']) is not None for e in missing):
        raise ValueError('Coverage lost RAM instruction bytes')
    if sum(e['type']=='compiled' for e in events)!=end.get('compiled'):
        raise ValueError('Coverage block count differs')
    return events


def validate_constant_image(image,regions,constant,base):
    """A flat constant-pass view may contain only byte-matched mapped regions."""
    if physical(base)!=base or not constant or len(constant)&1:
        raise ValueError('Invalid constant image mapping')
    covered=[]
    for region in regions:
        first=max(base,region['physical'])
        last=min(base+len(constant),region['physical']+region['size'])
        if first>=last:continue
        offset=region['file_offset']+first-region['physical']
        if constant[first-base:last-base]!=image[offset:offset+last-first]:
            raise ValueError('Constant image differs from mapped bytes')
        covered.append((first,last))
    end=base
    for first,last in sorted(covered):
        if first>end:raise ValueError('Unmapped bytes in constant image')
        end=max(end,last)
    if end!=base+len(constant):raise ValueError('Unmapped bytes in constant image')
    return tuple(r['id'] for r in regions
                 if base<=r['physical'] and r['physical']+r['size']<=end)


def discover_frontier(nodes,image,regions,table,stop,literals,limit=8192,
                      constants=None,supplemental=(),prior_roots=(),candidate_roots=(),constant_regions=('main',)):
    """Extend a stopped PC and explicit candidate seeds with the pinned walker."""
    pc=physical(stop['pc'])
    if stop['reason']!='untranslated_pc' or stop['after_fetch'] or pc is None:
        raise ValueError('Expected a canonical, unfetched translation frontier')
    decoded=Walker(image,regions,table,[]).decode(pc)
    if not decoded or decoded['opcode']!=stop['opcode']:
        raise ValueError('Stopped opcode differs from mapped executable bytes')
    if pc in nodes:raise ValueError('Frontier is already mapped')
    if len(set(candidate_roots))>64 or any(physical(p)!=p for p in candidate_roots):
        raise ValueError('Expected at most 64 canonical candidate roots')
    return discover_roots(nodes,image,regions,table,{pc,*prior_roots,*candidate_roots},literals,
                          limit,constants,supplemental,constant_regions)


def discover_roots(nodes,image,regions,table,roots,literals,limit=8192,
                   constants=None,supplemental=(),constant_regions=('main',)):
    """Use the existing walker; original map entries remain authoritative."""
    retained={p:n for p,n in nodes.items() if p not in supplemental}
    roots=[dict(physical=p) for p in sorted(set(roots))]
    def factory():
        walker=Walker(image,regions,table,roots,limit=len(nodes)+limit,constant_regions=constant_regions)
        # The original audited map stays authoritative. Revisit supplementary
        # roots together so their literal calls are discovered in one batch.
        walker.nodes={p:dict(n,normal_entry=True) for p,n in retained.items()}
        return walker
    walker=factory()
    # Existing nodes terminate this walk; their classifications and edge evidence
    # remain authoritative. No speculative indirect targets are introduced.
    walker=constant_walk(factory,constants,retained) if constants else walker.walk()
    added={p:n for p,n in walker.nodes.items() if p not in retained}
    occupied=set(literals)
    for start,width in walker.literals:
        occupied.update(range(start,start+width,2))
    for p,n in added.items():
        if p in occupied:n['classification']='literal_code_overlap'
        if p in nodes and (n['opcode']!=nodes[p]['opcode'] or n.get('classification')!=nodes[p].get('classification')):
            raise ValueError('Changed previously mapped supplementary bytes/classification')
    if set(supplemental)-added.keys():raise ValueError('Lost supplementary map locations')
    return added,list(walker.gaps.values())


def linear_variants(report,nodes,image,regions,table,admitted,limit=64):
    """Admit a byte-mapped alternate linear prefix at an observed stale guard."""
    stop=report['stop'];pc=physical(stop['pc'])
    if (report['policy']!='strict' or not report['armed'] or report['stale']!=1 or report['declined']
        or stop['reason']!='changed_opcode' or not stop['after_fetch'] or pc is None
        or pc not in admitted or admitted[pc]==stop['opcode']):
        raise ValueError('Expected one fetched byte-version boundary')
    reader=Walker(image,regions,table,[]);result=[]
    while pc in admitted and len(result)<limit:
        node=nodes.get(pc);decoded=reader.decode(pc)
        if not node or node.get('classification') or not decoded or decoded['opcode']!=node['opcode']:
            raise ValueError('Unverified variant bytes')
        op=node['opcode'];ins=decode(pc,op,host=True)
        if not result and op!=stop['opcode']:raise ValueError('Stopped variant differs from mapped bytes')
        if op==admitted[pc]:break
        if ins.flow!='linear' or ins.kind in ('unsupported','external_fp','hle_service','ldc_sr') or node.get('slots'):
            if not result:raise ValueError('Unsupported variant boundary')
            break
        result.append((pc,op));pc+=2
    if not result:raise ValueError('No verified linear variant')
    return result


def literal_load(reader,pc,n):
    if n.get('classification') or not n.get('normal_entry') or n.get('slots'):return None
    if n['opcode']>>12!=13:return None
    i=reader.decode(pc)
    if not i or i['opcode']!=n['opcode']:raise ValueError('Candidate reader bytes differ')
    address=i['target'];region=reader.region(address,4)
    if region is None:return None
    offset=region['file_offset']+address-region['physical']
    value=int.from_bytes(reader.image[offset:offset+4],'little')
    return dict(reader=pc,literal=address,value=value,target=physical(value))


def registration_readers(nodes,image,regions,table,roots,functions):
    """Find mapped sibling loads around references to the requested callbacks.

    Heuristic extents only choose already mapped readers, never instruction
    bytes to admit. This captures registration routines retained in the original
    map, while avoiding an unbounded scan of every pointer-shaped game value.
    """
    reader=Walker(image,regions,table,[]);scopes=[]
    spans=[(physical(int(f['entry'],16)),physical(int(f['end'],16))) for f in functions]
    for pc,n in sorted(nodes.items()):
        ref=literal_load(reader,pc,n)
        if not ref or ref['target'] not in roots:continue
        for first,last in spans:
            if first is not None and last is not None and first<=pc<last and last-first<=16384:
                scopes.append(dict(**ref,candidate_first=first,candidate_last=last))
    readers={pc:n for pc,n in nodes.items() if any(s['candidate_first']<=pc<s['candidate_last'] for s in scopes)}
    if len(readers)>8192:raise ValueError('Registration reader limit reached')
    return readers,scopes


def discover_literal_callbacks(nodes,image,regions,table,functions,literals,
                               supplemental,prior_roots,constants=None,limit=8192,readers=(),constant_regions=('main',)):
    """Opt-in candidate seeds from literal loads, never asserted control edges.

    Only mapped supplementary code and explicit mapped readers are searched. The pinned function experiment
    corroborates each entry; its speculative extents do not admit instructions.
    Every new region still goes through the decoder/walker and byte guards.
    """
    original_count=len(nodes);current=dict(nodes);extra=dict(supplemental)
    roots=set(prior_roots);evidence=[];gaps=[]
    reader=Walker(image,regions,table,[])
    for _ in range(16):
        found=[]
        for pc,n in sorted((dict(readers)|extra).items()):
            ref=literal_load(reader,pc,n)
            if not ref:continue
            target=ref['target']
            if target not in functions or target in current or target in literals:continue
            if target is None or target&1 or reader.decode(target) is None:continue
            found.append(ref)
        if not found:return extra,evidence,gaps
        evidence.extend(found);roots.update(e['target'] for e in found)
        if len({e['target'] for e in evidence})>64:raise ValueError('Literal candidate limit reached')
        extra,gaps=discover_roots(current,image,regions,table,roots,literals,
            original_count+limit-len(current),constants,extra,constant_regions)
        current.update(extra)
    raise ValueError('Literal candidate discovery did not converge')


def append_graph(old,new):
    """Keep previously compiled unit numbers/bodies stable across expansions."""
    result=copy.deepcopy(old);bo=len(old['blocks']);uo=len(old['units'])
    old_pcs={pc for b in old['blocks'] for pc in b['locations']}
    new_pcs={pc for b in new['blocks'] for pc in b['locations']}
    if old_pcs&new_pcs:raise ValueError('Overlapping expansion graphs')
    for block in new['blocks']:
        result['blocks'].append(dict(copy.deepcopy(block),unit=block['unit']+uo))
    result['units'] += [[j+bo for j in group] for group in new['units']]
    result['functions'] += [dict(copy.deepcopy(f),blocks=[j+bo for j in f['blocks']]) for f in new['functions']]
    result['unresolved'] += new['unresolved'];result['locations']+=new['locations']
    for b in result['blocks']:
        for e in b['edges']:e['admitted']=e['target'] in old_pcs or e['target'] in new_pcs
    result['partition_policy']='append_only_units; candidate_function_bodies_are_per_batch'
    return result


def generate(directory,output,roots,limit,resume_pending=False,race_coverage=False,frontier=None,coverage_path=None,literal_callbacks=False,fp_kernels=False,variant_frontier=None,*,deferred=(),candidate_scan=None,helper_build=None):
    summary=read(directory/'map-summary.json')
    for name,sha in summary['outputs'].items():
        if digest(directory/name)!=sha:raise ValueError('Changed discovery map')
    inputs=read(directory/'manifest.json');image=ROOT/inputs['image']['path']
    if identity(image)!=inputs['image']:raise ValueError('Changed executable bytes')
    nodes={n['pc']:n for n in jsonl(directory/'code-map.jsonl.gz')}
    original_identity=read(output/'generation.json')['original_generation']
    if identity(ROOT/original_identity['path'])!=original_identity:raise ValueError('Changed retained generation')
    original=read(ROOT/original_identity['path'])
    base=dict(original['locations'])
    record_path=output/'expansion.json'
    prior=read(record_path) if record_path.exists() else None
    extra={};discovery_evidence=[];candidate_evidence=[];candidate_gaps=[];registration_scopes=[]
    if prior and prior.get('extra_map'):
        meta=prior['extra_map']
        if identity(ROOT/meta['path'])!=meta:raise ValueError('Changed supplementary map')
        supplement=read(ROOT/meta['path'])
        extra={n['pc']:n for n in supplement['nodes']}
        discovery_evidence=supplement['evidence']
        candidate_evidence=supplement.get('literal_candidates',[])
        candidate_gaps=supplement.get('candidate_gaps',[])
        registration_scopes=supplement.get('registration_scopes',[])
        if extra.keys()&nodes.keys():raise ValueError('Supplement overwrites original map')
        nodes.update(extra)
    if frontier and variant_frontier:raise ValueError('Choose one frontier kind')
    if candidate_scan and (roots or frontier or literal_callbacks or variant_frontier):
        raise ValueError('Candidate discovery requires an independent scan')
    if frontier or literal_callbacks or variant_frontier or candidate_scan:
        helper=ROOT/'build/recomp/static-analysis/Release/f355_analysis.exe'
        archived=directory/'f355_analysis-build.json'
        helper_meta=verify_build(helper_build or archived,helper)
        if helper_build and helper_meta['sources']!=read(archived)['sources']:
            raise ValueError('Rebuilt decoder sources differ from the discovery map')
        if helper_meta['upstream']!=summary['upstream']:raise ValueError('Decoder revision differs')
        literals={p for row in jsonl(directory/'literals.jsonl') for p in range(row['pc'],row['pc']+row['size'],2)}
        table=decoder(helper);image_bytes=image.read_bytes()
        constant_image=image;constant_base=0xc010000;constant_regions=('main',)
        if mapping:=inputs.get('constant_mapping'):
            constant_image=ROOT/mapping['image']['path'];constant_base=mapping['physical']
            if identity(constant_image)!=mapping['image']:raise ValueError('Changed constant image')
            constant_regions=validate_constant_image(image_bytes,inputs['regions'],constant_image.read_bytes(),constant_base)
        constants=lambda queries:exact_constants(helper,constant_image,queries,constant_base)
    if candidate_scan:
        reader=Walker(image_bytes,inputs['regions'],table,[])
        prior_locations=dict(prior['locations']) if prior else {}
        revisit=[p for e in discovery_evidence for p in [e['root'],*e.get('candidate_roots',[])]]
        revisit.extend(e['target'] for e in candidate_evidence)
        start_size=len(nodes)
        def walk(seeds):
            if not 1<=len(seeds)<=512 or any(physical(p)!=p for p in seeds):
                raise ValueError('Expected 1 to 512 canonical scan roots')
            added,gaps=discover_roots(nodes,image_bytes,inputs['regions'],table,seeds+revisit,literals,
                limit-(len(nodes)-start_size),constants,extra,constant_regions)
            new_keys=added.keys()-nodes.keys()
            extra.update(added);nodes.update(added)
            return new_keys,gaps
        roots,proof,new_gaps=candidate_scan(reader,nodes,base|prior_locations,literals,summary,output,walk)
        count=len(nodes)-start_size
        discovery_evidence.append(dict(scan=identity(proof),root=roots[0],candidate_roots=roots[1:],
            helper=identity(helper),added=count,revisited=len(extra)-count,gaps=new_gaps))
    if frontier:
        report=read(frontier)
        if report['policy']!='strict' or not report['armed'] or report['stale'] or report['declined']:
            raise ValueError('Frontier must come from an unchanged strict native run')
        stop=report['stop']
        if physical(stop['pc']) not in roots:raise ValueError('Frontier is not an explicit root')
        added,discovery_gaps=discover_frontier(nodes,image_bytes,inputs['regions'],table,stop,literals,
            constants=constants,supplemental=extra,
            prior_roots=[e['root'] for e in discovery_evidence]+[p for e in discovery_evidence for p in e.get('candidate_roots',[])]+[e['target'] for e in candidate_evidence],
            candidate_roots=[p for p in roots if p!=physical(stop['pc'])],constant_regions=constant_regions)
        newly_mapped=sum(p not in nodes for p in added)
        revisited=len(added)-newly_mapped
        extra.update(added);nodes.update(added)
        discovery_evidence.append(dict(report=identity(frontier),root=physical(stop['pc']),opcode=stop['opcode'],
            candidate_roots=sorted(set(roots)-{physical(stop['pc'])}),
            helper=identity(helper),added=newly_mapped,revisited=revisited,gaps=discovery_gaps))
    if literal_callbacks:
        heuristic=summary['heuristic_reference'];path=ROOT/heuristic['path']
        if digest(path)!=heuristic['sha256']:raise ValueError('Changed candidate function reference')
        function_records=read(path)['functions']
        functions={physical(int(f['entry'],16)) for f in function_records}
        readers,scopes=registration_readers(nodes,image_bytes,inputs['regions'],table,set(roots),function_records)
        registration_scopes += [s for s in scopes if s not in registration_scopes]
        extra,candidates,candidate_gaps=discover_literal_callbacks(nodes,image_bytes,inputs['regions'],table,
            functions,literals,extra,[e['root'] for e in discovery_evidence]+[e['target'] for e in candidate_evidence],constants,readers=readers,constant_regions=constant_regions)
        nodes.update(extra)
        candidate_evidence += [dict(e,heuristic_reference=identity(path)) for e in candidates]
    previous=dict(prior['locations']) if prior else {}
    variants=dict(prior.get('variants',[])) if prior else {}
    variant_evidence=list(prior.get('variant_evidence',[])) if prior else []
    if variant_frontier:
        report=read(variant_frontier)
        if physical(report['stop']['pc']) not in roots:raise ValueError('Variant frontier is not an explicit root')
        candidates=linear_variants(report,nodes,image_bytes,inputs['regions'],table,base|previous)
        for pc,op in candidates:
            if pc in variants and variants[pc]!=op:raise ValueError('Changed retained alternate bytes')
            variants[pc]=op
        variant_evidence.append(dict(report=identity(variant_frontier),inputs=identity(directory/'manifest.json'),locations=candidates))
    manifest=read(output/'sources.json')
    for item in manifest['files']:
        if identity(ROOT/item['path'])!=item:raise ValueError('Changed generated source: '+item['path'])
    coverage=None;race_seeds=[]
    if race_coverage:
        coverage=next(c for c in inputs['captures'] if 'coverage-first-race/' in c['path'])
        if identity(ROOT/coverage['path'])!=coverage:raise ValueError('Changed first-race capture')
        race_seeds=captured_seeds(jsonl(ROOT/coverage['path']),nodes,base.keys()|previous.keys())
    if coverage_path is not None:
        if race_coverage:raise ValueError('Choose one coverage source')
        coverage=identity(coverage_path)
        race_seeds=captured_seeds(checked_coverage(jsonl(coverage_path)),nodes,base.keys()|previous.keys())
    # A frontier walk revisits earlier supplementary roots and can resolve new
    # calls from them. Admit those connected paths in this bounded batch too,
    # rather than waiting for a later strict stop at an already mapped target.
    connected_roots=([e['root'] for e in discovery_evidence]+
        [p for e in discovery_evidence for p in e.get('candidate_roots',[])]) if frontier else []
    seeds=list(dict.fromkeys(roots+connected_roots+([e['target'] for e in candidate_evidence] if literal_callbacks else [])+
        race_seeds+(prior['pending'] if prior and resume_pending else [])))
    retained_fp=read(ROOT/'private/recomp/live-v8-split/fp.json')
    fp_ops=set(retained_fp['opcode_list']);supplemental_fp=None
    if prior and prior.get('supplemental_fp'):
        supplemental_fp=prior['supplemental_fp']
        if identity(ROOT/supplemental_fp['path'])!=supplemental_fp:raise ValueError('Changed supplemental FP metadata')
        fp_ops.update(read(ROOT/supplemental_fp['path'])['opcode_list'])
    if fp_kernels:
        fp_ops.update(n['opcode'] for n in nodes.values() if descriptor(n['opcode']))
    locations,gaps,pending=select(nodes,seeds,base.keys()|previous.keys(),fp_ops,limit,deferred=deferred)
    old_pairs=sorted(previous.items())
    previous.update((pc,nodes[pc]['opcode']) for pc in locations)
    pairs=sorted(previous.items())
    needed_fp={op for pc,op in pairs if decode(pc,op,host=True).kind=='external_fp'}-set(retained_fp['opcode_list'])
    if needed_fp:
        emitter=ROOT/'build/recomp/dream-fp-emitter/Release/f355_fp_emit.exe'
        emitter_build=verify_build(emitter.parent.parent/'build.json',emitter)
        if emitter_build['upstream']!=retained_fp['upstream']:raise ValueError('FP emitter differs from retained pin')
        if not supplemental_fp or set(read(ROOT/supplemental_fp['path'])['opcode_list'])!=needed_fp:
            generate_fp(needed_fp,output,emitter,source_name='fp-extra.cpp')
        supplemental_fp=identity(output/'fp.json')
    if prior:
        graph_path=output/'expansion-graph.json.gz';old_graph=json.loads(gzip.decompress(graph_path.read_bytes()))
        if prior.get('graph'):
            if identity(graph_path)!=prior['graph']:raise ValueError('Changed expansion graph')
        elif old_graph!=build(nodes,old_pairs):raise ValueError('Legacy expansion graph differs')
        graph=append_graph(old_graph,build(nodes,[(pc,nodes[pc]['opcode']) for pc in locations]))
    else:graph=build(nodes,pairs)
    if not pairs:raise ValueError('No additional supported map locations')
    fast_record=output/'driving-fast.json'
    retained_hooks=set(read(fast_record)['hooks']) if fast_record.exists() else set()
    def write(name,lines,opcodes=(),namespace='f355static::detail::expansion'):
        opcodes=sorted(set(opcodes))
        declarations=['namespace dream::gen {']+[f'void f355_fp_{op:04x}(dream::sh4::Ctx&,dream::Memory&);' for op in opcodes if decode(0,op,host=True).kind=='external_fp']+['}']
        definitions=[emit_control(op) if decode(0,op,host=True).flow!='linear' else emit_static(op) for op in opcodes if op!=0x002b]
        content='\n'.join(['// Private generated game code. Do not distribute.','#include "debug/f355_static_impl.h"']+declarations+[f'namespace {namespace} {{']+definitions+lines+['}',''])
        # Apply retained hooks before comparing/publishing. Removing them here
        # and restoring them in driving_fast needlessly changes every shard's
        # timestamp, causing a rebuild even when its final bytes are identical.
        if name.startswith('expansion-'):content=refresh_hooks(content,retained_hooks)
        path=output/name
        if not path.exists() or path.read_text()!=content:path.write_text(content)
        return identity(path)
    added=[]
    for start in range(0,len(graph['units']),128):
        indices=range(start,min(start+128,len(graph['units'])))
        operations=[previous[pc] for u in indices for j in graph['units'][u] for pc in graph['blocks'][j]['locations']]
        lines=emit(graph,pairs,indices,False,False)
        for u in indices:
            for direct in ('false','true'):
                for linked in ('false','true'):lines.append(f'template u32 unit_{u}<{direct},{linked}>(Execution&);')
        added.append(write(f'expansion-{start//128:03}.cpp',lines,operations))
    lines=[f'template<bool Direct,bool Linked> u32 unit_{u}(Execution&);' for u in range(len(graph['units']))]
    lines+=emit(graph,pairs,[],True,True)
    lines+=['} namespace f355static::detail {',
        'bool expandedContains(u32 pc) { return expansion::contains(pc); }',
        'u32 expandedDispatch(Execution& b,bool direct) { return direct?expansion::generated<true>(b):expansion::generated<false>(b); }']
    added.append(write('expansion-dispatch.cpp',lines))
    if variants:
        lines=['bool step(Execution& b,u16 opcode,bool direct) { switch((b.ctx.pc-2)&0x1fffffffu) {']
        for pc,op in sorted(variants.items()):
            lines += [f'case 0x{pc:x}: if(opcode!=0x{op:04x}) return false;',
                f'if(direct) b.apply<true>(opcode,op_{op:04x}<true>); else b.apply<false>(opcode,op_{op:04x}<false>); return true;']
        lines += ['default:return false; }}',
            'static const bool registered=[] { variantStep=step; return true; }();']
        added.append(write('expansion-variants.cpp',lines,variants.values(),namespace='f355static::detail::variants'))
    # Slot dispatch must also accept slots reached from retained parent units.
    union=sorted((base|previous).items())
    slots=delay_slot_pairs(union)
    write('slots.cpp',slot_source(slots),[op for pc,op in slots if decode(pc,op,host=True).flow=='linear'],namespace='f355static::detail')
    dispatch=output/'dispatch.cpp';text=dispatch.read_text()
    if not prior:
        old='bool contains(u32 pc) { return graphUnit(pc)!=0; }'
        new='bool expandedContains(u32); u32 expandedDispatch(Execution&,bool);\nbool contains(u32 pc) { return graphUnit(pc)!=0 || expandedContains(pc); }'
        wrapper='u32 generatedDispatch(Execution& b,bool direct) { return direct?generated<true>(b):generated<false>(b); }'
        replacement='u32 generatedDispatch(Execution& b,bool direct) { if(!graphUnit(b.ctx.pc&0x1fffffffu)) return expandedDispatch(b,direct); return direct?generated<true>(b):generated<false>(b); }'
        if text.count(old)!=1 or text.count(wrapper)!=1:raise ValueError('Unexpected base dispatcher')
        dispatch.write_text(text.replace(old,new).replace(wrapper,replacement))
    files=[identity(ROOT/p['path']) for p in manifest['files'] if not Path(p['path']).name.startswith('expansion-')]+added
    if supplemental_fp and not any(Path(p['path']).name=='fp-extra.cpp' for p in files):files.append(identity(output/'fp-extra.cpp'))
    (output/'sources.json').write_text(json.dumps(dict(schema=1,files=files),indent=2)+'\n')
    (output/'kernel.inc').write_text('// Split native graph: '+identity(output/'sources.json')['sha256']+'\n')
    cmake=cmake_sources(files)
    path=output/'kernel.inc.sources.cmake'
    if path.read_text()!=cmake:path.write_text(cmake)
    generation=read(output/'generation.json');generation.update(generated=identity(output/'kernel.inc'),manifest=identity(output/'sources.json'),sources=len(files),locations=len(union))
    (output/'generation.json').write_text(json.dumps(generation,indent=2)+'\n')
    record=dict(schema=1,map=identity(directory/'code-map.jsonl.gz'),image=identity(image),roots=sorted(set((prior['roots'] if prior else [])+roots)),
        locations=pairs,added=len(locations),units=len(graph['units']),gaps=gaps,pending=pending,resumed_pending=resume_pending,
        coverage=coverage,coverage_seed_count=len(race_seeds),
        variants=sorted(variants.items()),variant_evidence=variant_evidence,
        limits=['Map byte identity and candidate reachability only; strict execution and oracle comparison establish native correctness.'])
    if supplemental_fp:record['supplemental_fp']=supplemental_fp
    if extra:
        path=output/'expansion-map.json'
        path.write_text(json.dumps(dict(schema=1,nodes=[extra[p] for p in sorted(extra)],evidence=discovery_evidence,
            literal_candidates=candidate_evidence,candidate_gaps=candidate_gaps,
            registration_scopes=registration_scopes),indent=2)+'\n')
        record['extra_map']=identity(path)
    record['discovery_inputs']=identity(directory/'manifest.json')
    with (output/'expansion-graph.json.gz').open('wb') as raw:
        with gzip.GzipFile(filename='',fileobj=raw,mode='wb',mtime=0) as stream:
            stream.write(json.dumps(graph,separators=(',',':')).encode())
    record['graph']=identity(output/'expansion-graph.json.gz')
    record_path.write_text(json.dumps(record,indent=2)+'\n')
    print(json.dumps(dict(added=len(locations),total_added=len(pairs),units=len(graph['units']),gaps=len(gaps),pending=len(pending))))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--directory',type=Path,default=ROOT/'private/recomp/static-v1',
        help='Audited discovery inputs; an optional byte-checked constant_mapping can cover additional executable images')
    p.add_argument('--root',type=lambda s:int(s,0),action='append',required=True,
        help='Explicit admission root; with --frontier, additional roots are separately recorded discovery candidates')
    p.add_argument('--limit',type=int,default=8192)
    p.add_argument('--resume-pending',action='store_true',help='Seed the saved connected frontier after explicit roots')
    p.add_argument('--race-coverage',action='store_true',help='Prioritize byte-matched candidates in the retained first-race capture')
    p.add_argument('--coverage',type=Path,help='Closed coverage-events.jsonl from a later route; only audited map-byte matches become candidate seeds')
    p.add_argument('--frontier',type=Path,help='Strict static-report.json for a new byte-matched executable-map root')
    p.add_argument('--literal-callbacks',action='store_true',help='Bounded supplementary literal-load candidate entries corroborated by the pinned function experiment; not observed control edges')
    p.add_argument('--fp-kernels',action='store_true',help='Emit missing FP encodings in this bounded batch with the pinned emitter, preserving live-v8-split')
    p.add_argument('--variant-frontier',type=Path,help='Strict fetched stale guard; admit its byte-verified alternate linear prefix')
    a=p.parse_args()
    if not 1<=a.limit<=65536:raise ValueError('Invalid batch limit')
    generate(a.directory.resolve(),ROOT/'private/recomp/static-v1/feasibility/generated',a.root,a.limit,a.resume_pending,a.race_coverage,a.frontier,a.coverage,a.literal_callbacks,a.fp_kernels,a.variant_frontier)
