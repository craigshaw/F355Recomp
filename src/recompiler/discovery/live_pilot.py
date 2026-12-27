"""Emit a small live Flycast kernel from the verified static map; no new decoder."""
import argparse
import json
import sys
from pathlib import Path
from roots import ROOT, digest, identity, jsonl, read
sys.path.insert(0, str(ROOT / 'src/recompiler'))
from live import emit, emit_control
from sh4 import decode
from dream_live.fp import descriptor
from pilot import function_graph
from call_chain import prove, boot_prefix


def emit_static(op, *, native=False, guarded=False):
    i=decode(0,op,host=True)
    body=None
    if i.kind=='external_fp':
        if guarded:
            return f'''static Result op_{op:04x}(State& s, Memory&, bool) {{
    s.requireFp();
    return !s.ctx.direct && s.ctx.backend.floating<0x{op:04x}>() ? Result::Applied : Result::Memory;
}}'''
        kind,n,m=descriptor(op)
        return f'''template<bool Direct>
static Result op_{op:04x}(State& s, Memory<Direct>&, bool delay) {{
    if (s.ctx.sr.FD) throw SH4ThrownException(s.pc-2,Sh4Ex_FpuDisabled);
    if constexpr(Direct) return Result::Memory;
    f355aot::Memory memory{{false}};
    return f355fp::execute(s,memory,dream::gen::f355_fp_{op:04x},{{f355fp::Kind::{kind},{n},{m}}},true);
}}'''
    if i.kind in ('frchg','fschg'):
        body=f'''if (s.ctx.sr.FD) throw SH4ThrownException(s.pc-2,Sh4Ex_FpuDisabled);
    s.ctx.fpscr.full^=0x{0x200000 if i.kind=='frchg' else 0x100000:x}u;
    Sh4Context::UpdateFPSCR(&s.ctx);'''
        if native:body=f's.cpu.toggleFp(0x{0x200000 if i.kind=="frchg" else 0x100000:x}u);'
    if i.kind=='trapa':
        body=f'debugger::debugTrap(Sh4Ex_Trap); CCN_TRA={i.imm*4}u; Do_Exception(s.ctx.pc,Sh4Ex_Trap);'
    if i.kind=='hle_service':
        body='''const u32 site=(s.pc-2)&0x1fffffffu;
    if (site!=0x0c001000u && site!=0x0c001004u && site!=0x0c001006u && site!=0x0c001008u) return Result::Memory;
    reios_trap(&s.ctx,0x085b); ++biosServices;'''
    if i.kind=='cmpstr':
        body=f'const u32 x=s.r[{i.n}]^s.r[{i.m}]; s.set_t(!(x&255u)||!(x&0xff00u)||!(x&0xff0000u)||!(x&0xff000000u));'
    registers={'stc_sgr':f's.r[{i.n}]=s.ctx.sgr;',
               'ldc_ssr':f's.ctx.ssr=s.r[{i.n}];','ldc_spc':f's.ctx.spc=s.r[{i.n}];',
               'ldc_gbr':f's.ctx.gbr=s.r[{i.n}];'}
    if i.kind in registers: body=registers[i.kind]
    if i.kind=='negc':
        body=f'const u64 value=u64(s.r[{i.m}])+s.t(); s.r[{i.n}]=0u-u32(value); s.set_t(value!=0);'
    if i.kind=='shad':
        body=f'''const u32 count=s.r[{i.m}], value=s.r[{i.n}];
    s.r[{i.n}]=!(count&0x80000000u)?value<<(count&31u):
        !(count&31u)?u32(signed32(value)>>31):u32(signed32(value)>>((~count&31u)+1u));'''
    if i.kind in ('rotcl','rotcr','rotr'):
        value=f's.r[{i.n}]'
        body=f'const u32 value={value}, t=s.t(); '+(f'{value}=(value<<1)|t; s.set_t(value>>31);' if i.kind=='rotcl' else f'{value}=(value>>1)|(({"value&1u" if i.kind=="rotr" else "t"})<<31); s.set_t(value&1u);')
    if i.kind=='mulsw': body=f's.ctx.mac.l=u32(signed32(sext(s.r[{i.n}],16))*signed32(sext(s.r[{i.m}],16)));'
    if i.kind=='muluw': body=f's.ctx.mac.l=(s.r[{i.n}]&65535u)*(s.r[{i.m}]&65535u);'
    if i.kind=='gbrstore': body=f'const u32 address=s.ctx.gbr+{i.imm*i.width}u; if (!mem.allowed(address,{i.width})) return Result::Memory; mem.write(address,s.r[0],{i.width});'
    if i.kind=='dmulu': body=f'const u64 product=u64(s.r[{i.n}])*s.r[{i.m}]; s.ctx.mac.l=u32(product); s.ctx.mac.h=u32(product>>32);'
    if i.kind=='div0s': body=f's.ctx.sr.Q=s.r[{i.n}]>>31; s.ctx.sr.M=s.r[{i.m}]>>31; s.ctx.sr.T=s.ctx.sr.Q^s.ctx.sr.M;'
    if i.kind=='div0u': body='s.ctx.sr.Q=s.ctx.sr.M=s.ctx.sr.T=0;'
    if native and i.kind in ('div0s','div0u'):
        values=f's.r[{i.n}]>>31,s.r[{i.m}]>>31' if i.kind=='div0s' else '0,0'
        body=f's.cpu.division({values}); s.set_t(s.cpu.q()!=s.cpu.m());'
    if i.kind=='div1':
        state='q=s.cpu.q(), m=s.cpu.m()' if native else 'q=s.ctx.sr.Q, m=s.ctx.sr.M'
        update=('s.cpu.division(sign^m^u32(carry),m); s.set_t(s.cpu.q()==m);' if native else
                's.ctx.sr.Q=sign^m^u32(carry); s.set_t(s.ctx.sr.Q==m);')
        body=f'''const u32 {state}, sign=s.r[{i.n}]>>31, divisor=s.r[{i.m}];
    const u32 shifted=(s.r[{i.n}]<<1)|s.t();
    const bool subtract=q==m;
    const u32 result=subtract?shifted-divisor:shifted+divisor;
    const bool carry=subtract?result>shifted:result<shifted;
    s.r[{i.n}]=result; {update}'''
    if i.kind=='tas':
        body=f'''const u32 address=s.r[{i.n}]; if (!mem.allowed(address,1)) return Result::Memory;
    const u32 value=mem.read(address,1); mem.write(address,value|0x80u,1); s.set_t(value==0);'''
    if i.kind=='pref': body=f'''if ((s.r[{i.n}]>>26)==0x38) {{
        if constexpr(Direct) return Result::Memory;
        s.ctx.doSqWrite(s.r[{i.n}],&s.ctx);
    }}'''
    if i.kind in ('ocbi','ocbp','ocbwb'): body='// No cache simulation in the admitted non-STRICT_MODE host.'
    if i.kind=='sts_mach': body=f's.r[{i.n}]=s.ctx.mac.h;'
    if i.kind=='stc_gbr': body=f's.r[{i.n}]=s.ctx.gbr;'
    if i.kind=='lds_macl': body=f's.ctx.mac.l=s.r[{i.n}];'
    if i.kind=='lds_mach': body=f's.ctx.mac.h=s.r[{i.n}];'
    memory={'push_fpscr':'fpscr.full','push_vbr':'vbr','push_sr':'sr.getFull()',
            'pop_fpul':'fpul','pop_fpscr':'fpscr.full','pop_gbr':'gbr','pop_mach':'mac.h',
            'pop_macl':'mac.l','pop_spc':'spc','pop_ssr':'ssr','pop_vbr':'vbr','pop_dbr':'dbr',
            'pop_bank':f'r_bank[{i.m&7}]','push_ssr':'ssr','push_spc':'spc','push_sgr':'sgr',
            'push_macl':'mac.l','push_mach':'mac.h','push_gbr':'gbr'}
    if i.kind in memory:
        push=i.kind.startswith('push_'); reg='s.ctx.'+memory[i.kind]
        body=''
        if i.kind in ('push_fpscr','pop_fpscr','pop_fpul'):
            body+='if (s.ctx.sr.FD) throw SH4ThrownException(s.pc-2,Sh4Ex_FpuDisabled);\n'
        body+=f'const u32 address=s.r[{i.n}]'+('-4u;' if push else ';')
        body+='\n    if (!mem.allowed(address,4)) return Result::Memory;\n    '
        if push: body+=f'mem.write(address,{reg},4); s.r[{i.n}]=address;'
        else:
            body+=f'{reg}=mem.read(address,4);\n    '
            if i.kind=='pop_fpscr': body+='Sh4Context::UpdateFPSCR(&s.ctx);\n    '
            body+=f's.r[{i.n}]+=4u;'
    elif i.kind.startswith('fmov_'):
        load=i.kind in ('fmov_post','fmov_load','fmov_indexload')
        reg=i.n if load else i.m
        address=f's.r[{i.m if load else i.n}]'+('+s.r[0]' if 'index' in i.kind else '-size' if i.kind=='fmov_pre' else '')
        transfer=(f'''const u64 value=mem.readTransfer(address,size);
    if (size==4) s.ctx.fr_hex({reg})=u32(value);
    else s.ctx.{'xd_hex' if reg&1 else 'dr_hex'}({reg>>1})=value;''' if load else f'''const u64 value=size==4?s.ctx.fr_hex({reg}):s.ctx.{'xd_hex' if reg&1 else 'dr_hex'}({reg>>1});
    mem.writeTransfer(address,value,size);''')
        body=f'''if (s.ctx.sr.FD) throw SH4ThrownException(s.pc-2,Sh4Ex_FpuDisabled);
    const u32 size=s.ctx.fpscr.SZ?8u:4u, address={address};
    if (!mem.allowedTransfer(address,size)) return Result::Memory;
    {transfer}
    {f's.r[{i.m}]+=size;' if i.kind=='fmov_post' else f's.r[{i.n}]=address;' if i.kind=='fmov_pre' else ''}'''
    elif i.kind=='shld':
        body=f'''const u32 count=s.r[{i.m}], value=s.r[{i.n}];
    s.r[{i.n}]=!(count&0x80000000u)?value<<(count&31u):
        !(count&31u)?0u:value>>((~count&31u)+1u);'''
    elif i.kind=='swapb':
        body=f'const u32 v=s.r[{i.m}]; s.r[{i.n}]=(v&0xffff0000u)|((v&255u)<<8)|((v>>8)&255u);'
    elif i.kind=='swapw':
        body=f'const u32 v=s.r[{i.m}]; s.r[{i.n}]=(v<<16)|(v>>16);'
    elif i.kind=='xtrct':
        body=f's.r[{i.n}]=(s.r[{i.n}]>>16)|(s.r[{i.m}]<<16);'
    elif i.kind=='ldtlb':
        body='''UTLB[CCN_MMUCR.URC].Data=CCN_PTEL;
    UTLB[CCN_MMUCR.URC].Address=CCN_PTEH;
    UTLB[CCN_MMUCR.URC].Assistance=CCN_PTEA;
    UTLB_Sync(CCN_MMUCR.URC); mem.controlWritten=true;'''
    if guarded:
        effects = {
            'trapa': f's.ctx.backend.trap({i.imm*4}u);',
            'pref': f'if ((s.r[{i.n}]>>26)==0x38) {{ if (s.ctx.direct) return Result::Memory; s.ctx.backend.flush(s.r[{i.n}]); }}',
            'ldtlb': 's.ctx.backend.loadTlb(); mem.controlWritten=true;',
        }
        if i.kind == 'hle_service':
            body = body.replace('reios_trap(&s.ctx,0x085b); ++biosServices;', 's.ctx.backend.bios();')
        if i.kind in ('frchg', 'fschg'):
            body = 's.requireFp(); ' + body
        body = effects.get(i.kind, body)
    if body is not None:
        delay_safe=i.kind in ('shld','shad','swapb','swapw','xtrct','negc','rotcl','rotcr','rotr',
            'mulsw','muluw','dmulu','div0s','div0u','div1','cmpstr','sts_mach','stc_gbr','lds_macl','lds_mach',
            'frchg','fschg','gbrstore','stc_sgr','ldc_gbr','ldc_ssr','ldc_spc','pref') or i.kind in memory or i.kind.startswith('fmov_')
        return f'''template<bool Direct>
static Result op_{op:04x}(State& s, Memory<Direct>& mem, bool delay) {{
    {'(void)delay;' if delay_safe else 'if (delay) return Result::Delay;'}
    {body}
    return Result::Applied;
}}'''
    if i.kind in ('stc_sr','stc_vbr','sts_fpscr','ldc_dbr'):
        body={'stc_sr':f's.r[{i.n}]=s.ctx.sr.getFull();',
              'stc_vbr':f's.r[{i.n}]=s.ctx.vbr;',
              'sts_fpscr':f'if (s.ctx.sr.FD) throw SH4ThrownException(s.pc-2,Sh4Ex_FpuDisabled);\n    s.r[{i.n}]=s.ctx.fpscr.full;',
              'ldc_dbr':f's.ctx.dbr=s.r[{i.n}];'}[i.kind]
        return f'''template<bool Direct>
static Result op_{op:04x}(State& s, Memory<Direct>&, bool delay) {{
    if (delay) return Result::Delay;
    {body}
    return Result::Applied;
}}'''
    if i.kind=='ldc_sr':
        if guarded:
            return f"""static Result op_{op:04x}(State& s, Memory&, bool delay) {{
    if (delay) return Result::Delay;
    s.ctx.backend.setStatus(s.r[{i.n}]);
    return Result::Applied;
}}"""
        # SR can switch r0-r7 banks and immediately redirect PC to an interrupt.
        # The generated dispatch rereads ctx.pc after charging this instruction.
        return f'''template<bool Direct>
static Result op_{op:04x}(State& s, Memory<Direct>&, bool delay) {{
    if (delay) return Result::Delay;
    s.ctx.sr.setFull(s.r[{i.n}]);
    if (UpdateSR()) UpdateINTC();
    return Result::Applied;
}}'''
    if i.kind in ('ldc_vbr','lds_fpscr'):
        body=f's.ctx.vbr=s.r[{i.n}];' if i.kind=='ldc_vbr' else f'''
    if (s.ctx.sr.FD) throw SH4ThrownException(s.pc-2,Sh4Ex_FpuDisabled);
    s.ctx.fpscr.full=s.r[{i.n}];
    Sh4Context::UpdateFPSCR(&s.ctx);'''
        return f'''template<bool Direct>
static Result op_{op:04x}(State& s, Memory<Direct>&, bool delay) {{
    if (delay) return Result::Delay;
    {body}
    return Result::Applied;
}}'''
    return 'template<bool Direct>\n'+emit(op).replace('Memory&','Memory<Direct>&')


