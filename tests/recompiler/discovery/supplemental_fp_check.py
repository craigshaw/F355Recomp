"""Check newly emitted FP register variants at admitted PCs against Flycast."""
import argparse
import struct
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from boot import run,save,state,write_suite,compact
from dream_live.fp import descriptor
from driving_queue_check import equal


def check(directory):
    directory.mkdir(parents=True,exist_ok=True)
    generated=ROOT/'private/recomp/static-v1/feasibility/generated'
    extra=read(generated/'fp.json');locations=read(generated/'expansion.json')['locations']
    entries={}
    for pc,op in locations:
        if op in extra['opcode_list']:entries.setdefault(op,pc)
    if set(entries)!=set(extra['opcode_list']):raise ValueError('Missing admitted supplemental kernel')
    cases=[];names=[]
    def add(op,pc,mode,a=0x3fa00000,b=0xbf400000,c=0x3f800001):
        kind,n,m=descriptor(op)
        s=state(len(cases),pc);s[57]=0x700000f0;s[66]=mode
        s[24:56]=[0x3f000000+j*0x10001 for j in range(32)]
        s[24]=c;s[24+n]=a;s[24+m]=b;s[65]=0x3fc00000
        cases.append(dict(state=s,steps=1,patches=[(pc&0xffffff,struct.pack('<H',op))]))
        names.append(dict(opcode=op,pc=pc,mode=mode,kind=kind))
    # These supplementary kernels are register operations, so one-step cases
    # isolate their destination, untouched registers, T and exact cycle charge.
    memory={'LoadIndex','StoreIndex','Load','LoadPost','Store','StorePre','FpulLoad','FpulStore'}
    for op,pc in sorted(entries.items()):
        if descriptor(op)[0] in memory:raise ValueError('Add memory fixtures for new memory kernels')
        for mode in (0,1,0x240000,0x240001):add(op,pc|0x80000000,mode)
    # Exercise the observed missing FMAC encoding across canonical aliases,
    # rounding/denormal modes, cancellation, overflow and exceptional operands.
    values=[(0,0x80000000,0x3f800001),(0x00800000,0x80800000,0x3f800001),
        (0x7f7fffff,0x7f7fffff,0x3f800001),(0x3f800001,0xbf800000,0x3f800001),
        (0x7fc12345,0x3f800000,0x3f800000),(0x7f800000,0xff800000,0x3f800000),
        (1,0x80000001,0x3f800001),(0xbf800000,0x3f800001,0x3f800001)]
    if 0xf2ce in entries:
        for alias in (0,0x80000000,0xa0000000):
            for mode in (0,1,0x240000,0x240001):
                for a,b,c in values:add(0xf2ce,entries[0xf2ce]|alias,mode,a,b,c)
    suite=directory/'supplemental-fp.bin';write_suite(suite,cases)
    save(directory/'fixtures.json',dict(generation=identity(generated/'fp.json'),suite=identity(suite),cases=names))
    reference=run('supplemental-fp-reference',mode='off',suite=suite)
    native=run('supplemental-fp-native',suite=suite,strict=True,fast='off')
    equal(reference,native);counters=read(native/'static-report.json')
    if counters['native']!=len(cases) or counters['stale'] or counters['declined']:
        raise ValueError('Supplemental FP kernels did not retire exactly once')
    result=dict(passed=True,cases=len(cases),kernels=len(entries),reference=compact(reference),native=compact(native),
        game_instruction_interpreter_fallback=0,
        limits=['Reference deliberately interprets synthetic one-instruction fixtures.',
                'This checks the affected FP kernels, not full gameplay or performance.'])
    save(directory/'check.json',result);print(dict(passed=True,cases=len(cases),kernels=len(entries)),flush=True)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--directory',type=Path,default=ROOT/'private/recomp/static-v1/race-cycle/supplemental-fp')
    check(p.parse_args().directory.resolve())
