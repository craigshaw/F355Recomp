"""Real queue-flush regions: RAM effects, self-overwrite and exact boundaries."""
import sys
import argparse
import struct
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from boot import run,save,state,write_suite,compact,stopped_evidence
from driving_queue_check import equal

DIRECTORY=ROOT/'private/recomp/static-v1/driving-parity'


def fixtures():
    generation=ROOT/'private/recomp/static-v1/feasibility/generated/driving-fast.json'
    record=read(generation);ops=dict(record['opcodes']);regions={r['entry']:r for r in record['regions']}
    cases=[];names=[];store=0xc01008a
    if ops[store]!=0x2102:raise ValueError('Expected actual QACR/buffer store instruction')
    def initialise(address,value):
        s=state(len(cases),store|0x80000000);s[57]=0x700000f0;s[0]=value;s[1]=address
        cases.append(dict(state=s,steps=1,patches=[(store&0xffffff,struct.pack('<H',ops[store]))]))
        names.append(dict(kind='hardware-setup',address=address,value=value))
    initialise(0xff000038,0x0c) # Original host installs its area-3 RAM handler.
    for i in range(16):initialise(0xe0000000+i*4,0x12340000+i*0x101)
    for entry in (0xc0bdd42,0xc0c5dfe,0xc0c5e04):
        r=regions[entry];locations=r['linear']+([r['branch']] if r['branch'] else [])+([r['slot']] if r['slot'] else [])
        code=struct.pack('<'+'H'*len(locations),*(ops[p] for p in locations))
        # Keep this fixture bounded at its original first flush; connected
        # continuation paths have their own differential suite.
        from sh4 import decode
        length=next(j+1 for j,p in enumerate(r['linear']) if decode(p,ops[p],host=True).kind=='pref')
        for destination in (0xe0700000,0xe0700020,0xe070003f,0x8c700000,0xe4000000,0xe0000000|(entry&0xffffff)):
            if entry==0xc0c5e04 and (destination&3 or destination==0xe4000000):continue
            for budget in sorted({1,max(1,length-1),length}):
                s=state(len(cases),entry|0x80000000);s[57]=0x700000f0;s[66]=0x40000
                s[:16]=[0x8c701000+i*256 for i in range(16)];s[24:56]=[0x3f800000+i*0x1001 for i in range(32)]
                if entry==0xc0bdd42:s[0]=destination
                elif entry==0xc0c5dfe:s[4]=(destination-32)&0xffffffff
                else:s[6]=destination+12
                patches=[(0x700000,bytes([0xa5])*128),(entry&0xffffff,code)]
                cases.append(dict(state=s,steps=budget,patches=patches))
                names.append(dict(entry=entry,destination=destination,budget=budget))
    # FPSCR/FPUL stack transfers also need the region-wide FD check, even
    # when the region contains no arithmetic or FMOV instruction.
    from sh4 import decode
    for kind in ('push_fpscr','pop_fpul'):
        index,r=min(((j,r) for r in record['regions'] for j,p in enumerate(r['linear'])
            if decode(p,ops[p],host=True).kind==kind),key=lambda pair:pair[0])
        locations=r['linear']+([r['branch']] if r['branch'] else [])+([r['slot']] if r['slot'] else [])
        s=state(len(cases),r['entry']|0x80000000);s[57]=0x700080f0
        s[:16]=[0x8c701000+i*256 for i in range(16)]
        cases.append(dict(state=s,steps=index+1,patches=[(r['entry']&0xffffff,struct.pack('<'+'H'*len(locations),*(ops[p] for p in locations)))]))
        names.append(dict(entry=r['entry'],kind='disabled-'+kind))
    suite=DIRECTORY/'direct-flush.bin';write_suite(suite,cases)
    # A successor hint must still check its bytes after a queue flush changes
    # the next region. Reuse the real setup instructions and geometry prefix.
    entry=0xc0c5dfe;following=regions[entry+6]
    s=state(17,entry|0x80000000);s[57]=0x700000f0;s[66]=0x40000
    s[4]=0xe0000000|((entry+6)&0xffffe0);s[4]-=32;s[14]=0x8c701000
    locations=sorted(set(regions[entry]['linear']+following['linear']))
    for r in (regions[entry],following):
        locations+=([r['branch']] if r['branch'] else [])+([r['slot']] if r['slot'] else [])
    locations=sorted(set(locations))
    changed=dict(state=s,steps=4,patches=[(entry&0xffffff,struct.pack('<'+'H'*len(locations),*(ops[p] for p in locations)))])
    write_suite(DIRECTORY/'direct-flush-changed.bin',cases[:17]+[changed])
    save(DIRECTORY/'direct-flush-fixtures.json',dict(generation=identity(generation),suite=identity(suite),cases=names))
    return suite,names


def check():
    DIRECTORY.mkdir(parents=True,exist_ok=True);suite,names=fixtures();records=[]
    for budget in (1000000,17,1):
        reference=run('driving-flush-reference',mode='off',suite=suite,cycle_budget=budget)
        native=run('driving-flush-native',suite=suite,strict=True,fast='on',cycle_budget=budget)
        equal(reference,native)
        report=read(native/'static-report.json')
        if not report['fast_instructions'] or report['stale'] or report['declined']:raise ValueError('Flush regions not exercised cleanly')
        records.append(dict(cycle_budget=budget,reference=compact(reference),native=compact(native),fast_instructions=report['fast_instructions']))
    stopped=run('driving-flush-changed',suite=DIRECTORY/'direct-flush-changed.bin',strict=True,fast='on',expect_stop=True)
    report=read(stopped/'static-report.json')
    if (report['stop']['reason']!='changed_opcode' or report['stop']['pc']!=0x8c0c5e04
        or report['native']!=20 or report['stale']!=1):raise ValueError('Queue flush bypassed next-region code validation')
    save(DIRECTORY/'direct-flush-check.json',dict(passed=True,cases=len(names),runs=records,changed_successor=stopped_evidence(stopped)))
    print(dict(passed=True,cases=len(names),budgets=[r['cycle_budget'] for r in records]),flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--directory',type=Path,default=DIRECTORY)
    DIRECTORY=parser.parse_args().directory.resolve();check()
