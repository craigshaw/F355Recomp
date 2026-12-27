"""Compare the observed bootstrap BIOS init service with the hardware oracle."""
import argparse
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from boot import run,save,write_suite,compact
from driving_queue_check import equal


def check(frontier,directory):
    report=read(frontier);stop=report['stop']
    if (report['policy']!='strict' or not report['armed'] or report['stale'] or report['declined']
        or stop['reason']!='untranslated_pc' or stop['after_fetch']
        or stop['pc']&0x1fffffff!=0xc001008 or stop['opcode']!=0x085b
        or len(stop['state'])!=69 or stop['state'][4]!=0):
        raise ValueError('Expected the observed bootstrap BIOS init boundary')
    cases=[]
    for alias in (0,0x80000000,0xa0000000):
        state=list(stop['state']);state[56]=alias|0xc001008
        state[58]=alias|(state[58]&0x1fffffff)
        cases.append(dict(state=state,steps=1,patches=[(0x1008,b'\x5b\x08')]))
    directory.mkdir(parents=True,exist_ok=True)
    suite=directory/'service.bin';write_suite(suite,cases)
    results=[]
    for budget in (1000000,1):
        reference=run('bootstrap-service-reference',mode='off',suite=suite,cycle_budget=budget)
        native=run('bootstrap-service-native',suite=suite,strict=True,fast='on',cycle_budget=budget)
        equal(reference,native);counter=read(native/'static-report.json')
        if (counter['stop'] or counter['stale'] or counter['declined']
            or counter['native']!=len(cases) or counter['bios_services']!=len(cases)):
            raise ValueError('BIOS fixtures did not complete through the native host-service bridge')
        results.append(dict(cycle_budget=budget,reference=compact(reference),native=compact(native)))
    save(directory/'check.json',dict(passed=True,frontier=identity(frontier),suite=identity(suite),
        cases=len(cases),runs=results,game_instruction_interpreter_fallback=0,
        limits=['References deliberately interpret the installed HLE trap.',
                'Checks the observed init service, CPU/return state, hardware and timing; full boot remains separate.']))
    print(dict(passed=True,cases=len(cases),budgets=[r['cycle_budget'] for r in results]),flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--frontier',type=Path,required=True)
    parser.add_argument('--directory',type=Path,default=ROOT/'private/recomp/static-v1/race-cycle/bootstrap-service-check')
    args=parser.parse_args();check(args.frontier.resolve(),args.directory.resolve())
