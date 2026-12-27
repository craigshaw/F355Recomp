"""Bounded, profile-selected native blocks with one code/timing boundary.

Reuse existing instruction semantics. Only ordinary integer/RAM operations are
eligible; device/context/FP/control operations remain explicit guarded exits.
"""
import gzip
import json
import re
from collections import Counter
from pathlib import Path
from roots import read,identity
from sh4 import decode
from live import emit


def select(graph,pairs,units,max_length=16):
    ops=dict(pairs);result=[]
    for b in graph['blocks']:
        if b['unit'] not in units:continue
        run=[]
        def flush():
            if len(run)>=3:result.append(run[:])
            run.clear()
        for pc in b['locations']:
            i=decode(pc,ops[pc])
            if i.kind=='unsupported' or i.flow!='linear':flush();continue
            run.append((pc,ops[pc]))
            if len(run)==max_length:flush()
        flush()
    return result


def source(blocks,traces=(),batch_traces=False,*,definitions_only=False):
    from fast_trace import emit_trace,operations
    opcodes=sorted({op for b in blocks for pc,op in b}|{op for t in traces for op in operations(t)})
    lines=['// Private generated code. Do not distribute.','#include "debug/f355_fast_impl.h"',
        'namespace f355fast {']
    lines += [emit(op) for op in opcodes]
    for trace in traces:lines+=emit_trace(trace,batch=batch_traces)
    for b in blocks:
        pc=b[0][0];n=len(b)
        lines += [f'static u32 block_{pc:x}(Sh4Context& ctx,Sh4Cycles& cycles,u32 budget,u64 remaining) {{',
            'static const u16 ops[]={'+','.join(f'0x{op:04x}' for _,op in b)+'};',
            f'static const CyclePlan<{n}> plan(ops);',f'Block<{n}> block(ctx,cycles,plan);',
            'if(!block.ready(budget,remaining,ops)) return 0;',
            f'State state(ctx);Memory memory{{0x{pc:x},0x{pc+n*2:x}}};']
        for index,(address,op) in enumerate(b):
            lines += [f'state.pc=block.pc+{index*2+2};',
                f'if(op_{op:04x}(state,memory,false)!=Result::Applied) return block.sideExit({index});']
        lines += [f'return block.commit({n});','}']
    if definitions_only:
        return '\n'.join(lines+['}', '']).replace('static u32 block_', 'u32 block_').replace('static u32 trace_', 'u32 trace_')
    lines += ['u32 generated(Sh4Context& ctx,Sh4Cycles& cycles,u32 budget,u64 remaining) {',
        'const auto pipeline=cycles.aotPipeline();',
        'lastPipelineMemory=pipeline.memoryOps;',
        'if(pipeline.memoryOps>std::numeric_limits<int>::max()-32 || unsigned(pipeline.unit)>=6) return 0;',
        'switch(ctx.pc&0x1fffffffu) {']
    lines += [f'case 0x{b[0][0]:x}:return block_{b[0][0]:x}(ctx,cycles,budget,remaining);' for b in blocks]
    lines += [f'case 0x{t["entry"]:x}:return trace_{t["entry"]:x}(ctx,cycles,budget,remaining);' for t in traces]
    lines += ['default:return 0;}','}','}','']
    return '\n'.join(lines)


def generate(original,output,profiles,extra_units=()):
    graph=json.loads(gzip.decompress((original/'graph.json.gz').read_bytes()))
    pairs=read(original/'generation.json')['locations'];weights=Counter()
    for profile in profiles:
        for entry in read(profile)['functions']:
            match=re.search(r'unit_(\d+)',entry['symbol'])
            if match:weights[int(match[1])]+=entry['samples']
    units=set(u for u,count in weights.most_common(48))|set(extra_units)
    blocks=select(graph,pairs,units)
    from fast_trace import discover
    traces=discover(graph,pairs,units)
    blocks=[b for b in blocks if b[0][0] not in {t['entry'] for t in traces}]
    path=output/'fast.cpp';text=source(blocks,traces)
    if not path.exists() or path.read_text()!=text:path.write_text(text)
    record=dict(profiles=[identity(p) for p in profiles],units=sorted(units),weights=weights.most_common(),
        blocks=[dict(entry=b[0][0],ops=[op for pc,op in b]) for b in blocks],traces=traces,generated=identity(path))
    (output/'fast.json').write_text(json.dumps(record,indent=2)+'\n')
    manifest=read(output/'sources.json')
    # Add one fast boundary at the selected block entries, including entries
    # reached through an existing direct native link inside a unit.
    for item in manifest['files']:
        file=output/Path(item['path']).name
        if file.name.startswith('units-'):
            text=file.read_text()
            text=text.replace(' if constexpr(!Direct) { if(b.fast()) goto next; }','')
            text=text.replace(' if constexpr(!Direct) { if(b.fast()) goto next; if(f355fast::enabled && b.done) return b.done; }','')
            for b in blocks:
                label=f'L{b[0][0]:x}:'
                text=text.replace(label,label+' if constexpr(!Direct) { if(b.fast()) goto next; }')
            for t in traces:
                label=f'L{t["entry"]:x}:'
                if label in text:
                    declaration='namespace f355fast { extern bool enabled; }\n'
                    if declaration not in text:text=declaration+text
                    text=text.replace(label,label+' if constexpr(!Direct) { if(b.fast()) goto next; if(f355fast::enabled && b.done) return b.done; }')
            if file.read_text()!=text:file.write_text(text)
            item.update(identity(file))
    manifest['files']=[p for p in manifest['files'] if not p['path'].endswith('/fast.cpp')]+[identity(path)]
    (output/'sources.json').write_text(json.dumps(manifest,indent=2)+'\n')
    (output/'kernel.inc').write_text('// Split native graph: '+identity(output/'sources.json')['sha256']+'\n')
    names=[Path(p['path']).name for p in manifest['files']]
    cmake=output/'kernel.inc.sources.cmake'
    cmake_text='set(F355_STATIC_PARTS\n'+''.join(f'  "${{CMAKE_CURRENT_LIST_DIR}}/{name}"\n' for name in names)+')\n'
    if not cmake.exists() or cmake.read_text()!=cmake_text:cmake.write_text(cmake_text)
    generation=read(output/'generation.json');generation.update(generated=identity(output/'kernel.inc'),manifest=identity(output/'sources.json'),sources=len(names))
    (output/'generation.json').write_text(json.dumps(generation,indent=2)+'\n')
    print(json.dumps(dict(units=len(units),blocks=len(blocks),instructions=sum(map(len,blocks)),traces=len(traces))))


if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('original',type=Path);p.add_argument('output',type=Path);p.add_argument('profiles',type=Path,nargs='+')
    a=p.parse_args();generate(a.original,a.output,a.profiles)
