"""Guarded FMOV keeps Flycast's wide bus access, including queue offset 60."""
import struct
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from boot import run,save,state,write_suite,compact
from sh4 import decode
from driving_queue_check import equal

DIRECTORY=ROOT/'private/recomp/static-v1/driving-sustained'


def check():
    DIRECTORY.mkdir(parents=True,exist_ok=True)
    generation=ROOT/'private/recomp/static-v1/feasibility/generated/driving-fast.json'
    ops=dict(read(generation)['opcodes']);selected={}
    kinds={'fmov_load','fmov_post','fmov_indexload','fmov_store','fmov_pre','fmov_indexstore'}
    for pc,op in sorted(ops.items()):
        ins=decode(pc,op,host=True)
        if ins.kind not in kinds:continue
        load=ins.kind in ('fmov_load','fmov_post','fmov_indexload')
        base=ins.m if load else ins.n;reg=ins.n if load else ins.m
        if base==0:continue
        selected.setdefault((ins.kind,reg&1),(pc,ins,base))
    if len(selected)!=12:raise ValueError('Missing real transfer kinds/register parities')
    cases=[];names=[]
    for (kind,odd),(pc,ins,base) in sorted(selected.items()):
        for address in (0xc700004,0x8c700004,0xac700004,0xe0000000,0xe000003c,0xe3fffffc):
            for mode in (0x40000,0x140000,0x340001):
                size=8 if mode&0x100000 else 4
                s=state(len(cases),pc|0x80000000);s[57]=0x700000f0;s[66]=mode
                s[24:56]=[0x3f800000+j*0x1111 for j in range(32)]
                s[0]=16;s[base]=(address-16 if 'index' in kind else address+size if kind=='fmov_pre' else address)&0xffffffff
                cases.append(dict(state=s,steps=1,patches=[(pc&0xffffff,struct.pack('<H',ops[pc])),
                    (0x700000,struct.pack('<16I',*[0x87654321+j for j in range(16)]))]))
                names.append(dict(pc=pc,kind=kind,odd=odd,address=address,mode=mode))
    suite=DIRECTORY/'guarded-transfers.bin';write_suite(suite,cases)
    save(DIRECTORY/'guarded-transfer-fixtures.json',dict(generation=identity(generation),suite=identity(suite),cases=names))
    reference=run('guarded-transfers-reference',mode='off',suite=suite)
    native=run('guarded-transfers-native',suite=suite,strict=True,fast='off')
    equal(reference,native);report=read(native/'static-report.json')
    if report['fast_instructions'] or report['native']!=len(cases) or report['stale'] or report['declined']:
        raise ValueError('Guarded transfer cases did not retire exactly once')
    save(DIRECTORY/'guarded-transfer-check.json',dict(passed=True,cases=len(cases),
        reference=compact(reference),native=compact(native)))
    print(dict(passed=True,cases=len(cases),path='guarded-native'),flush=True)


if __name__=='__main__':check()
