"""Generate guarded instruction functions and native control-flow blocks for Flycast.

Only observed PC/opcode pairs are admitted. Opcode decoding and C++ generation
happen here, never in the live dispatcher. Private fixtures can be included for
regression testing without making their bytes part of the maintained overlay.
"""
import argparse
from collections import Counter
from dataclasses import replace
import hashlib
import json
import os
from pathlib import Path
import tempfile
from sh4 import decode, statement, signed
from dream_live.fp import descriptor as fp_descriptor, generate as generate_fp
from units import observed_edges, plan as plan_units
from layout import digest, managed_files, publish, split_source, verify_equivalence


def emit_control(op):
    i=decode(0,op)
    target='s.pc+2u'
    if i.kind in ('bt','bf','bts','bfs'): target+=f'+0x{(signed(op&255,8)*2)&0xffffffff:08x}u'
    elif i.kind in ('bra','bsr'): target+=f'+0x{(signed(op&4095,12)*2)&0xffffffff:08x}u'
    elif i.kind in ('braf','bsrf'): target+=f'+s.r[{i.n}]'
    elif i.kind in ('jmp','jsr'): target=f's.r[{i.n}]'
    elif i.kind=='rts': target='s.pr'
    else: raise ValueError(f'Unsupported control instruction: {i.kind}')
    taken='s.t()!=0' if i.kind in ('bt','bts') else 's.t()==0' if i.kind in ('bf','bfs') else 'true'
    flags=','.join('true' if flag else 'false' for flag in (i.delayed,i.kind in ('jsr','bsr','bsrf'),i.kind=='rts'))
    return f'static Control control_{op:04x}(const State& s) {{ return {{{target},{taken},{flags}}}; }}'


def physical(pc):
    p=pc&0x1fffffff
    if pc>>29 not in (0,4,5) or not 0x0c000000<=p<0x0d000000 or pc&1:
        raise ValueError(f"Non-canonical instruction address: {pc:08x}")
    return p


def emit(op):
    i=decode(0,op)
    if i.kind=="unsupported" or i.flow!="linear":
        raise ValueError("Live bridge only emits supported linear instructions")
    lines=[f"static Result op_{op:04x}(State& s, Memory& mem, bool delay) {{",
           "  (void)s; (void)mem; (void)delay;"]
    # s.pc is already advanced by Flycast. PC-relative instructions in a delay
    # slot depend on branch context and are deliberately left to the interpreter.
    if i.kind in ("pcload","mova"):
        lines.append("  if (delay) return Result::Delay;")
        displacement=(op&255)*i.width if i.kind=="pcload" else (op&255)*4
        base="s.pc+2u" if i.width==2 else "((s.pc+2u)&~3u)"
        lines.append(f"  const uint32_t target=({base})+{displacement}u;")
    address=None
    if i.kind in ("load","postload","dispload"): address=f"s.r[{i.m}]+{i.imm}u"
    if i.kind=="indexload": address=f"s.r[{i.m}]+s.r[0]"
    if i.kind=="indexstore": address=f"s.r[{i.n}]+s.r[0]"
    if i.kind in ("store","dispstore"): address=f"s.r[{i.n}]+{i.imm}u"
    if i.kind=="prestore": address=f"s.r[{i.n}]-{i.width}u"
    if i.kind=="pcload": address="target"
    if i.kind in ("push_pr","pop_pr"):
        address=f"s.r[{i.n}]"+("-4u" if i.kind=="push_pr" else "")
        i=replace(i,width=4)
    if address: lines.append(f"  if (!mem.allowed({address}, {i.width})) return Result::Memory;")
    code=statement(i)
    if i.kind in ("pcload","mova"):
        code=code.replace(f"0x{i.target:08x}u","target")
    lines += ["  "+code,"  return Result::Applied;","}"]
    return "\n".join(lines)