def generate(directory, output=None, calls=False, boot=False, reference=None, graph_mode=False):
    meta = read(directory / 'map-summary.json')
    for name, sha in meta['outputs'].items():
        if digest(directory / name) != sha: raise ValueError('Changed map input')
    nodes = {n['pc']: n for n in jsonl(directory / 'code-map.jsonl.gz')}
    inputs=read(directory/'manifest.json')
    image_path=ROOT/inputs['image']['path']
    if digest(image_path)!=inputs['image']['sha256']: raise ValueError('Changed executable')
    # One confirmed function, plus two independently captured startup regions.
    # Region exits deliberately transfer back to the hardware host.
    function = function_graph(nodes, 0x0c02005e)
    locations = set(function['locations'])
    locations.update(range(0x0c010072, 0x0c010092, 2))
    locations.update(range(0x0c004434, 0x0c00444a, 2))
    proof=prove(nodes,image_path.read_bytes()) if calls else None
    if proof:
        locations.update(proof['caller']['locations']); locations.update(proof['callee']['locations'])
    entry=boot_prefix(nodes,checkpoint=0x0c020000,observed_targets=True) if boot else None
    if entry:
        locations.update(entry['locations'])
        # Observed, byte-mapped handoff destination; fetch admission only until
        # the live execution actually reaches it. RTE's target stays dynamic.
        locations.add(entry['checkpoint'])
    observed=[]; rejected=[]
    if reference:
        record=read(reference)
        capture=Path(record['path'])
        if identity(capture/'run.json')!=record['run']: raise ValueError('Changed reference identity')
        if not record['complete']: raise ValueError('Reference must reach its goal')
        ram=(capture/'region-0-exit.ram.bin').read_bytes()
        fp=read(ROOT/'private/recomp/live-v8-split/fp.json')
        for event in jsonl(capture/'region-events.jsonl'):
            if event['type']!='fetch': continue
            pc=event['pc']&0x1fffffff; node=nodes.get(pc)
            if not node:
                # Small installed exception stubs and explicit HLE service sites
                # have observed bytes checked against the independent live RAM.
                installed=(0x0c00f500<=pc<=0x0c00f510 or 0x0c00fa00<=pc<=0x0c00fa10 or pc in (0x0c001000,0x0c001004,0x0c001006,0x0c001008))
                off=pc-0x0c000000; i=decode(pc,event['op'],host=True)
                if installed and ram[off:off+2]==event['op'].to_bytes(2,'little'):
                    node=dict(pc=pc,opcode=event['op'],flow=i.flow,edges=[['delay_slot',pc+2,'captured_ram']] if i.delayed else [])
                    nodes[pc]=node
            if not node or node['opcode']!=event['op'] or node.get('classification'):
                rejected.append(dict(pc=pc,reason='unmapped_reference')); continue
            i=decode(pc,event['op'],host=True)
            if i.kind=='unsupported' or (i.kind=='external_fp' and i.op not in fp['opcode_list']):
                rejected.append(dict(pc=pc,reason='unsupported_reference')); continue
            if i.delayed:
                slot=nodes.get(pc+2)
                if slot is None and 0x0c00f500<=pc<=0x0c00fa10:
                    op=int.from_bytes(ram[pc+2-0xc000000:pc+4-0xc000000],'little')
                    slot=dict(pc=pc+2,opcode=op,flow=decode(pc+2,op,host=True).flow,edges=[])
                    nodes[pc+2]=slot
                si=decode(pc+2,slot['opcode'],host=True) if slot else None
                if not si or si.kind in ('unsupported','pcload','mova') or si.flow!='linear': continue
                locations.add(pc+2)
            locations.add(pc); observed.append(pc)
    selected = [nodes[pc] for pc in sorted(locations)]
    for n in selected:
        if n.get('classification') or n['flow']=='invalid' or (n['flow']=='system' and decode(n['pc'],n['opcode'],host=True).kind not in ('rte','ldtlb','trapa')):
            raise ValueError('Unproven selected location')
        for kind, target, _ in n['edges']:
            if kind == 'delay_slot' and target not in locations: raise ValueError('Missing slot')
    pairs = [(n['pc'], n['opcode']) for n in selected]
    ops = sorted({op for _, op in pairs})
    control = lambda op: decode(0, op,host=True).flow != 'linear'
    external=[op for op in ops if decode(0,op,host=True).kind=='external_fp']
    lines = ['// Private, map-derived game code. Do not distribute.', '#ifdef F355_STATIC_DECLARATIONS', 'namespace dream::gen {']
    lines += [f'void f355_fp_{op:04x}(dream::sh4::Ctx&,dream::Memory&);' for op in external]
    lines += ['}', '#else']
    lines += [emit_control(op) if control(op) else emit_static(op) for op in ops if op!=0x002b]
    if not graph_mode:
        lines += ['bool contains(u32 pc) { switch(pc) {']
        lines += [f'case 0x{pc:08x}u:' for pc, _ in pairs]
        lines += ['return true; default: return false; } }']
    lines += ['bool admittedCall(u32 pc,u32 target) {']
    if proof:
        lines += [f'if(pc==0x{proof["call_site"]:08x}u) return canonical(target) && (target&0x1fffffffu)==0x{proof["target"]:08x}u;']
    lines += ['return true; }',
              'template<bool Direct> bool slot(Sh4Context& ctx,u16 opcode) {',
              'State state(ctx); Memory<Direct> memory; Result result;',
              'switch ((ctx.pc-2)&0x1fffffffu) {']
    for pc, op in pairs:
        if not control(op):
            lines += [f'case 0x{pc:08x}u: if(opcode!=0x{op:04x}u) {{ ++stale; return false; }}',
                      f'result=op_{op:04x}<Direct>(state,memory,true); break;']
    lines += ['default: ++declined; return false; }',
              'if(result!=Result::Applied) { ++declined; return false; } return true; }']
    # Bound each C++ control-flow graph as the observed boot footprint grows.
    # Crossing a partition returns to the normal host budget/eligibility gate.
    graph=None
    if graph_mode:
        from graph import build as build_graph,emit as emit_graph
        graph=build_graph(nodes,pairs)
        lines+=emit_graph(graph,pairs)
    else:
        groups={}
        for pc,op in pairs: groups.setdefault(pc>>11,[]).append((pc,op))
        for group,items in groups.items():
            lines += [f'template<bool Direct> u32 part_{group:x}(Execution& b) {{',
                'next: if(!canonical(b.ctx.pc) || (b.ctx.pc&1)) return b.done;',
                'switch(b.ctx.pc&0x1fffffffu) {']
            lines += [f'case 0x{pc:08x}u: goto L{pc:x};' for pc,_ in items]
            lines += ['default: return b.done; }']
            for pc,op in items:
                call = 'b.rte()' if op==0x002b else f'b.branch(0x{op:04x}u,control_{op:04x})' if control(op) else f'b.step<Direct>(0x{op:04x}u,op_{op:04x}<Direct>)'
                lines += [f'L{pc:x}: if(!{call}) return b.done; goto next;']
            lines += ['}']
        lines += ['template<bool Direct> u32 generated(Execution& b) { switch((b.ctx.pc&0x1fffffffu)>>11) {']
        lines += [f'case 0x{group:x}: return part_{group:x}<Direct>(b);' for group in groups]
        lines += ['default: return b.done; }}']
    lines += [f'const char* identity="{digest(directory / "code-map.jsonl.gz")}";', '#endif', '']
    output = output or directory / 'live'
    output.mkdir(exist_ok=True)
    if graph:
        import gzip
        (output/'graph.json.gz').write_bytes(gzip.compress(json.dumps(graph,separators=(',',':')).encode(),mtime=0))
    source = output / 'kernel.inc'
    source_text='\n'.join(lines)
    if not source.exists() or source.read_text()!=source_text:
        source.write_text(source_text)
    record = dict(schema=1, map=identity(directory / 'map-summary.json'),
                  code_map=identity(directory / 'code-map.jsonl.gz'), generated=identity(source),
                  locations=pairs, function=function, call_chain=proof, boot_prefix=entry,
                  graph=identity(output/'graph.json.gz') if graph else None,
                  observed_reference=identity(reference) if reference else None,reference_gaps=rejected,
                  limits=['Native integer/control/context code, raw FP memory moves and retained external FP kernels; exact fetch guards and host cycles/delay slots.',
                          'Off by default. Canonical main RAM, guest MMU off, original uncached handlers.',
                          'Host-memory mode delegates mapped hardware/bus ranges to Flycast handlers; explicit HLE BIOS calls are counted separately.',
                          'Recorded indirect targets are admitted candidates, not exhaustive static resolutions; strict dispatch still checks actual targets.',
                          'Strict policy stops on all gaps/declines. Hybrid policy retains explicit host fallback.',
                          'The region plan owns completion, including the required predecessor for the first full loop iteration.'])
    (output / 'generation.json').write_text(json.dumps(record, indent=2)+'\n')
    print(json.dumps(dict(source=str(source), locations=len(pairs), sha256=digest(source))))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('directory', type=Path)
    p.add_argument('--output',type=Path)
    p.add_argument('--call-chain',action='store_true')
    p.add_argument('--boot-entry',action='store_true')
    p.add_argument('--reference',type=Path)
    p.add_argument('--graph',action='store_true')
    a=p.parse_args()
    generate(a.directory,a.output,a.call_chain,a.boot_entry,a.reference,a.graph)
