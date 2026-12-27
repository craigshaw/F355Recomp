"""Differential block, prefix, alias, deadline and code-write checks."""
import json
import struct
from pathlib import Path
from roots import ROOT,read,identity
from sh4 import decode
from prepare import state
from protocol import write_suite
from boot import run,stopped_evidence
from live_check import oracle,compact,save

DIRECTORY=ROOT/'private/recomp/static-v1/feasibility'


def fixtures():
    generated=read(DIRECTORY/'generated/fast.json');cases=[];names=[]
    memory_read={'load','postload','dispload','pcload','pop_pr'}
    memory_write={'store','prestore','dispstore','push_pr'}
    for block in generated['blocks']:
        pc=block['entry'];ins=[decode(pc+2*j,op) for j,op in enumerate(block['ops'])]
        # Inputs deliberately keep address bases in initialized ordinary RAM.
        # Reject uncertain fixture construction, not execution discrepancies.
        stable=[True]*16;usable=True;stored=False
        for i in ins:
            if i.kind in ('indexload','indexstore'):usable=False;break
            if i.kind in memory_read:
                if stored or (i.kind!='pcload' and not stable[i.n if i.kind=='pop_pr' else i.m]):usable=False;break
                if i.kind!='pop_pr':stable[i.n]=i.width==4
            elif i.kind in memory_write:
                if not stable[i.n]:usable=False;break
                stored=True
            elif i.kind=='mov':stable[i.n]=stable[i.m]
            elif i.kind=='addi':pass
            elif i.kind not in ('nop','tst','eq','hs','hi','ge','gt','pz','pl','eqi','tsti','clrt','sett','mull','lds_pr'):
                stable[i.n]=False
        if not usable:continue
        for alias in (0x80000000,0xa0000000,0):
            s=state(len(cases),pc|alias)
            for r in range(16):s[r]=alias|0x0c700000|(r*256)
            patches=[(pc&0xffffff,struct.pack('<'+'H'*len(ins),*block['ops'])),
                (0x700000,struct.pack('<I',alias|0x0c707000)*16384)]
            for i in ins:
                if i.kind=='pcload':
                    if pc<=i.target<pc+2*len(ins):usable=False;break
                    patches.append((i.target&0xffffff,(alias|0x0c707000).to_bytes(4,'little')[:i.width]))
            if not usable:break
            for budget in sorted({1,len(ins)-1,len(ins)}):
                cases.append(dict(steps=budget,state=s,patches=patches))
                names.append(dict(pc=pc|alias,steps=budget,block_instructions=len(ins)))
    # Leave a hot block after four ordinary instructions, before an MMIO read.
    block=next(b for b in generated['blocks'] if b['entry']==0x0c0f188c)
    s=state(0,0x8c0f188c);s[8]=0x8c700800;s[9]=0x005f6800
    cases.append(dict(steps=len(block['ops']),state=s,patches=[
        (0xf188c,struct.pack('<'+'H'*len(block['ops']),*block['ops'])),
        (0x700000,struct.pack('<I',0x8c707000)*16384)]))
    names.append(dict(pc=s[56],steps=len(block['ops']),block_instructions=len(block['ops']),kind='MMIO-prefix-exit'))
    for trace in generated.get('traces',[]):
        for alias in (0,0x80000000,0xa0000000):
            for outcome in ('loop','fallthrough','early','changed-target'):
                s=state(0,trace['entry']|alias)
                s[8]=alias|0x0c700000;s[9]=alias|0x0c701000;s[10]=alias|0x0c702000
                s[15]=alias|0x0c703100;s[trace['saved']]=0x13579bdf
                data=bytearray(0x4000)
                for offset,value in ((48,2),(44,3),(0x1038,100 if outcome=='early' else 0),
                    (0x103c,0 if outcome=='fallthrough' else 1),(0x2034,42),
                    (0x2030,(trace['target']+(2 if outcome=='changed-target' else 0))|alias)):
                    struct.pack_into('<I',data,offset,value)
                patches=[(trace['entry']&0xffffff,struct.pack('<14H',*trace['main'])),
                    (trace['target']&0xffffff,struct.pack('<5H',*trace['callee'])),(0x700000,bytes(data))]
                last=14 if outcome=='early' else 16 if outcome=='changed-target' else 17
                for budget in sorted({1,2,3,7,13,14,last}):
                    cases.append(dict(steps=budget,state=s,patches=patches))
                    names.append(dict(pc=s[56],steps=budget,kind='trace-'+outcome))
    if not cases:raise ValueError('No usable fast-block fixtures')
    suite=DIRECTORY/'fast.bin';write_suite(suite,cases)
    save(DIRECTORY/'fast-fixtures.json',dict(cases=names,suite=identity(suite),generation=identity(DIRECTORY/'generated/fast.json')))
    return suite,names


