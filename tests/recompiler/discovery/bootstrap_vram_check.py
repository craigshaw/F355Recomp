"""Compare sampled VRAM copy loops, bank aliases and precise native prefixes."""
import argparse
import struct
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from boot import run,save,state,write_suite,compact,stopped_evidence
from driving_queue_check import equal


def check(directory):
    directory.mkdir(parents=True,exist_ok=True)
    generated=ROOT/'private/recomp/static-v1/feasibility/generated/driving-fast.json'
    generation=read(generated);ops=dict(generation['opcodes'])
    copies={0xc008348:(0x6046,0x2106,0x4710,0x8bfb),
        0xc102180:(0x6056,0x4610,0x2402,0x8ffb,0x7404)}
    if not set(copies)<=set(generation.get('vram_entries',[])):
        raise ValueError('Expected both sampled VRAM copy regions')
    for entry,expected in copies.items():
        if tuple(ops[entry+2*j] for j in range(len(expected)))!=expected:
            raise ValueError('Copy fixture bytes changed')
    cases=[];names=[];expected_fast=0
    def add(entry,alias,address,count,steps):
        s=state(len(cases),entry|alias);s[57]=0x700000f0
        source=0x8c700100
        if entry==0xc008348:s[1]=address+4*count;s[4]=source;s[7]=count
        else:s[4]=address;s[5]=source;s[6]=count
        patches=[(entry&0xffffff,struct.pack('<'+'H'*len(copies[entry]),*copies[entry])),
            (source&0xffffff,struct.pack('<8I',*(0x12345678+j*0x1020304 for j in range(8))))]
        cases.append(dict(state=s,steps=steps,patches=patches))
        names.append(dict(kind='copy',entry=entry,alias=alias,address=address,count=count,steps=steps))
        return s
    for alias in (0,0x80000000,0xa0000000):
        for physical in (0x05000000,0x053ffffc,0x05400000,0x057ffffc,0x05800000,0x05ffffe0):
            for entry in copies:
                for count,steps in ((1,1),(1,2),(1,3),(1,4),(2,8),(8,32)):
                    address=physical|alias;add(entry,alias,address,count,steps)
                    if steps%4==0:expected_fast+=steps if entry==0xc008348 else steps//4*5
                    # Read every potentially written word through the original
                    # CPU load. The oracle compares these registers as well as
                    # RAM, host state, faults and exact cycle/pipeline records.
                    for j in range(count):
                        s=state(len(cases),0x8c102180);s[57]=0x700000f0;s[5]=address+4*j
                        cases.append(dict(state=s,steps=1,patches=[(0x102180,struct.pack('<H',0x6056))]))
                        names.append(dict(kind='readback',address=address+4*j))
    suite=directory/'vram.bin';write_suite(suite,cases)
    save(directory/'fixtures.json',dict(generation=identity(generated),suite=identity(suite),cases=names))
    runs=[]
    for budget in (1000000,17,1):
        reference=run('bootstrap-vram-reference',mode='off',suite=suite,cycle_budget=budget)
        native=run('bootstrap-vram-native',suite=suite,strict=True,fast='on',cycle_budget=budget)
        equal(reference,native);counter=read(native/'static-report.json')
        if counter['stop'] or counter['stale'] or counter['declined']:
            raise ValueError('VRAM fixtures did not complete natively')
        if budget==1000000 and counter['fast_instructions']<expected_fast:
            raise ValueError('Copy loops did not stay in their selected fast regions')
        runs.append(dict(cycle_budget=budget,reference=compact(reference),native=compact(native)))
    rejected=[]
    for address in (0xa5000001,0x65000000,0xe5000000):
        s=state(0,0x8c102180);s[57]=0x700000f0;s[5]=address
        negative=directory/f'rejected-{address:x}.bin'
        write_suite(negative,[dict(state=s,steps=1,patches=[(0x102180,struct.pack('<H',0x6056))])])
        native=run('bootstrap-vram-rejected',suite=negative,strict=True,fast='on',expect_stop=True)
        counter=read(native/'static-report.json')
        if counter['native'] or counter['declined']!=1 or counter['stop']['state'][:16]!=s[:16]:
            raise ValueError('Invalid VRAM access changed CPU state before rejection')
        rejected.append(stopped_evidence(native))
    save(directory/'check.json',dict(passed=True,cases=len(cases),copy_cases=sum(n['kind']=='copy' for n in names),
        fixtures=identity(directory/'fixtures.json'),runs=runs,rejected=rejected,
        game_instruction_interpreter_fallback=0,limits=['Independent references deliberately interpret fixture instructions.',
            'CPU readback checks VRAM writes across banks, mirrors and canonical aliases.',
            'Focused correctness only; natural startup and full-cycle performance remain separate.']))
    print(dict(passed=True,cases=len(cases),copy_cases=sum(n['kind']=='copy' for n in names)),flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--directory',type=Path,default=ROOT/'private/recomp/static-v1/race-cycle/bootstrap-vram-check')
    check(parser.parse_args().directory.resolve())
