"""Compile bounded graph regions independently; replace the giant slot switch."""
import argparse
import gzip
import json
from pathlib import Path
from roots import identity, read
from graph import emit
from live_pilot import emit_static
from live import emit_control
from sh4 import decode


def cmake_sources(files):
    """Share source publication so later optimisations keep supplemental FP flags."""
    names=[Path(p['path']).name for p in files]
    text='set(F355_STATIC_PARTS\n'+''.join(f'  "${{CMAKE_CURRENT_LIST_DIR}}/{name}"\n' for name in names)+')\n'
    if 'fp-extra.cpp' in names:
        # COMPILE_FLAGS survives the common static-part COMPILE_OPTIONS.
        text+='''if(MSVC)
  set(f355_extra_fp_flags "/std:c++20 /fp:strict /fp:except-")
else()
  set(f355_extra_fp_flags "-std=c++20 -frounding-math -ffp-contract=off")
endif()
set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/fp-extra.cpp" TARGET_DIRECTORY ${PROJECT_NAME}
  PROPERTIES COMPILE_FLAGS "${f355_extra_fp_flags}")
'''
    return text


def delay_slot_pairs(pairs):
    """Only an admitted delayed transfer can invoke native slot dispatch."""
    ops=dict(pairs);slots={pc+2 for pc,op in pairs if decode(pc,op,host=True).delayed}
    if not slots<=ops.keys():raise ValueError('Missing admitted branch delay slot')
    return [(pc,ops[pc]) for pc in sorted(slots)]


def slot_source(pairs):
    """Two-level checked PC->opcode lookup, then one implementation per opcode."""
    from collections import defaultdict
    pages=defaultdict(dict)
    for pc,op in pairs:
        if decode(pc,op,host=True).flow=='linear':pages[pc>>12][(pc&4095)//2]=op+1
    lines=[]
    for page,values in sorted(pages.items()):
        lines.append(f'static const u32 slot_page_{page:x}[2048]={{'+','.join(str(values.get(i,0)) for i in range(2048))+'};')
    lines+=['u32 slotExpected(u32 pc) { switch(pc>>12) {']
    lines += [f'case 0x{page:x}: return slot_page_{page:x}[(pc&4095)>>1];' for page in sorted(pages)]
    lines+=['default:return 0; }}',
        'template<bool Direct> bool slot(Sh4Context& ctx,u16 opcode) {',
        'const u32 expected=slotExpected((ctx.pc-2)&0x1fffffffu);',
        'if(!expected) { ++declined; return false; }',
        'if(expected!=u32(opcode)+1) { ++stale; return false; }',
        'State state(ctx); Memory<Direct> memory; Result result;',
        'switch(opcode) {']
    for op in sorted({op for pc,op in pairs if decode(pc,op,host=True).flow=='linear'}):
        lines.append(f'case 0x{op:04x}:result=op_{op:04x}<Direct>(state,memory,true);break;')
    lines+=['default:++declined;return false;}',
        'if(result!=Result::Applied) { ++declined; return false; } return true; }',
        'bool generatedSlot(Sh4Context& c,u16 op,bool direct) { return direct?slot<true>(c,op):slot<false>(c,op); }']
    return lines


def generate(source,output,per_shard=128):
    original=read(source/'generation.json')
    if identity(source/'kernel.inc')!=original['generated']:raise ValueError('Changed source identity')
    graph=json.loads(gzip.decompress((source/'graph.json.gz').read_bytes()))
    pairs=original['locations'];ops=dict(pairs);files=[]
    def write(name,lines,opcodes=()):
        declarations=['namespace dream::gen {']+[f'void f355_fp_{o:04x}(dream::sh4::Ctx&,dream::Memory&);' for o in sorted(set(opcodes)) if decode(0,o,host=True).kind=='external_fp']+['}']
        definitions=[emit_control(o) if decode(0,o,host=True).flow!='linear' else emit_static(o) for o in sorted(set(opcodes)) if o!=0x002b]
        text='\n'.join(['// Private generated game code. Do not distribute.','#include "debug/f355_static_impl.h"']+declarations+['namespace f355static::detail {']+definitions+lines+['}',''])
        path=output/name
        if not path.exists() or path.read_text()!=text:path.write_text(text)
        files.append(path)
    output.mkdir(parents=True,exist_ok=True)
    count=len(graph['units'])
    for start in range(0,count,per_shard):
        indices=range(start,min(start+per_shard,count))
        operations=[ops[pc] for u in indices for j in graph['units'][u] for pc in graph['blocks'][j]['locations']]
        lines=emit(graph,pairs,indices,False,False)
        for u in indices:
            for direct in ('false','true'):
                for linked in ('false','true'):
                    lines.append(f'template u32 unit_{u}<{direct},{linked}>(Execution&);')
        write(f'units-{start//per_shard:03}.cpp',lines,operations)
    write('slots.cpp',slot_source(pairs),[op for pc,op in pairs if decode(pc,op,host=True).flow=='linear'])
    lines=[f'template<bool Direct,bool Linked> u32 unit_{u}(Execution&);' for u in range(count)]
    lines+=emit(graph,pairs,[],True,True)
    lines+=['u32 generatedDispatch(Execution& b,bool direct) { return direct?generated<true>(b):generated<false>(b); }',
        f'const char* identity="{original["code_map"]["sha256"]}";', 'bool admittedCall(u32 pc,u32 target) {']
    proof=original['call_chain']
    if proof:lines+=[f'if(pc==0x{proof["call_site"]:x}) return canonical(target) && (target&0x1fffffffu)==0x{proof["target"]:x};']
    lines+=['return true;}']
    write('dispatch.cpp',lines)
    manifest=output/'sources.json'
    manifest.write_text(json.dumps(dict(schema=1,files=[identity(p) for p in files]),indent=2)+'\n')
    source_file=output/'kernel.inc'
    source_file.write_text('// Split native graph: '+identity(manifest)['sha256']+'\n')
    cmake=output/'kernel.inc.sources.cmake'
    cmake.write_text(cmake_sources([dict(path=str(p)) for p in files]))
    record=dict(original_generation=identity(source/'generation.json'),generated=identity(source_file),manifest=identity(manifest),sources=len(files),locations=len(pairs),per_shard=per_shard)
    (output/'generation.json').write_text(json.dumps(record,indent=2)+'\n')
    print(json.dumps(record))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('source',type=Path);p.add_argument('output',type=Path)
    a=p.parse_args();generate(a.source,a.output)
