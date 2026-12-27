"""Long polling repetitions, aliases and scheduler prefixes remain exact."""
import sys
import struct
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from boot import run,save,state,write_suite,oracle,compact
from fast_trace import stable_reads

DIRECTORY=ROOT/'private/recomp/static-v1/driving-performance'


def fixtures():
    generation=ROOT/'private/recomp/static-v1/feasibility/generated/fast.json'
    cases=[];names=[]
    for trace in read(generation)['traces']:
        if stable_reads(trace) is None:continue
        for alias in (0,0x80000000,0xa0000000):
            values={48:2,44:3,0x1038:0,0x103c:1,0x2034:42,0x2030:trace['target']|alias}
            for overlap in (None,*values):
                for budget in (17,34,170,1088,4096):
                    s=state(len(cases),trace['entry']|alias)
                    s[8]=alias|0xc700000;s[9]=alias|0xc701000;s[10]=alias|0xc702000
                    s[15]=alias|0xc703100;s[trace['saved']]=0x13579bdf
                    if overlap is not None:
                        s[15]=(alias|0xc700000)+overlap+4;s[trace['saved']]=values[overlap]
                    data=bytearray(0x4000)
                    for offset,value in values.items():struct.pack_into('<I',data,offset,value)
                    patches=[(trace['entry']&0xffffff,struct.pack('<14H',*trace['main'])),
                        (trace['target']&0xffffff,struct.pack('<5H',*trace['callee'])),(0x700000,bytes(data))]
                    cases.append(dict(state=s,steps=budget,patches=patches))
                    names.append(dict(entry=s[56],steps=budget,stack_overlap=overlap))
            # Head loads happen before the stack store. Changing their input
            # makes the second iteration differ and must prevent repetition.
            for offset,value,budget in ((0x2034,77,1088),(0x2030,(trace['target']+2)|alias,34)):
                original=next(c for c in cases if c['state'][56]==(trace['entry']|alias) and c['steps']==budget)
                s=original['state'][:];s[15]=(alias|0xc700000)+offset+4;s[trace['saved']]=value
                cases.append(dict(state=s,steps=budget,patches=original['patches']))
                names.append(dict(entry=s[56],steps=budget,stack_overlap=offset,changes_head_input=True))
    if not cases:raise ValueError('No proven stable polling trace')
    path=DIRECTORY/'direct-poll.bin';write_suite(path,cases)
    save(DIRECTORY/'direct-poll-fixtures.json',dict(cases=names,generation=identity(generation),suite=identity(path)))
    # Isolate one non-aliasing repetition to establish batching really happened.
    long_path=DIRECTORY/'direct-poll-long.bin';write_suite(long_path,[cases[3]])
    return path,long_path,names


def check():
    suite,long_suite,names=fixtures();checks={}
    for budget in (1000000,448,17):
        reference=run('driving-poll-reference-'+str(budget),mode='off',suite=suite,cycle_budget=budget)
        native=run('driving-poll-native-'+str(budget),suite=suite,strict=True,fast='on',cycle_budget=budget)
        if oracle(reference)!=oracle(native):raise ValueError('Polling repetition/prefix differs: '+str(budget))
        checks[str(budget)]=dict(reference=compact(reference),native=compact(native))
    long_run=run('driving-poll-long',suite=long_suite,strict=True,fast='on')
    report=read(long_run/'static-report.json')
    if report['fast_code_checks']>=8 or report['fast_instructions']!=1216:
        raise ValueError('64 stable polling iterations were not batched: '+str(report['fast_code_checks']))
    save(DIRECTORY/'direct-poll-check.json',dict(passed=True,cases=len(names),checks=checks,
        batched=compact(long_run),fast_code_checks=report['fast_code_checks'],fast_instructions=report['fast_instructions']))
    print(dict(passed=True,cases=len(names),checks=len(checks),fast_code_checks=report['fast_code_checks']),flush=True)


if __name__=='__main__':check()
