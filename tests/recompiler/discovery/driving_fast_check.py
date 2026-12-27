"""Differential checks for actual direct-FP regions and their timing boundaries."""
import sys
import argparse
import struct
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from driving_fast import decode,descriptor
from boot import run,save,state,write_suite,oracle,compact,stopped_evidence

DIRECTORY=ROOT/'private/recomp/static-v1/driving-performance'
PURE={'nop','movi','mova','addi','mov','and','or','xor','not','neg','extsb','extsw','extub','extuw',
    'tst','eq','hs','hi','ge','gt','pz','pl','eqi','tsti','clrt','sett','mull','sts_macl','lds_pr','external_fp','frchg','fschg'}


def fixtures():
    generation=ROOT/'private/recomp/static-v1/feasibility/generated/driving-fast.json'
    record=read(generation);ops=dict(record['opcodes']);selected={}
    for r in record['regions']:
        locations=r['linear']+([r['slot']] if r['slot'] else [])
        if any(decode(p,ops[p],host=True).kind not in PURE for p in locations):continue
        if r['branch']:
            key='control-'+decode(r['branch'],ops[r['branch']],host=True).kind
            if key not in selected or len(r['linear'])<len(selected[key]['linear']):selected[key]=r
        for p in locations:
            switch=decode(p,ops[p],host=True).kind
            if switch in ('frchg','fschg'):
                key='mode-'+switch
                if key not in selected or len(r['linear'])<len(selected[key]['linear']):selected[key]=r
            if decode(p,ops[p],host=True).kind!='external_fp':continue
            kind,n,m=descriptor(ops[p]);key=kind+('-'+str(ops[p]&15) if kind=='Binary' else '')
            if key not in selected or len(r['linear'])<len(selected[key]['linear']):selected[key]=r
    regions={r['entry']:r for r in selected.values()};cases=[];names=[]
    # Every changed arithmetic family present in the selected real regions,
    # both supported rounding/denormal settings and aliased live register banks.
    values=[0x3f800000,0xbf800000,0x3eaaaaab,0x40000000,0,0x80000000,
        0x7f800000,0xff800000,0x7fc12345,0x7f812345,1,0x80000001,0x4f000000,0xcf000000]
    for r in regions.values():
        locations=r['linear']+([r['branch']] if r['branch'] else [])+([r['slot']] if r['slot'] else [])
        code=struct.pack('<'+'H'*len(locations),*(ops[p] for p in locations))
        steps=len(r['linear'])+int(r['branch'] is not None)
        for mode in (0,1,0x40000,0x40001,0x140000):
            for index,value in enumerate(values):
                alias=(0,0x80000000,0xa0000000)[index%3];s=state(len(cases),r['entry']|alias)
                s[57]=0x700000f0|(index&1);s[66]=mode|((index&1)<<21)
                for j in range(16):s[j]=alias|0xc700000|j*256
                s[58]=(r['entry']+len(code))|alias;s[65]=value
                s[24:56]=[value if j%3==0 else 0x3f800000 for j in range(32)]
                cases.append(dict(state=s,steps=steps,patches=[(r['entry']&0xffffff,code)]))
                names.append(dict(entry=r['entry'],mode=s[66],value=value,steps=steps))
                if index in (8,9):
                    distinct=s[:]
                    distinct[24:56]=[(value+j*0x111)|((j&1)<<31) for j in range(32)]
                    cases.append(dict(state=distinct,steps=steps,patches=[(r['entry']&0xffffff,code)]))
                    names.append(dict(entry=r['entry'],mode=s[66],value=value,steps=steps,kind='distinct-NaN-payloads'))
        # Prefix step budgets must preserve exactly the same state/cycles,
        # whether handled directly or at a guarded native boundary.
        for budget in sorted({1,steps-1}):
            if budget<1:continue
            s=state(len(cases),r['entry']|0x80000000);s[57]=0x700000f0;s[66]=0x40000
            s[24:56]=[0x3f800000]*32;s[58]=s[56]+len(code)
            cases.append(dict(state=s,steps=budget,patches=[(r['entry']&0xffffff,code)]))
            names.append(dict(entry=r['entry'],steps=budget,kind='short-budget'))
        # The region-wide FD gate must preserve the exact fault PC and any
        # integer prefix before the disabled FPU instruction, including slots.
        s=state(len(cases),r['entry']|0x80000000);s[57]=0x700080f0;s[66]=0x40000
        s[24:56]=[0x3f800000+j*0x10101 for j in range(32)];s[58]=s[56]+len(code)
        cases.append(dict(state=s,steps=steps,patches=[(r['entry']&0xffffff,code)]))
        names.append(dict(entry=r['entry'],steps=steps,kind='disabled-FPU'))
    if not {'Binary-0','Binary-1','Binary-2','Binary-3','Mac','Inner','Transform','Truncate','Rsqrt','mode-frchg','mode-fschg'}<=selected.keys():
        raise ValueError('Missing direct FP arithmetic families')
    # Execute through each ordinary conditional's successor, not just up to
    # the branch: the dispatcher must choose the untaken handler as well.
    by_entry={r['entry']:r for r in record['regions']}
    for kind in ('bt','bf'):
        candidates=[]
        for r in record['regions']:
            if not r['branch'] or decode(r['branch'],ops[r['branch']],host=True).kind!=kind:continue
            targets=[r['branch']+2,decode(r['branch'],ops[r['branch']],host=True).target]
            followers=[by_entry.get(p) for p in targets]
            if any(f is None or f['branch'] for f in followers):continue
            if any(decode(p,ops[p],host=True).kind not in PURE for v in [r,*followers] for p in v['linear']):continue
            candidates.append((len(r['linear'])+sum(len(f['linear']) for f in followers),r,followers))
        _,r,followers=min(candidates,key=lambda item:item[0])
        # These real prefixes compute T themselves. Deliberately select both
        # outcomes through their FP operands, then verify the oracle's end PC.
        prefix_ops=[ops[p] for p in r['linear']]
        wanted=[0xf0bc,0xf36e,0xf34d,0xf18d,0xf314] if kind=='bt' else [0xf312,0xf18d,0xf135]
        if prefix_ops!=wanted:raise ValueError('Review conditional-successor fixture operands for changed region')
        for taken,f in enumerate(followers):
            for alias in (0,0x80000000,0xa0000000):
                s=state(len(cases),r['entry']|alias);s[57]=0x700000f0|int(bool(taken)==(kind=='bt'));s[66]=0x40000
                s[24:56]=[0x3f800000]*32
                if kind=='bt' and taken:s[24:56]=[0]*32
                if kind=='bf' and not taken:s[27]=0xbf800000
                patches=[]
                for v in [r,*followers]:
                    locations=v['linear']+([v['branch']] if v['branch'] else [])
                    patches.append((v['entry']&0xffffff,struct.pack('<'+'H'*len(locations),*(ops[p] for p in locations))))
                steps=len(r['linear'])+1+len(f['linear'])
                cases.append(dict(state=s,steps=steps,patches=patches))
                names.append(dict(entry=r['entry'],kind='conditional-successor-'+kind,taken=bool(taken),steps=steps,
                    expected_pc=(f['entry']+len(f['linear'])*2)|alias))
    # Conditional delay slots can alter T themselves. The decision is latched
    # before the slot; when untaken, a one-step budget must leave it unexecuted.
    for r in record['regions']:
        if r['linear'] or not r['branch'] or not r['slot']:continue
        kind=decode(r['branch'],ops[r['branch']],host=True).kind
        if kind not in ('bts','bfs') or decode(r['slot'],ops[r['slot']],host=True).kind!='external_fp':continue
        code=struct.pack('<2H',ops[r['branch']],ops[r['slot']])
        for alias in (0,0x80000000,0xa0000000):
            for taken,steps in ((True,1),(False,1),(False,2)):
                s=state(len(cases),r['entry']|alias);s[57]=0x700000f0|int(taken==(kind=='bts'));s[66]=0x40001
                s[24:56]=[0x40400000 if j&1 else 0x3f800000 for j in range(32)]
                cases.append(dict(state=s,steps=steps,patches=[(r['entry']&0xffffff,code)]))
                names.append(dict(entry=r['entry'],kind='conditional-FP-slot',taken=taken,steps=steps))
    # A real epilogue loads its saved register in the return delay slot. A device
    # address must commit only the two preceding moves before the guarded host
    # memory operation. The return target remains the value latched before it.
    epilogue=next(r for r in record['regions'] if r['entry']==0xc07a574)
    locations=epilogue['linear']+[epilogue['branch'],epilogue['slot']]
    code=struct.pack('<4H',*(ops[p] for p in locations))
    for address in (0xc700000,0x8c700000,0xac700000,0x005f6800):
        s=state(len(cases),epilogue['entry']|0x80000000);s[57]=0x700000f0;s[66]=0x40000
        s[14]=address;s[58]=0x8c707000
        cases.append(dict(state=s,steps=3,patches=[(epilogue['entry']&0xffffff,code),(0x700000,struct.pack('<I',0x12345678))]))
        names.append(dict(entry=epilogue['entry'],steps=3,kind='return-slot-memory',address=address))
    path=DIRECTORY/'direct-fp.bin';write_suite(path,cases)
    seen=set();edges=[]
    for case,name in zip(cases,names):
        if name['entry'] not in seen or name.get('kind') in ('conditional-FP-slot','return-slot-memory'):
            edges.append(case);seen.add(name['entry'])
    write_suite(DIRECTORY/'direct-fp-edge.bin',edges)
    save(DIRECTORY/'direct-fp-fixtures.json',dict(cases=names,kinds=sorted(selected),generation=identity(generation),suite=identity(path)))
    return path,names


