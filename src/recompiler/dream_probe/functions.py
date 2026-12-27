"""Compile audited, unchanged F355 functions and compare complete returns with Flycast."""
import argparse
from collections import Counter
import hashlib
import json
import contextlib
import io
import shutil
import tempfile
from pathlib import Path
import struct
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from prepare import state
from protocol import write_suite,results,FIELDS
from prepare_probe import PIN,digest

IMAGE_HASH='bf4d89d5ad20db276bd58c24e9f7c6b874d53b18ae000aaed75845fe3ace6a20'
BASE=0x8c010000
STOP=0x8cffee00
# Addresses and inferred descriptions, not redistributed game instruction bytes.
# Boundaries are checked against upstream discovery and preserved in the private manifest.
ROOTS={0x8c02005e:'startup-clear-loop',0x8c0851a0:'clear-range-loop',
       0x8c021740:'conditional-table-read',0x8c021780:'minimum-table-loop',
       0x8c021a20:'four-calls-byte-copy',0x8c021b40:'four-calls-input-update',
       0x8c0259e0:'float-table-loop',0x8c027ae0:'conditional-float-divide',
       0x8c027b40:'float-multiply-accumulate',0x8c03c3c0:'float-subtract-store'}
CALLEES={0x8c021a20:0x8c021ae0,0x8c021b40:0x8c021b80}

def read(p): return json.loads(p.read_text(encoding='utf-8-sig'))
def run(args): return subprocess.run([str(a) for a in args],capture_output=True,text=True,check=True)

