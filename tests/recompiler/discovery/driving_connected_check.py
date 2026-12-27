"""Joined real geometry regions: all prefixes, aliases, FP modes and queue exits."""
import argparse
import struct
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from boot import run,save,state,write_suite,compact
from driving_queue_check import equal
from sh4 import decode

DIRECTORY=ROOT/'private/recomp/static-v1/driving-sustained'


def fixtures():
    generation=ROOT/'private/recomp/static-v1/feasibility/generated/driving-fast.json'
    record=read(generation);ops=dict(record['opcodes']);regions={r['entry']:r for r in record['regions']}
    cases=[];names=[];store=0xc01008a
    if ops[store]!=0x2102:raise ValueError('Expected actual queue/QACR setup store')
    for address,value in [(0xff000038,0x0c)]+[(0xe0000000+j*4,0x12340000+j*0x101) for j in range(16)]:
        s=state(len(cases),store|0x80000000);s[57]=0x700000f0;s[0]=value;s[1]=address
        cases.append(dict(state=s,steps=1,patches=[(store&0xffffff,struct.pack('<H',ops[store]))]))
        names.append(dict(kind='hardware-setup',address=address))
    for entry in (0xc0490a0,0xc0d22b0,0xc0d2400,0xc0d2450,0xc0c5df6,0xc0c5dfe,0xc0c5e34,0xc0bdea2):
        region=regions[entry]
        if not region.get('connected'):raise ValueError('Expected a connected real region: '+hex(entry))
        locations=region['linear']+([region['branch']] if region['branch'] else [])+([region['slot']] if region['slot'] else [])
        code=struct.pack('<'+'H'*len(locations),*(ops[p] for p in locations))
        steps=len(region['linear'])+int(region['branch'] is not None)
        for alias in (0,0x80000000,0xa0000000):
            for mode in (0x40000,0x340001):
                size=8 if mode&0x100000 else 4
                for budget in range(1,steps+1):
                    s=state(len(cases),entry|alias);s[57]=0x700000f0;s[66]=mode
                    s[:16]=[alias|0xc701000+j*256 for j in range(16)]
                    s[24:56]=[0x3f800000+j*0x1001 for j in range(32)]
                    s[58]=(entry+len(code))|alias;s[0]=budget&1;s[3]=1 if budget&1 else 3
                    s[4]=alias|0xc704000;s[14]=alias|0xc701000
                    # Exercise both an interior real queue flush and continued
                    # ordinary RAM PREF execution, with both conditional exits.
                    if entry in (0xc0c5df6,0xc0c5dfe,0xc0c5e34,0xc0bdea2):
                        s[6]=(0xe0700000 if alias else 0xc703000)+3*size
                        # A queue address is useful for checking this early
                        # flush exit, but is not a valid later vertex stream.
                        if entry==0xc0c5dfe and alias==0xa0000000 and budget<=8:s[4]=0xe0700020-32
                    patches=[(entry&0xffffff,code),(0x701000,struct.pack('<I',0x3f800000)*1024),
                        (0x704000,bytes(4096))]
                    if entry==0xc0bdea2:
                        literal=next(decode(p,ops[p],host=True).target for p in locations
                            if decode(p,ops[p],host=True).kind=='pcload')
                        patches += [(literal&0xffffff,struct.pack('<I',alias|0xc705000)),
                            (0x705000,struct.pack('<I',0x3f800000)*16)]
                    if 0xc0c5d80<=entry<0xc0c5f00:
                        # Taken internal branches may reach a later vertex
                        # path within the requested outer-step budget.
                        first,last=0xc0c5d80,0xc0c6000
                        patches[0]=(first&0xffffff,struct.pack('<'+'H'*((last-first)//2),
                            *(ops.get(p,0x0009) for p in range(first,last,2))))
                    cases.append(dict(state=s,steps=budget,patches=patches))
                    names.append(dict(entry=entry,alias=alias,mode=mode,budget=budget))
        if entry in (0xc0d22b0,0xc0d2400):
            addresses=[0x8cffffc0,0xe0000000,0xe000003c]
            if entry==0xc0d2400:addresses.append(entry|0x80000000)
            for address in addresses:
                s=state(len(cases),entry|0x80000000);s[57]=0x700000f0;s[66]=0x40000
                s[4]=address;s[24:56]=[0x3f800000+j*0x1111 for j in range(32)]
                s[58]=s[56]+len(code)
                cases.append(dict(state=s,steps=steps,patches=[(entry&0xffffff,code)]))
                names.append(dict(entry=entry,kind='bulk-transfer-boundary',address=address))
    suite=DIRECTORY/'connected.bin';write_suite(suite,cases)
    save(DIRECTORY/'connected-fixtures.json',dict(generation=identity(generation),suite=identity(suite),cases=names))
    return suite,names


def check():
    DIRECTORY.mkdir(parents=True,exist_ok=True);suite,names=fixtures();results=[]
    for budget in (1000000,17,1):
        reference=run('driving-connected-reference',mode='off',suite=suite,cycle_budget=budget)
        native=run('driving-connected-native',suite=suite,strict=True,fast='on',cycle_budget=budget)
        equal(reference,native)
        counters=read(native/'static-report.json')
        if not counters['fast_instructions'] or counters['stale'] or counters['declined']:
            raise ValueError('Joined native paths did not complete cleanly')
        results.append(dict(cycle_budget=budget,reference=compact(reference),native=compact(native),
            fast_instructions=counters['fast_instructions'],code_checks=counters['fast_code_checks']))
    save(DIRECTORY/'connected-check.json',dict(passed=True,cases=len(names),runs=results))
    print(dict(passed=True,cases=len(names),budgets=[r['cycle_budget'] for r in results]),flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--directory',type=Path,default=DIRECTORY)
    DIRECTORY=parser.parse_args().directory.resolve();check()
