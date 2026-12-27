"""Differential prefixes of the sampled race-setup control/iteration regions."""
import json
import struct
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from boot import run,save,state,write_suite,compact
from driving_queue_check import equal
from sh4 import decode

DIRECTORY=ROOT/'private/recomp/static-v1/menu-transitions'


def check():
    directory=ROOT/'private/recomp/static-v1/feasibility/generated'
    generation=read(directory/'generation.json');original=read(ROOT/generation['original_generation']['path'])
    ops=dict(original['locations']);ops.update(read(directory/'expansion.json')['locations'])
    regions={r['entry']:r for r in read(directory/'driving-fast.json')['regions']}
    selected=(0xc095540,0xc095554,0xc0955c0,0xc09561c,0xc095622)
    code=[(p&0xffffff,struct.pack('<H',op)) for p,op in sorted(ops.items()) if 0xc095520<=p<=0xc095640]
    literals={decode(p,op,host=True).target for p,op in ops.items()
        if 0xc095520<=p<=0xc095640 and decode(p,op,host=True).kind=='pcload'}
    cases=[];names=[]
    for entry in selected:
        region=regions[entry];steps=len(region['linear'])+int(region['branch'] is not None)
        for alias in (0,0x80000000,0xa0000000):
            for value in (0,1,45):
                for prefix in range(1,steps+1):
                    s=state(len(cases),entry|alias);s[57]=0x700000f0
                    s[:16]=[alias|0xc700000 for _ in range(16)]
                    s[0]=0;s[1]=value%3;s[8]=value&1;s[9]=value&1
                    s[14]=alias|0xc700000;s[15]=alias|0xc701000
                    table=bytearray(4096)
                    for offset in range(0,len(table),4):struct.pack_into('<I',table,offset,alias|0xc706000)
                    struct.pack_into('<I',table,value*56,value)
                    struct.pack_into('<I',table,value*56+44,value&1)
                    patches=code+[(0x95560,b'\x08\x08\x08\x08\x08'),
                        (0x700000,struct.pack('<I',value)+bytes(4092)),(0x704000,bytes(table)),(0x706000,bytes(4096))]
                    for literal in literals:
                        target=alias|0xc704000
                        if literal==decode(0xc0955da,ops[0xc0955da],host=True).target:target=alias|0xc095520
                        patches.append((literal&0xffffff,struct.pack('<I',target)))
                    cases.append(dict(state=s,steps=prefix,patches=patches))
                    names.append(dict(entry=entry,alias=alias,value=value,prefix=prefix))
    DIRECTORY.mkdir(parents=True,exist_ok=True);suite=DIRECTORY/'regions.bin';write_suite(suite,cases)
    save(DIRECTORY/'region-fixtures.json',dict(generation=identity(directory/'driving-fast.json'),suite=identity(suite),cases=names))
    results=[]
    for budget in (1000000,17,1):
        reference=run('transition-region-reference',mode='off',suite=suite,cycle_budget=budget)
        native=run('transition-region-native',suite=suite,strict=True,fast='on',cycle_budget=budget)
        equal(reference,native);counter=read(native/'static-report.json')
        if not counter['fast_instructions'] or counter['stale'] or counter['declined']:
            raise ValueError('Transition regions did not complete cleanly')
        results.append(dict(cycle_budget=budget,reference=compact(reference),native=compact(native)))
    save(DIRECTORY/'region-check.json',dict(passed=True,cases=len(cases),runs=results))
    print(json.dumps(dict(passed=True,cases=len(cases),budgets=[r['cycle_budget'] for r in results])),flush=True)


if __name__=='__main__':check()
