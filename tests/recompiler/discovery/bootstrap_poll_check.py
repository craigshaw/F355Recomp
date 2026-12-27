"""Check the observed read-only interrupt-status loop against the interpreter."""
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
    generation=read(generated);ops=dict(generation['opcodes']);entry=0xc00909a;literal=0xc0090e8
    expected=(0xd313,0x6032,0xc808,0x89fb)
    if entry not in generation.get('poll_entries',[]) or tuple(ops[entry+2*j] for j in range(4))!=expected:
        raise ValueError('Expected the sampled status polling region')
    code=struct.pack('<4H',*expected);cases=[];names=[];expected_fast=0
    def fixture(address,alias,steps,value=0):
        s=state(len(cases),entry|alias);s[57]=0x700000f0
        patches=[(entry&0xffffff,code),(literal&0xffffff,struct.pack('<I',address))]
        if address&0x1f000000==0x0c000000:patches.append((address&0xffffff,struct.pack('<I',value)))
        return dict(state=s,steps=steps,patches=patches)
    for alias in (0,0x80000000,0xa0000000):
        for address in (0x005f6900,0x805f6900,0xa05f6900,0x8c700100):
            for steps in (1,2,3,4,16,31,32):
                cases.append(fixture(address,alias,steps));names.append(dict(address=address,alias=alias,steps=steps,value=0))
                expected_fast+=steps//4*4
        for steps in (1,2,3,4):
            cases.append(fixture(0x8c700100,alias,steps,8));names.append(dict(address=0x8c700100,alias=alias,steps=steps,value=8))
            expected_fast+=steps//4*4
    suite=directory/'poll.bin';write_suite(suite,cases)
    save(directory/'fixtures.json',dict(generation=identity(generated),suite=identity(suite),cases=names))
    runs=[]
    for budget in (1000000,17,1):
        reference=run('bootstrap-poll-reference',mode='off',suite=suite,cycle_budget=budget)
        native=run('bootstrap-poll-native',suite=suite,strict=True,fast='on',cycle_budget=budget)
        equal(reference,native);counter=read(native/'static-report.json')
        if counter['stop'] or counter['stale'] or counter['declined']:
            raise ValueError('Polling fixtures failed strict native completion')
        if budget==1000000 and counter['fast_instructions']<expected_fast:
            raise ValueError('Polling loop escaped its selected region')
        runs.append(dict(cycle_budget=budget,reference=compact(reference),native=compact(native)))
    rejected=[]
    for address in (0xa05f6901,0x605f6900,0xe45f6900):
        case=fixture(address,0x80000000,4);path=directory/f'rejected-{address:x}.bin';write_suite(path,[case])
        native=run('bootstrap-poll-rejected',suite=path,strict=True,fast='on',expect_stop=True)
        counter=read(native/'static-report.json');expected_regs=list(case['state'][:16]);expected_regs[3]=address
        if (counter['native']!=1 or counter['declined']!=1 or not counter['fast_rejected'] or counter['stop']['state'][:16]!=expected_regs
            or counter['stop']['pc']!=0x8c00909c):
            raise ValueError('Polling rejection did not preserve its exact completed prefix')
        rejected.append(stopped_evidence(native))
    save(directory/'check.json',dict(passed=True,cases=len(cases),fixtures=identity(directory/'fixtures.json'),runs=runs,
        rejected=rejected,game_instruction_interpreter_fallback=0,limits=['References deliberately interpret fixture instructions.',
            'Both branch outcomes use controlled RAM values; natural boot separately exercises changing hardware status.',
            'The existing status read handler is called for each poll; no polling iterations or scheduler deadlines are skipped.']))
    print(dict(passed=True,cases=len(cases),budgets=[1000000,17,1]),flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--directory',type=Path,default=ROOT/'private/recomp/static-v1/race-cycle/bootstrap-poll-check')
    check(parser.parse_args().directory.resolve())