def boundaries():
    record=read(ROOT/'private/recomp/static-v1/feasibility/generated/driving-fast.json');ops=dict(record['opcodes'])
    r=next(r for r in record['regions'] if r['entry']==0xc07a574)
    locations=r['linear']+[r['branch'],r['slot']];code=struct.pack('<4H',*(ops[p] for p in locations))
    records={}
    for label,index,retired in (('entry',0,0),('interior',1,1),('slot',3,2)):
        s=state(0,r['entry']|0x80000000);s[14]=0x8c700000;s[58]=0x8c707000;s[57]=0x700000f0
        path=DIRECTORY/('direct-changed-'+label+'.bin')
        write_suite(path,[dict(state=s,steps=3,patches=[(r['entry']&0xffffff,code),
            (locations[index]&0xffffff,struct.pack('<H',9)),(0x700000,struct.pack('<I',0x12345678))])])
        stopped=run('driving-direct-changed-'+label,suite=path,strict=True,fast='on',expect_stop=True)
        report=read(stopped/'static-report.json')
        reason='delay_slot_declined' if label=='slot' else 'changed_opcode'
        if report['stop']['reason']!=reason or report['native']!=retired or report['stale']!=1 or report['slots'] or report['reads'] or report['writes'] or report['stop']['state'][58]!=s[58]:
            raise ValueError('Direct branch region bypassed changed code: '+label)
        records[label]=stopped_evidence(stopped)
    return records


