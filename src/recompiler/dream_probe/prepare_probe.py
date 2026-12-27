"""Emit selected original F355 spans with pinned dream-recomp; never alter guest bytes."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from prepare import game_cases, make_case, state
from protocol import write_suite, results, FIELDS
from sh4 import decode

PIN='51a148c7bf9191fa8593e707c4996cf887076b33'
def digest(p): return hashlib.sha256(p.read_bytes()).hexdigest()

def prepare(inventory,binary,translator,output):
    image=binary.read_bytes()
    cases=[]
    excluded=[]
    for c in game_cases(inventory,image):
        ops=[decode(c['pc']+n,int.from_bytes(bytes.fromhex(c['source_hex'])[n:n+2],'little')) for n in range(0,len(c['source_hex'])//2,2)]
        # The external compiler is function-oriented; an internal backward edge
        # would continue execution beyond our one-observed-block oracle boundary.
        if any(i.flow!='linear' and i.target is not None and c['pc']<=i.target<c['pc']+len(ops)*2 for i in ops):
            excluded.append(c['name']); continue
        cases.append(c)
    # Additional unchanged F355 blocks exercise FP lowering absent in our emitter.
    # Restrict to bounded register-only spans and an external branch/return.
    candidates=[]
    safe_integer={'nop','clrt','sett','movi','addi','mov','add','sub','and','or','xor','tst','eq','hi','hs','gt','ge','movt'}
    for line in (inventory/'blocks.jsonl').read_text().splitlines():
        row=json.loads(line)
        if row['mmu'] or row['origin']!='main_image_match': continue
        code=bytes.fromhex(row['source_hex']); ops=list(struct.unpack('<'+'H'*(len(code)//2),code))
        if not 3<=len(ops)<=24: continue
        fp=0; valid=True; transfer=[]
        for j,op in enumerate(ops):
            ins=decode(row['pc']+j*2,op)
            if (op&0xf00f) in (0xf000,0xf001,0xf002,0xf003,0xf004,0xf005,0xf00c,0xf00e): fp+=1
            elif ins.kind in safe_integer: pass
            elif ins.kind in ('bra','bt','bf','rts'):
                if j!=len(ops)-(2 if ins.delayed else 1): valid=False; break
                if ins.target is not None and row['pc']<=ins.target<row['pc']+len(code): valid=False; break
                transfer.append(ins.kind)
            else: valid=False; break
        if valid and fp and transfer: candidates.append((row,fp,transfer[-1]))
    shapes=set()
    for row,fp,end in sorted(candidates,key=lambda x:(-x[1],x[0]['pc'])):
        shape=row['source_hex']
        if shape in shapes: continue
        shapes.add(shape)
        for seed in (0,1,853,62293):
            pc=row['pc']; source=bytes.fromhex(shape); s=state(seed,pc)
            values=[0.125,1.25,3.5,16.0,0.003,1024.0,8.25,0.75]
            for j in range(32): s[24+j]=struct.unpack('<I',struct.pack('<f',values[(j+seed)%len(values)]))[0]
            s[66]=0x40000|(seed&1); s[58]=0x8cffee00
            cases.append(dict(name=f'f355-fp-{pc:08x}-{seed}',pc=pc,source_hex=shape,
                              steps=len(source)//2-int(end in ('bra','rts')),state=s,
                              patches=[(pc&0xffffff,source)],return_exit=end=='rts',
                              origin=dict(kind='f355-fp',inventory_id=row['id'],source_sha256=digest_bytes(source),fp_instructions=fp)))
        if len(shapes)>=12: break
    output.mkdir(parents=True,exist_ok=False)
    write_suite(output/'suite.bin',cases)
    functions={}; mapping=[]; logs=[]
    for c in cases:
        key=(c['pc'],c['source_hex'])
        if key not in functions:
            number=len(functions); name=f'f355_probe_{number}'
            functions[key]=name
            pc=c['pc']; end=pc+len(c['source_hex'])//2
            base=(pc&0xe0000000)|0x0c010000
            if image[(pc&0x1fffffff)-0x0c010000:(pc&0x1fffffff)-0x0c010000+len(c['source_hex'])//2].hex()!=c['source_hex']:
                raise ValueError('Selected bytes do not match original executable')
            proc=subprocess.run([str(translator.resolve()),'emit','--image',str(binary.resolve()),'--base',hex(base),
                '--function',f'{hex(pc)}:{hex(end)}:{name}','--out',str((output/f'unit_{number}.cpp').resolve()),'--no-fold','--no-irq'],capture_output=True,text=True,check=True)
            logs.append(dict(function=name,stdout=proc.stdout,stderr=proc.stderr))
        mapping.append(functions[key])
    text=['#include "dream/runtime/sh4/abi.h"','using dream::sh4::Ctx; using dream::Memory;']
    # Emitted symbols live in namespace dream::gen.
    text.append('namespace dream::gen {')
    text.extend(f'void {name}(Ctx&,Memory&);' for name in functions.values())
    text.append('}')
    text += [f'uint32_t case_count() {{ return {len(cases)}u; }}',
             'uint32_t case_steps(uint32_t id) { static const uint32_t n[]={'+','.join(str(c['steps']) for c in cases)+'}; return n[id]; }',
             'void run_case(uint32_t id,Ctx& c,Memory& m) { switch(id) {']
    for i,(c,name) in enumerate(zip(cases,mapping)):
        suffix=' c.pc=c.pr;' if c.get('return_exit') else ''
        text.append(f'case {i}: dream::gen::{name}(c,m);{suffix} return;')
    text.append('default: throw std::runtime_error("bad case"); }}')
    (output/'mapping.cpp').write_text('\n'.join(text)+'\n')
    manifest=dict(schema=1,upstream=PIN,functions=len(functions),fp_blocks=len(shapes),excluded_internal_edges=excluded,
                  suite_sha256=digest(output/'suite.bin'),binary_sha256=digest(binary),translator_sha256=digest(translator),
                  cases=[{k:v for k,v in c.items() if k!='patches'} for c in cases],emit_logs=logs,
                  generated={p.name:digest(p) for p in output.glob('*.cpp')})
    (output/'suite.json').write_text(json.dumps(manifest,indent=2)+'\n')
    print(f'Prepared {len(cases)} cases / {len(functions)} unchanged F355 spans, including {len(shapes)} FP spans')

def digest_bytes(b): return hashlib.sha256(b).hexdigest()

def compare(suite,reference):
    meta=json.loads((suite/'suite.json').read_text()); run=json.loads((reference/'run.json').read_text(encoding='utf-8-sig'))
    if digest(suite/'suite.bin')!=meta['suite_sha256'] or run['oracle_suite_sha256']!=meta['suite_sha256']: raise ValueError('Suite identity mismatch')
    if json.loads((reference/'process-exit.json').read_text(encoding='utf-8-sig'))['exit_code'] or 'Flycast has stopped:' in (reference/'flycast.log').read_text(): raise ValueError('Oracle failed')
    a,b=results(reference/'oracle-results.bin'),results(suite/'dream-results.bin')
    if len(a)!=len(b) or len(a)!=len(meta['cases']): raise ValueError('Wrong result count')
    differences=[]
    for i,((s,m),(ss,mm)) in enumerate(zip(a,b)):
        diff=[dict(field=FIELDS[j],expected=s[j],actual=ss[j]) for j in range(69) if s[j]!=ss[j]]
        if diff or m!=mm: differences.append(dict(case=meta['cases'][i]['name'],fields=diff,ram_equal=m==mm))
    report=dict(passed=not differences,cases=len(a),functions=meta['functions'],fp_blocks=meta['fp_blocks'],
                compared='69 CPU words and every changed main-RAM byte',differences=differences,
                upstream=PIN,oracle=str(reference.resolve()),suite_sha256=meta['suite_sha256'],
                limits=['Controlled inputs to bounded original-code spans, not gameplay validation.',
                        'Boundary adapter stops at external control transfers; no CPU fallback.',
                        'No hardware runtime, interrupt timing or production ABI integration tested.'])
    (suite/'validation.json').write_text(json.dumps(report,indent=2)+'\n'); print(json.dumps(report,indent=2))
    if differences: raise SystemExit(1)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__); sub=p.add_subparsers(dest='command',required=True)
    a=sub.add_parser('prepare'); a.add_argument('inventory',type=Path); a.add_argument('binary',type=Path); a.add_argument('translator',type=Path); a.add_argument('output',type=Path)
    a=sub.add_parser('compare'); a.add_argument('suite',type=Path); a.add_argument('reference',type=Path)
    a=p.parse_args()
    if a.command=='prepare': prepare(a.inventory,a.binary,a.translator,a.output)
    else: compare(a.suite,a.reference)