def _generate(inventory,output,suites=(),connected=None,fp_emitter=None,units=False,profile=None,shards=64):
    pairs=set(); sources=[]; excluded=Counter(); fixture_hints=[]
    def add(pc,source):
        for off in range(0,len(source),2):
            op=int.from_bytes(source[off:off+2],"little")
            i=decode(pc+off,op)
            if i.kind!="unsupported" or (fp_emitter and fp_descriptor(op)): pairs.add((physical(pc+off),op))
            else: excluded[i.kind]+=1
    def provenance(path):
        sources.append({"path":str(path.resolve()),"sha256":hashlib.sha256(path.read_bytes()).hexdigest()})
    path=inventory/"blocks.jsonl"; provenance(path)
    records=[json.loads(line) for line in path.read_text().splitlines()]
    for row in records:
        if not row["mmu"]: add(row["pc"],bytes.fromhex(row["source_hex"]))
    for suite in suites:
        path=suite/"suite.json"; provenance(path)
        for row in json.loads(path.read_text())["cases"]:
            fixture_hints.extend(row.get('unit_hints',[]))
            if row.get("candidate_hex",row["source_hex"]) is not None:
                add(row["pc"],bytes.fromhex(row.get("candidate_hex",row["source_hex"])))
    if connected:
        path=connected/"connected.json"; provenance(path)
        data=json.loads(path.read_text())
        for region in data["regions"]:
            for row in region["blocks"]:
                source=b"".join(i["op"].to_bytes(2,"little") for i in row["instructions"])
                if hashlib.sha256(source).hexdigest()!=row["source_sha256"]:
                    raise ValueError("Connected instruction source hash mismatch")
                add(row["pc"],source)
    pairs=sorted(pairs); ops=sorted({op for _,op in pairs})
    identity=hashlib.sha256(json.dumps(pairs,separators=(",",":")).encode()).hexdigest()
    text=['// Private generated source: do not distribute game-derived artifacts.',
          '#include "debug/f355_aot.h"','namespace f355aot {']
    external=lambda op: bool(fp_emitter and fp_descriptor(op))
    is_control=lambda op: not external(op) and decode(0,op).flow!='linear'
    text.extend(f'Result fp_{op:04x}(State&,Memory&,bool);' if external(op) else emit_control(op) if is_control(op) else emit(op) for op in ops)
    # Form bounded runs, ending at control transfers, from unambiguous locations.
    # Every location can enter its run at the corresponding suffix, so a cycle
    # deadline in the middle does not force the rest through single dispatch.
    multiplicity=Counter(pc for pc,_ in pairs)
    runs=[]; run=[]
    for index,(pc,op) in enumerate(pairs):
        if multiplicity[pc]!=1:
            if len(run)>1: runs.append(run)
            run=[]
            continue
        if run and (pc!=pairs[run[-1]][0]+2 or len(run)>=32):
            if len(run)>1: runs.append(run)
            run=[]
        run.append(index)
        if is_control(op):
            runs.append(run); run=[]
    if len(run)>1: runs.append(run)
    hints={}; weights={}
    if units:
        path=inventory/'transitions.jsonl'; provenance(path)
        hints=observed_edges(records,[json.loads(line) for line in path.read_text().splitlines()])
        for pc,op,target in fixture_hints: hints[(physical(pc),op)].add(physical(target))
    if profile:
        from check_live import report as checked_report
        data=checked_report(profile); provenance(profile/'aot-report.json')
        weights={(pc,op):count for pc,op,count in data['executed_entries']}
    groups,links=plan_units(pairs,runs,is_control,hints,weights) if units else ([[i] for i in range(len(runs))],{})
    locations={}
    for number,group in enumerate(groups):
        run=[index for block in group for index in runs[block]]
        text += [f'static void block_{number}(BlockExecution& b) {{', '  switch (b.slot) {']
        text.extend(f'    case {slot}: goto L{index};' for slot,index in enumerate(run))
        text += ['    default: return;', '  }']
        tails={runs[block][-1]:block for block in group}
        targets={pairs[index][0]:index for index in run}
        for slot,index in enumerate(run):
            op=pairs[index][1]
            if is_control(op): text.append(f'  L{index}: b.branch<control_{op:04x}>({index}u,0x{op:04x}u);')
            elif external(op): text.append(f'  L{index}: if (!b.step<fp_{op:04x},true,{str(op>>12==15).lower()}>({index}u,0x{op:04x}u)) return;')
            else: text.append(f'  L{index}: if (!b.step<op_{op:04x}>({index}u,0x{op:04x}u)) return;')
            if index in tails:
                local=links.get(tails[index],[])
                if local:
                    text += ['    if (!b.canLink()) return;','    switch (b.ctx.pc&0x1fffffffu) {']
                    text.extend(f'      case 0x{pc:08x}u: b.linked(); goto L{targets[pc]};' for pc in local)
                    text += ['      default: return;','    }']
                else: text.append('    return;')
            locations[index]=(number,slot)
        text.append('}')
    text.append('const Entry entries[]={')
    for index,(pc,op) in enumerate(pairs):
        suffix=f',block_{locations[index][0]},{locations[index][1]}' if index in locations else ',nullptr,0'
        function='nullptr' if is_control(op) else f'fp_{op:04x}' if external(op) else f'op_{op:04x}'
        control=f'control_{op:04x}' if is_control(op) else 'nullptr'
        text.append(f'  {{0x{pc:08x}u,0x{op:04x}u,{function}{suffix},{control},{str(external(op)).lower()}}},')
    text += ['};','const size_t entryCount=sizeof(entries)/sizeof(entries[0]);',f'const char* identity="{identity}";','}']
    output.mkdir(parents=True,exist_ok=False)
    if units:
        (output/'unit-plan.json').write_text(json.dumps(dict(groups=groups,links=links,
            blocks=[[pairs[index][0] for index in run] for run in runs]),indent=2)+'\n')
    fp_report=generate_fp(ops,output,fp_emitter) if fp_emitter else None
    monolith="\n".join(text)+"\n"
    anchors=[min(pairs[index][0] for block in group for index in runs[block]) for group in groups]
    files=split_source(monolith,anchors,shards) if shards else {'live.cpp':monolith}
    equivalence=verify_equivalence(monolith,files)
    for name,source in files.items():
        (output/name).write_text(source,encoding='utf-8')
    cpp=output/'live.cpp'
    report={"schema":1,"identity":identity,"entries":len(pairs),"physical_addresses":len({p for p,_ in pairs}),
            "functions":len(ops),"blocks":len(runs),"block_entries":len(locations),"max_block_instructions":32,
            "units":len(groups),"direct_edges":sum(map(len,links.values())),
            "max_unit_instructions":max((sum(len(runs[block]) for block in group) for group in groups),default=0),
            "control_entries":sum(is_control(op) for _,op in pairs),
            "external_fp_entries":sum(external(op) for _,op in pairs),"external_fp":fp_report,
            "sources":sources,"excluded_occurrences":dict(excluded),
            "generated_sha256":hashlib.sha256(cpp.read_bytes()).hexdigest(),
            "layout":{"shards":shards,"equivalence":equivalence,
                      "monolithic_sha256":digest(monolith.replace('\n',os.linesep).encode('utf-8'))},
            "translation_units":sorted(files),
            "generated_files":{path.name:digest(path.read_bytes()) for path in sorted(output.iterdir()) if path.is_file()},
            "limits":["Native branches/calls/returns and chained blocks with exact per-instruction guards/cycles.",
                      "MMU off, non-STRICT_MODE, canonical main RAM and enabled on-chip RAM only.",
                      "Observed instruction spans are candidates; fetched opcode must match.",
                      "External FP kernels are guarded by precision, size, data and memory eligibility." if fp_emitter else "No floating-point translation.",
                      "System operations other than FPUL data transfers still fall back."]}
    (output/"live.json").write_text(json.dumps(report,indent=2)+"\n")
    return report