def check():
    DIRECTORY.mkdir(parents=True,exist_ok=True);suite,names=fixtures()
    reference=run('driving-direct-fp-reference',mode='off',suite=suite)
    native=run('driving-direct-fp-native',suite=suite,strict=True,fast='on')
    expected=oracle(reference);actual=oracle(native)
    for j,name in enumerate(names):
        if 'expected_pc' in name and expected[0][j][0][56]!=name['expected_pc']:
            raise ValueError('Conditional fixture did not take its intended successor: '+str(name))
    if actual!=expected:
        differences=[dict(index=j,case=names[j],words=[(i,hex(v),hex(w)) for i,(v,w) in enumerate(zip(a[0],b[0])) if v!=w]) for j,(a,b) in enumerate(zip(expected[0],actual[0])) if a!=b]
        save(DIRECTORY/'direct-fp-differences.json',differences)
        raise ValueError('Direct FP differs from interpreter: '+str(differences[:8]))
    report=read(native/'static-report.json')
    if not report['fast_instructions'] or not report['fast_rejected'] or report['stale'] or report['declined']:raise ValueError('Direct regions/side exits not exercised cleanly')
    short_ref=run('driving-direct-fp-deadline-reference',mode='off',suite=suite,cycle_budget=17)
    short_native=run('driving-direct-fp-deadline-native',suite=suite,strict=True,fast='on',cycle_budget=17)
    if oracle(short_ref)!=oracle(short_native):raise ValueError('Direct FP deadline/prefix differs')
    edge_suite=DIRECTORY/'direct-fp-edge.bin'
    edge_ref=run('driving-direct-fp-edge-reference',mode='off',suite=edge_suite,cycle_budget=1)
    edge_native=run('driving-direct-fp-edge-native',suite=edge_suite,strict=True,fast='on',cycle_budget=1)
    if oracle(edge_ref)!=oracle(edge_native):raise ValueError('Last atomic instruction crossed a deadline incorrectly')
    save(DIRECTORY/'direct-fp-check.json',dict(passed=True,cases=len(names),reference=compact(reference),native=compact(native),
        deadline_reference=compact(short_ref),deadline_native=compact(short_native),edge_reference=compact(edge_ref),edge_native=compact(edge_native),
        fast_instructions=report['fast_instructions'],boundaries=boundaries()))
    (DIRECTORY/'direct-fp-differences.json').unlink(missing_ok=True)
    print(dict(passed=True,cases=len(names),fast_instructions=report['fast_instructions']),flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--directory',type=Path,default=DIRECTORY)
    DIRECTORY=parser.parse_args().directory.resolve();check()