def check():
    suite,names=fixtures()
    reference=run('fast-block-reference',mode='off',suite=suite)
    expected=oracle(reference)
    if any(expected[2]):raise ValueError('Unexpected fixture fault')
    native=run('fast-block-native',suite=suite,strict=True,fast='on')
    actual=oracle(native)
    if actual!=expected:
        for j,(a,b) in enumerate(zip(actual[0],expected[0])):
            if a!=b:print('first state/RAM mismatch',j,names[j],flush=True);break
        raise ValueError('Fast blocks differ from interpreter in CPU/RAM/steps/faults/cycles')
    counts=read(native/'static-report.json')
    if not counts['fast_instructions'] or counts['stale'] or counts['declined']:raise ValueError('Fast path not exercised cleanly')
    if not counts['fast_rejected']:raise ValueError('Device side exit not exercised')
    if not counts.get('fast_traces'):raise ValueError('Call/return trace not exercised')
    reference_deadline=run('fast-deadline-reference',mode='off',suite=suite,cycle_budget=17)
    native_deadline=run('fast-deadline-native',suite=suite,strict=True,fast='on',cycle_budget=17)
    if oracle(reference_deadline)!=oracle(native_deadline):raise ValueError('Deadline/prefix state differs')
    # Known three-instruction prologue, including an ordinary RAM store.
    blocks=read(DIRECTORY/'generated/fast.json')['blocks']
    block=next(b for b in blocks if b['entry']==0x0c0f66e0)
    base=block['entry'];ops=block['ops'];s=state(0,base|0x80000000);s[15]=0x8c800000
    patches=[(base&0xffffff,struct.pack('<'+'H'*len(ops),*ops))]
    boundaries={}
    for kind in ('changed-first','changed-next','write-next'):
        ss=s[:];extra=[];expected_native=0
        # The long store must be aligned: overwrite the third opcode and the
        # following return, leaving the second instruction unchanged.
        if kind=='write-next':ss[15]=(base|0x80000000)+8;ss[14]=0;expected_native=2
        else:
            index=0 if kind=='changed-first' else 1
            extra=[((base&0xffffff)+index*2,struct.pack('<H',9))];expected_native=index
        path=DIRECTORY/(kind+'.bin');write_suite(path,[dict(steps=3,state=ss,patches=patches+extra)])
        stopped=run('fast-'+kind,suite=path,strict=True,fast='on',expect_stop=True)
        report=read(stopped/'static-report.json')
        if report['stop']['reason']!='changed_opcode' or report['native']!=expected_native or report['stale']!=1:
            raise ValueError('Fast block bypassed code change: '+kind)
        boundaries[kind]=stopped_evidence(stopped)
    save(DIRECTORY/'fast-check.json',dict(passed=True,cases=len(names),suite=identity(suite),
        reference=compact(reference),native=compact(native),fast_instructions=counts['fast_instructions'],fast_blocks=counts['fast_blocks'],
        deadline_reference=compact(reference_deadline),deadline_native=compact(native_deadline),
        boundaries=boundaries,limits=['Synthetic ordinary-RAM/register inputs for the selected real blocks; all 69 CPU words, RAM deltas, steps, faults and cycles compared.',
            'Small budgets and RAM aliases included. Continuous device scheduling and menu state need the separate natural boot check.']))
    print(json.dumps(dict(passed=True,cases=len(names),fast_instructions=counts['fast_instructions'],fast_blocks=counts['fast_blocks'])),flush=True)


if __name__=='__main__':check()
