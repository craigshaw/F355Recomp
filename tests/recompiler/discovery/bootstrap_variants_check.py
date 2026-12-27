"""Exercise both bootstrap and installed-stub bytes at the observed overlap."""
import argparse
import struct
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from boot import run,save,write_suite,compact,stopped_evidence
from driving_queue_check import equal


def check(frontier,directory):
    stop=read(frontier)['stop'];pc=0xc00fa0c
    if stop['pc']&0x1fffffff!=pc or stop['reason']!='changed_opcode' or len(stop['state'])!=69:
        raise ValueError('Expected the observed bootstrap/stub overlap')
    generated=ROOT/'private/recomp/static-v1/feasibility/generated'
    generation=read(generated/'generation.json');original=read(ROOT/generation['original_generation']['path'])
    primary=dict(original['locations']);variants=dict(read(generated/'expansion.json')['variants'])
    if set(variants)!={pc,pc+2,pc+4}:raise ValueError('Changed byte-variant scope')
    cases=[]
    for alternate in (False,True):
        code=struct.pack('<HHH',*[(variants if alternate else primary)[pc+j] for j in (0,2,4)])
        for alias in (0,0x80000000,0xa0000000):
            for steps in range(1,4 if alternate else 3):
                state=list(stop['state']);state[56]=alias|pc
                patches=[(pc&0xffffff,code),(0xfa14,struct.pack('<I',alias|0xc008300)),
                    (0xfa24,struct.pack('<I',alias|0xc700000)),(0x700000,struct.pack('<I',0x12345678))]
                cases.append(dict(state=state,steps=steps,patches=patches))
    directory.mkdir(parents=True,exist_ok=True);suite=directory/'variants.bin';write_suite(suite,cases)
    results=[]
    for budget in (1000000,17,1):
        reference=run('bootstrap-variants-reference',mode='off',suite=suite,cycle_budget=budget)
        native=run('bootstrap-variants-native',suite=suite,strict=True,fast='on',cycle_budget=budget)
        equal(reference,native);counter=read(native/'static-report.json')
        if counter['stop'] or counter['stale'] or counter['declined']:
            raise ValueError('Known byte versions did not complete natively')
        results.append(dict(cycle_budget=budget,reference=compact(reference),native=compact(native)))
    invalid=directory/'unknown.bin';state=list(stop['state']);state[56]=stop['pc']
    write_suite(invalid,[dict(state=state,steps=1,patches=[(pc&0xffffff,b'\x01\x70')])])
    rejected=run('bootstrap-unknown-variant',suite=invalid,strict=True,fast='on',expect_stop=True)
    counter=read(rejected/'static-report.json')
    if counter['stop']['reason']!='changed_opcode' or counter['native']!=0 or counter['stale']!=1:
        raise ValueError('Unknown byte version bypassed the strict guard')
    save(directory/'check.json',dict(passed=True,frontier=identity(frontier),suite=identity(suite),
        generation=identity(generated/'expansion.json'),cases=len(cases),runs=results,
        rejected=stopped_evidence(rejected),game_instruction_interpreter_fallback=0,
        limits=['References deliberately interpret the fixture instructions.',
                'Tests both byte versions and rejection at the observed overlap; full natural boot remains separate.']))
    print(dict(passed=True,cases=len(cases),budgets=[r['cycle_budget'] for r in results],unknown_variant_rejected=True),flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--frontier',type=Path,required=True)
    parser.add_argument('--directory',type=Path,default=ROOT/'private/recomp/static-v1/race-cycle/bootstrap-variants-check')
    args=parser.parse_args();check(args.frontier.resolve(),args.directory.resolve())