def prepare(inventory,binary,translator,output):
    if digest(binary)!=IMAGE_HASH: raise ValueError('Audited function fixtures require this exact USA executable')
    image=binary.read_bytes()
    output.mkdir(parents=True,exist_ok=False)
    discovery=output/'discovery.json'
    log=run([translator,'discover','--image',binary,'--base',hex(BASE),'--out',discovery])
    functions={int(f['entry'],16):f for f in read(discovery)['functions']}
    selected={pc:functions[pc] for pc in sorted(set(ROOTS)|set(CALLEES.values()))}
    observed={json.loads(l)['pc']&0x1fffffff for l in (inventory/'blocks.jsonl').read_text().splitlines()}
    def literal(pc): return struct.unpack_from('<I',image,pc-BASE)[0]
    cases=[]
    for pc,label in ROOTS.items():
        for seed in range(16):
            s=state(seed,pc); s[15]=0x8cef0000; s[58]=STOP; s[66]=0x40000|(seed&1)
            patches=[(0x10000,image)]
            def patch(addr,data): patches.append((addr&0xffffff,data))
            def words(addr,values): patch(addr,struct.pack('<'+'I'*len(values),*values))
            def fp(v): return struct.unpack('<I',struct.pack('<f',v))[0]
            values=[0.0,0.125,-0.75,1.25,3.5,-16.0,1024.0,8.25]
            for j in range(32): s[24+j]=fp(values[(seed+j)%len(values)])
            expected={}
            if pc in (0x8c02005e,0x8c0851a0):
                start=0x8c800100; length=(0,1,3,32)[seed%4]*4
                patch(start,bytes([0xa5])*128)
                if pc==0x8c02005e:
                    s[0]=0x8c800000; words(s[0],[start,start+length])
                else: s[4]=start; s[5]=start+length
                expected={'clear_address':start,'clear_bytes':length}
            elif pc==0x8c021740:
                s[4]=seed%4; table=literal(0x8c021764)
                pointer=0 if seed%3==0 else 0x8c810000
                words(table+s[4]*40,[pointer]); words(0x8c810000,[2 if seed%3==1 else 1])
                expected={'r0':int(seed%3==1)}
            elif pc==0x8c021780:
                entries=[(seed*17+j*31)%97 for j in range(4)]
                words(literal(0x8c0217b0)+32,[entries[0]])
                for j in range(1,4): words(literal(0x8c0217b4)+j*40,[entries[j]])
                expected={'r0':min(entries)}
            elif pc in CALLEES:
                # The original literal addresses and callees are left intact.
                # Four records exercise distinct input bytes and previous values.
                table=literal(0x8c021b14 if pc==0x8c021a20 else 0x8c021c08)
                patch(table,bytes((j*13+seed*29)&255 for j in range(4*96)))
            elif pc==0x8c027ae0:
                words(literal(0x8c027b30),[seed%4])
            elif pc==0x8c03c3c0:
                s[4]=0x8c800000; s[5]=0x8c800004
            end=int(selected[pc]['end'],16)
            source=image[pc-BASE:end-BASE]
            cases.append(dict(name=f'{label}-{seed}',pc=pc,steps=4096,stop_pc=STOP,
                              source_hex=source.hex(),state=s,patches=patches,
                              expected=expected,returns=5 if pc in CALLEES else 1))
    write_suite(output/'suite.bin',cases)
    args=[translator,'emit','--image',binary,'--base',hex(BASE),'--out',output/'unit_0.cpp','--no-fold','--trace']
    disassembly=[]
    for pc,f in selected.items():
        end=int(f['end'],16)
        args+=['--function',f'{hex(pc)}:{hex(end)}:f355_function_{pc:08x}']
        disassembly.append(run([translator,'disasm','--image',binary,'--base',hex(BASE),'--start',hex(pc),'--count',str((end-pc)//2)]).stdout)
    emitted=run(args)
    generated=(output/'unit_0.cpp').read_text()
    if 'unimplemented(' in generated or 'sq_flush(' in generated or 'sq_write' in generated:
        raise ValueError('Selected functions contain an unsupported instruction or store queue')
    (output/'disassembly.txt').write_text('\n'.join(disassembly))
    text=['#include "dream/runtime/sh4/abi.h"','using dream::sh4::Ctx; using dream::Memory;',
          f'uint32_t case_count() {{ return {len(cases)}u; }}',
          'uint32_t case_steps(uint32_t) { return 4096u; }',
          'void run_case(uint32_t,Ctx& c,Memory& m) { dream::sh4::run_guest(c,m,c.pc); }']
    (output/'mapping.cpp').write_text('\n'.join(text)+'\n')
    manifest=dict(schema=2,kind='whole-functions',upstream=PIN,functions=len(selected),roots=len(ROOTS),
                  selected=[dict(**f,observed_entry=(pc&0x1fffffff) in observed) for pc,f in selected.items()],
                  suite_sha256=digest(output/'suite.bin'),binary_sha256=digest(binary),translator_sha256=digest(translator),
                  discovery_log=log.stderr,emit_log=emitted.stderr,
                  cases=[{k:v for k,v in c.items() if k!='patches'} for c in cases],
                  generated={p.name:digest(p) for p in output.glob('*.cpp')})
    (output/'suite.json').write_text(json.dumps(manifest,indent=2)+'\n')
    print(f'Prepared {len(cases)} return-boundary cases, {len(ROOTS)} roots and {len(selected)} original functions')

def compare(suite,reference):
    meta=read(suite/'suite.json'); run_meta=read(reference/'run.json')
    if digest(suite/'suite.bin')!=meta['suite_sha256'] or run_meta['oracle_suite_sha256']!=meta['suite_sha256']:
        raise ValueError('Suite identity mismatch')
    if run_meta['aot_mode']!='off' or read(reference/'process-exit.json')['exit_code'] or 'Flycast has stopped:' in (reference/'flycast.log').read_text():
        raise ValueError('Independent interpreter oracle failed')
    flow=read(reference/'oracle-flow.json'); faults=read(reference/'oracle-exceptions.json')
    if not flow['complete'] or not faults['complete'] or any(faults['cases']): raise ValueError('Incomplete/faulting oracle')
    a,b=results(reference/'oracle-results.bin'),results(suite/'dream-results.bin')
    if len(a)!=len(b) or len(a)!=len(meta['cases']) or len(flow['cases'])!=len(a) or len(faults['cases'])!=len(a): raise ValueError('Result count mismatch')
    differences=[]
    for i,((s,m),(ss,mm)) in enumerate(zip(a,b)):
        case=meta['cases'][i]
        if not flow['cases'][i]['reached'] or flow['cases'][i]['stop_pc']!=STOP: raise ValueError('Missing root return')
        diff=[dict(field=FIELDS[j],expected=s[j],actual=ss[j]) for j in range(69) if s[j]!=ss[j]]
        if diff or m!=mm: differences.append(dict(case=case['name'],fields=diff,ram_equal=m==mm))
        expected=case['expected']
        if 'r0' in expected and s[0]!=expected['r0']: raise ValueError('Independent table result expectation failed')
        if 'clear_bytes' in expected:
            start=expected['clear_address']&0xffffff
            if any(m.get(start+j)!=0 for j in range(expected['clear_bytes'])): raise ValueError('Clear did not write expected zero bytes')
    returns=(suite/'native-returns.txt').read_text().splitlines()
    if len(returns)!=sum(c['returns'] for c in meta['cases']): raise ValueError('Native call/return trace count differs')
    callee_returns=Counter(int(line.split()[0],16) for line in returns)
    for callee in CALLEES.values():
        f=next(f for f in meta['selected'] if int(f['entry'],16)==callee)
        count=sum(n for pc,n in callee_returns.items() if callee<=pc<int(f['end'],16))
        if count!=64: raise ValueError('Four-call callee was not executed 64 times')
    report=dict(passed=not differences,cases=len(a),roots=meta['roots'],functions=meta['functions'],
                native_returns=len(returns),oracle_steps=sum(c['steps'] for c in flow['cases']),
                compared='69 architectural CPU words and every changed main-RAM byte at the root return',
                differences=differences,oracle=str(reference.resolve()),suite_sha256=meta['suite_sha256'],upstream=PIN,
                limits=['Controlled inputs to complete unchanged functions, not captured gameplay states.',
                        'Native callee lookup uses upstream ABI; no SH-4 interpreter is linked into this harness.',
                        'PC is materialized from the validated root return at the C++ ABI boundary.',
                        'No hardware runtime or interrupt/cycle equivalence is claimed.'])
    (suite/'validation.json').write_text(json.dumps(report,indent=2)+'\n'); print(json.dumps(report,indent=2))
    if differences: raise SystemExit(1)

def check(suite,reference):
    """Reject independently corrupted CPU, trace, fault and return-boundary evidence."""
    with contextlib.redirect_stdout(io.StringIO()): compare(suite,reference)
    def cpu(path):
        data=bytearray(path.read_bytes()); data[12+4+24*4]^=1; path.write_bytes(data)
    def incomplete(path): path.write_bytes(path.read_bytes()[:-8])
    def missing_return(path): path.write_text('\n'.join(path.read_text().splitlines()[1:])+'\n')
    def missing_boundary(path):
        data=read(path); data['cases'][0]['reached']=False; path.write_text(json.dumps(data))
    def fault(path):
        data=read(path); data['cases'][0]={'pc':BASE,'event':0x180}; path.write_text(json.dumps(data))
    corruptions=[('FP register','native','dream-results.bin',cpu),
                 ('incomplete native result','native','dream-results.bin',incomplete),
                 ('missing native return','native','native-returns.txt',missing_return),
                 ('unreached oracle boundary','oracle','oracle-flow.json',missing_boundary),
                 ('unexpected oracle fault','oracle','oracle-exceptions.json',fault)]
    for name,side,file,mutate in corruptions:
        with tempfile.TemporaryDirectory(prefix='function-negative-',dir=suite.parent) as temp:
            root=Path(temp); native=root/'native'; oracle=root/'oracle'; native.mkdir(); oracle.mkdir()
            # Link the large immutable fixture; only small evidence files are copied.
            (native/'suite.bin').hardlink_to(suite/'suite.bin')
            for f in ('suite.json','dream-results.bin','native-returns.txt'): shutil.copy2(suite/f,native/f)
            for f in ('run.json','process-exit.json','flycast.log','oracle-flow.json','oracle-exceptions.json','oracle-results.bin'):
                shutil.copy2(reference/f,oracle/f)
            mutate((native if side=='native' else oracle)/file)
            try:
                with contextlib.redirect_stdout(io.StringIO()): compare(native,oracle)
            except (ValueError,SystemExit): pass
            else: raise ValueError(f'Comparator accepted corruption: {name}')
    report={'passed':True,'rejected':[c[0] for c in corruptions]}
    (suite/'negative-checks.json').write_text(json.dumps(report,indent=2)+'\n')
    print(f'{len(corruptions)} complete-function corruption checks passed')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__); sub=parser.add_subparsers(dest='command',required=True)
    p=sub.add_parser('prepare')
    for name in ('inventory','binary','translator','output'): p.add_argument(name,type=Path)
    for command in ('compare','check'):
        p=sub.add_parser(command); p.add_argument('suite',type=Path); p.add_argument('reference',type=Path)
    a=parser.parse_args()
    if a.command=='prepare': prepare(a.inventory,a.binary,a.translator,a.output)
    elif a.command=='compare': compare(a.suite,a.reference)
    else: check(a.suite,a.reference)