def generate(inventory,output,suites=(),connected=None,fp_emitter=None,units=False,profile=None,shards=64,update=False):
    if output.exists():
        if not update: raise FileExistsError(output)
        managed_files(output)
    output.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.live-generation-',dir=output.parent) as temporary:
        staging=Path(temporary)/'generated'
        report=_generate(inventory,staging,suites,connected,fp_emitter,units,profile,shards)
        changed=publish(staging,output,update)
    print(json.dumps(dict(output=str(output.resolve()),identity=report['identity'],
                          layout=report['layout'],changed_files=changed),indent=2))
    return report


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("inventory",type=Path);p.add_argument("output",type=Path)
    p.add_argument("--suite",type=Path,action="append",default=[]);p.add_argument("--connected",type=Path)
    p.add_argument('--fp-emitter',type=Path)
    p.add_argument('--units',action='store_true',help='Connect bounded native blocks with guarded direct jumps')
    p.add_argument('--profile',type=Path,help='Completed live run used only to prioritize unit layout')
    p.add_argument('--shards',type=int,default=64,choices=range(257),metavar='0..256',help='Unit translation units; 0 retains monolithic layout')
    p.add_argument('--update',action='store_true',help='Update a managed output, preserving unchanged file timestamps')
    a=p.parse_args();generate(a.inventory,a.output,a.suite,a.connected,a.fp_emitter,a.units,a.profile,a.shards,a.update)
