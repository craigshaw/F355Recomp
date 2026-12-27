"""Final live call-chain check and bounded, strict native boot probes."""
import argparse
import json
import shutil
import struct
import subprocess
from collections import Counter
from pathlib import Path
from roots import ROOT, CAPTURE, read, digest, identity, jsonl
from pilot import RETAINED, subset_records
from live_check import compact, oracle, save, LOADER
from connected import plan_bytes, capture_events, read_plan
from protocol import write_suite
from prepare import state
from call_chain import CALL_ROOT, CALL_SITE
from sh4 import decode

DIRECTORY=ROOT/'private/recomp/static-v1/boot'


def entry_plan():
    plan=dict(schema=1,regions=[dict(name='entry-to-main-image',entry=0xac010000,exit=0x0c020000,
        max_fetches=100000,max_dispatches=20000,blocks=[[0xac010000,0xac01000e],
            [0xac010018,0xac01001c],[0xac01001c,0xac010026],[0xac010026,0xac010038],
            [0xac010054,0xac010062],[0xac01006c,0xac010072],
            [0xac010072,0xac010078],[0xac010078,0xac010084],
            [0xac010084,0xac01008a],[0xac01008a,0xac010092],
            [0xac010092,0xac0100c4],[0x8c004440,0x8c00444a],[0x8c004434,0x8c004440],
            [0x8c00444a,0x8c00444c]])])
    # Fine-grained boundaries in copied startup code expose the complete context
    # restore and device-access inputs without enlarging the long copy loop trace.
    leaders={a for a,b in plan['regions'][0]['blocks']}
    for node in jsonl(ROOT/'private/recomp/static-v1/code-map.jsonl.gz'):
        pc=node['pc']|0x80000000
        if node['region']=='startup_copy' and pc not in leaders:
            plan['regions'][0]['blocks'].append([pc,pc+2])
    (DIRECTORY/'entry-region.bin').write_bytes(plan_bytes(plan))
    return plan


def edit_record(record, words=(), patches=()):
    data=bytearray(record)
    for field,value in words: struct.pack_into('<I',data,8+field*4,value)
    count=struct.unpack_from('<I',data,284)[0]
    struct.pack_into('<I',data,284,count+len(patches))
    for offset,payload in patches: data.extend(struct.pack('<II',offset,len(payload))+payload)
    return bytes(data)


def fixture(name,records):
    path=DIRECTORY/(name+'.bin')
    path.write_bytes(b'F355OR02'+struct.pack('<I',len(records))+b''.join(records))
    return identity(path)


def prepare():
    generation=read(DIRECTORY/'generation.json')
    if digest(DIRECTORY/'kernel.inc')!=generation['generated']['sha256']: raise ValueError('Changed generated source')
    source=read(RETAINED/'suite.json')
    if digest(RETAINED/'suite.bin')!=source['suite_sha256']: raise ValueError('Changed original fixture')
    indices=[i for i,c in enumerate(source['cases']) if c['pc']&0x1fffffff==CALL_ROOT]
    records=subset_records(RETAINED/'suite.bin',indices)
    selected=[records[i] for i in indices]; first=selected[0]
    for alias in (0x0c000000,0xac000000):
        selected.append(edit_record(first,[(56,alias+0x21a20)],[(0x21a50,struct.pack('<I',alias+0x21ae0))]))
    suites={'calls':fixture('calls',selected)}
    reference=Path(read(RETAINED/'validation.json')['oracle'])
    steps=read(reference/'oracle-flow.json')['cases'][indices[0]]['steps']
    batched=bytearray(first); struct.pack_into('<II',batched,0,steps,0)
    suites['batch']=fixture('batch',[batched])
    negatives=[
        ('unknown-callback',edit_record(first,patches=[(0x21a50,struct.pack('<I',0x8c900000))]),'unadmitted_call_target',0x8c021a32),
        ('different-translated-callback',edit_record(first,patches=[(0x21a50,struct.pack('<I',0x8c02005e))]),'unadmitted_call_target',0x8c021a32),
        ('stale-call',edit_record(first,patches=[(0x21a32,struct.pack('<H',0x0009))]),'changed_opcode',0x8c021a32),
        ('stale-slot',edit_record(first,patches=[(0x21a34,struct.pack('<H',0x0009))]),'delay_slot_declined',0x8c021a34),
        ('mirrored-stack',edit_record(first,[(15,0x8def0000)]),'operation_declined',0x8c021a20),
        ('unknown-return',edit_record(first,[(58,0x8cffee10)]),'untranslated_pc',0x8cffee10),
        ('unknown-entry',edit_record(first,[(56,0x8c900000)]),'untranslated_pc',0x8c900000),
        ('budget',first,'instruction_limit',0x8c021a22)]
    for name,record,_,_ in negatives: suites[name]=fixture(name,[record])
    plan=entry_plan()
    save(DIRECTORY/'fixtures.json',dict(original=identity(RETAINED/'suite.bin'),indices=indices,
        cases=len(selected),batch_steps=steps,suites=suites,entry_plan=plan,
        negatives=[dict(name=name,reason=reason,pc=pc) for name,_,reason,pc in negatives]))
    print(json.dumps(dict(cases=len(selected),batch_steps=steps,negative_boundaries=len(negatives))))


def run(label,mode='host',suite=None,strict=False,start='0',limit=1000000,region=False,expect_stop=False,region_path=None,frames=120,flash_seed=None,rtc_seed=None,dispatch='graph',vmu_seed=None,fast='off',cycle_budget=1000000):
    args=['pwsh','-NoProfile','-File',str(ROOT/'tools/recomp/discovery/live_run.ps1'),
          '-Label','native-'+label,'-StaticMode',mode,'-StaticPolicy','strict' if strict else 'hybrid',
          '-StaticStart',start,'-StaticLimit',str(limit),'-Frames',str(frames),'-StaticDispatch',dispatch,'-StaticFast',fast,
          '-OracleCycles',str(cycle_budget)]
    if suite: args+=['-OracleSuite',str(suite),'-DiscPath',str(LOADER)]
    if flash_seed: args+=['-FlashSeed',str(flash_seed)]
    if vmu_seed: args+=['-VmuSeed',str(vmu_seed)]
    if rtc_seed is not None: args+=['-RtcSeed',rtc_seed]
    region_path=region_path or DIRECTORY/'entry-region.bin'
    if region: args+=['-RegionPlan',str(region_path)]
    ledger=read(DIRECTORY/'runs.json') if (DIRECTORY/'runs.json').exists() else []
    path=None
    # Revalidate completed evidence when only reporting/checker code changes.
    # Never reuse a run across a binary, fixture, plan or execution-policy change.
    executable=digest(ROOT/'build/flycast/Release/flycast.exe')
    build=read(ROOT/'build/flycast/research-build.json')
    if build['executable_sha256']!=executable or digest(Path(build['static_source']))!=build['static_source_sha256']:
        raise ValueError('Stale executable/generated-source build identity')
    disc=digest(LOADER if suite else ROOT/'chd/F355 Challenge - Passione Rossa (USA).chd')
    vmus=sorted((p.name,digest(p)) for p in Path(vmu_seed).glob('*vmu_save_*.bin')) if vmu_seed else []
    for previous in reversed(ledger):
        candidate=Path(previous['output'])
        if not candidate.name.endswith('-native-'+label) or not (candidate/'process-exit.json').exists(): continue
        if region and not all((candidate/f'region-0-{edge}.ram.bin').exists() for edge in ('entry','exit')): continue
        m=read(candidate/'run.json')
        if (m['executable_sha256']==executable and m['frame_limit']==frames and m['disc_sha256']==disc and m['static_mode']==mode
            and m['static_policy']==('strict' if strict else 'hybrid') and m['static_start']==start
            and m['oracle_cycles']==cycle_budget and m['oracle_repeat']==1 and m['aot_mode']=='off'
            and m.get('static_dispatch','graph')==dispatch
            and m.get('static_fast','off')==fast
            and sorted((v['name'],v['sha256']) for v in m.get('initial_vmus',[]))==vmus
            and m['static_limit']==limit and m['oracle_suite_sha256']==(digest(suite) if suite else None)
            and m.get('flash_seed_sha256')==(digest(flash_seed) if flash_seed else None)
            and (m.get('rtc_seed') or None)==rtc_seed
            and m['region_plan_sha256']==(digest(region_path) if region else None)):
            path=candidate; break
    if path is None:
        completed=subprocess.run(args,text=True,capture_output=True,check=True)
        result=json.loads(completed.stdout); path=Path(result['Output'])
        ledger.append(dict(output=str(path),runtime=result['Runtime']))
        save(DIRECTORY/'runs.json',ledger)
    if read(path/'process-exit.json')['exit_code']!=0: raise ValueError('Nonzero host exit: '+str(path))
    meta=read(path/'run.json')
    if meta['aot_mode']!='off' or meta['static_mode']!=mode or meta['static_policy']!=('strict' if strict else 'hybrid'):
        raise ValueError('Incorrect execution policy')
    if mode!='off':
        report=read(path/'static-report.json')
        if not report['complete'] or (expect_stop is not None and bool(report['stop'])!=expect_stop): raise ValueError('Unexpected native outcome: '+str(path))
        if strict and not report['armed']: raise ValueError('Strict execution did not start')
    log=(path/'flycast.log').read_text()
    stopped=bool(read(path/'static-report.json')['stop']) if mode!='off' else False
    if stopped:
        if 'Static native execution stopped at reported boundary' not in log: raise ValueError('Missing expected stop acknowledgement')
    elif 'Flycast has stopped:' in log: raise ValueError('Unexpected host error')
    return path


def stopped_evidence(path):
    # A deliberate strict stop aborts the test-only oracle before its footer.
    # Its partial files must not be parsed/presented as completed CPU results.
    return dict(run=identity(path/'run.json'),metadata=read(path/'run.json'),
                static_report=read(path/'static-report.json'),
                incomplete_oracle=[identity(p) for p in sorted(path.glob('oracle-*'))])


def check_status():
    """Only SR masking/banking/interrupts and continuation; no full call/FP suite."""
    cases=[]; expected=[]
    specs=[
        ('same-bank',0x400000f0,0x400003f3,False,1),
        ('bank-zero-to-one',0x400000f0,0x600000f1,False,1),
        ('bank-one-to-zero',0x700000f0,0x400000f0,False,1),
        ('reserved-bits',0x400000f0,0xffffffff,False,1),
        ('enter-user-bank-zero',0x600000f0,0x200000f1,False,1),
        ('user-rb-does-not-select-bank',0x200000f0,0x200000f1,False,1),
        ('continue-after-bank-change',0x400000f0,0x600000f1,False,2),
        ('interrupt-unmasked',0x500000f0,0x40000001,True,1),
        ('interrupt-from-bank-one',0x700000f0,0x40000001,True,1),
        ('interrupt-blocked',0x500000f0,0x50000001,True,2),
        ('interrupt-masked-at-priority',0x500000f0,0x40000060,True,2),
        ('interrupt-above-mask',0x500000f0,0x40000051,True,1),
        ('physical-alias',0x600000f0,0x400000f1,False,1),
        ('uncached-alias',0x400000f0,0x600000f1,False,1)]
    for name,before,value,pending,steps in specs:
        alias=0x0c000000 if name=='physical-alias' else 0xac000000 if name=='uncached-alias' else 0x8c000000
        pc=alias+0x1001a; s=state(len(cases),pc)
        s[0]=value; s[57]=before; s[60]=0x8c900000
        c=dict(name=name,steps=steps,state=s,pending_interrupt=pending,
               patches=[(0x1001a,struct.pack('<HH',0x400e,0xdf08)),(0x10040,struct.pack('<I',0x8cf00000))])
        cases.append(c)
        sr=value&0x700083f3; interrupt=pending and not sr&0x10000000 and ((sr>>4)&15)<6
        after=sr|0x70000000 if interrupt else sr
        e=list(s)
        bank=lambda v: (v&0x60000000)==0x60000000
        if bank(before)!=bank(after): e[:8],e[16:24]=e[16:24],e[:8]
        e[57]=after; e[56]=s[60]+0x600 if interrupt else pc+2*steps
        if interrupt: e[61]=sr; e[62]=pc+2; e[63]=s[15]
        elif steps==2: e[15]=0x8cf00000
        expected.append(tuple(e))
    suite=DIRECTORY/'status.bin'; write_suite(suite,cases)
    reference=run('status-reference',mode='off',suite=suite)
    native=run('status-strict',suite=suite,strict=True)
    actual=oracle(native)
    if actual!=oracle(reference): raise ValueError('SR CPU/RAM/steps/faults/cycles differ')
    if any(len(part)!=len(cases) for part in actual): raise ValueError('Missing SR case results')
    for c,e,(words,ram),flow,fault in zip(cases,expected,*actual[:3]):
        if words!=e or ram or fault or flow['steps']!=c['steps']:
            raise ValueError('Incorrect SR architectural result: '+c['name'])
    report=read(native/'static-report.json')
    if report['native']!=sum(c['steps'] for c in cases) or report['stale'] or report['declined']:
        raise ValueError('SR cases did not execute entirely natively')
    # A newly unmasked interrupt must leave translated code at the real vector,
    # before the untranslated handler can execute through any fallback.
    negative=dict(cases[7],steps=2)
    stop_suite=DIRECTORY/'status-interrupt-stop.bin'; write_suite(stop_suite,[negative])
    stopped=run('status-interrupt-stop',suite=stop_suite,strict=True,expect_stop=True)
    stop_report=read(stopped/'static-report.json'); stop=stop_report['stop']
    if (stop['reason'],stop['pc'],stop['after_fetch'],stop_report['native'])!=('untranslated_pc',0x8c900600,False,1):
        raise ValueError('Interrupt handler escaped strict execution')
    if tuple(stop['state'])!=expected[7]: raise ValueError('Interrupt stop state differs')
    save(DIRECTORY/'status-check.json',dict(passed=True,cases=[dict(name=c['name'],steps=c['steps']) for c in cases],
        suite=identity(suite),reference=compact(reference),native=compact(native),interrupt_stop=stopped_evidence(stopped),
        limits=['Controlled IRL9 priority-6 interrupt; no device scheduling between fixture steps.',
                'SR loads in delay slots remain explicitly unsupported.']))
    print(json.dumps(dict(passed=True,status_cases=len(cases),native_instructions=report['native'],interrupt_stop=True)),flush=True)


def check_calls():
    fixtures=read(DIRECTORY/'fixtures.json')
    original=oracle(Path(read(RETAINED/'validation.json')['oracle']))
    groups=[]
    for name in ('calls','batch'):
        path=DIRECTORY/(name+'.bin')
        if digest(path)!=fixtures['suites'][name]['sha256']: raise ValueError('Fixture changed')
        reference=run(name+'-reference',mode='off',suite=path)
        native=run(name+'-strict',suite=path,strict=True)
        expected=oracle(reference); actual=oracle(native)
        if expected!=actual: raise ValueError('CPU/RAM/steps/faults/cycles differ: '+str(native))
        if name=='calls':
            # The old capture's preceding functions differ. Saved CPU/RAM,
            # fault and return evidence remains independent; exact cycles are
            # checked against the fresh matched-subset interpreter above.
            for part in range(3):
                if expected[part][:len(fixtures['indices'])]!=[original[part][i] for i in fixtures['indices']]:
                    raise ValueError('Retained independent oracle differs')
        if any(actual[2]) or any(s[0][56]!=0x8cffee00 for s in actual[0]): raise ValueError('Wrong root exit/fault')
        report=read(native/'static-report.json'); n=len(actual[0])
        calls={}; returns={}
        for pc,count in report['call_sites']: calls[pc&0x1fffffff]=calls.get(pc&0x1fffffff,0)+count
        for pc,count in report['return_sites']: returns[pc&0x1fffffff]=returns.get(pc&0x1fffffff,0)+count
        if calls!={CALL_SITE:4*n} or returns!={0x0c021a4a:n,0x0c021b0e:4*n}:
            raise ValueError('Native call/return accounting mismatch')
        if report['native']!=228*n or report['stale'] or report['declined']:
            raise ValueError('Incomplete native instruction accounting')
        groups.append(dict(suite=name,reference=compact(reference),native=compact(native)))
        print(json.dumps(dict(passed=True,suite=name,cases=n,native_calls=4*n,native_returns=5*n)),flush=True)
    negatives=[]
    for case in fixtures['negatives']:
        path=run(case['name'],suite=DIRECTORY/(case['name']+'.bin'),strict=True,
                 limit=1 if case['name']=='budget' else 1000000,expect_stop=True)
        report=read(path/'static-report.json')
        if report['stop']['reason']!=case['reason'] or report['stop']['pc']!=case['pc']:
            raise ValueError('Wrong rejection boundary: '+str(path))
        retired={'unknown-callback':9,'different-translated-callback':9,'stale-call':9,'stale-slot':9,
                 'mirrored-stack':0,'unknown-return':228,'unknown-entry':0,'budget':1}[case['name']]
        if report['native']!=retired: raise ValueError('Unexpected execution before strict stop')
        if case['name'] in ('unknown-callback','different-translated-callback','stale-call','stale-slot'):
            if report['call_sites'] or report['writes']!=5 or report['stop']['state'][58]!=0x8cffee00:
                raise ValueError('Rejected call/slot changed architectural call state')
        if case['name'] in ('mirrored-stack','unknown-entry') and report['writes']:
            raise ValueError('Rejected operation committed a store')
        negatives.append(dict(name=case['name'],evidence=stopped_evidence(path)))
    # One focused hybrid regression covers the old decline/fault contract. No
    # timing benchmark, full boot or unchanged FP suite is repeated.
    old=read(ROOT/'private/recomp/static-v1/live/correctness.json')['groups'][1]
    old_path=Path(old['runs'][0]['metadata']['output'])
    regression=run('hybrid-guards',suite=ROOT/'private/recomp/static-v1/live/guards.bin')
    if oracle(regression)!=oracle(old_path): raise ValueError('Hybrid guard regression')
    save(DIRECTORY/'calls-check.json',dict(passed=True,groups=groups,negative_boundaries=negatives,
         hybrid_regression=compact(regression),proof=read(DIRECTORY/'generation.json')['call_chain']))
    print(json.dumps(dict(passed=True,strict_rejections=len(negatives),hybrid_guard_cases=16)),flush=True)


def check_registers():
    """Focused VBR and FPSCR loads, including FPU-disabled exception ordering."""
    cases=[]; expected=[]; faults=[]
    for value in (0,0x8c000000,0x8c004001,0xffffffff):
        s=state(len(cases),0xac010020); s[0]=value
        cases.append(dict(name=f'vbr-{value:08x}',steps=1,state=s,patches=[(0x10020,struct.pack('<H',0x402e))]))
        e=list(s); e[56]+=2; e[60]=value; expected.append(tuple(e)); faults.append(None)
    for before,value,disabled in ((0x40001,0,False),(0,1,False),(1,0x40000,False),
            (0x40001,0x240001,False),(0x240001,0x40001,False),
            (0x40001,0x1c0000,False),(0x40001,0xffffffff,False),(0x40001,0x240001,True)):
        s=state(len(cases),0xac010024); s[0]=value; s[66]=before
        s[57]=0x400000f0|(0x8000 if disabled else 0)
        cases.append(dict(name=f'fpscr-{before:08x}-{value:08x}-fd{int(disabled)}',steps=1,state=s,
                          patches=[(0x10024,struct.pack('<H',0x406a))]))
        e=list(s); e[56]+=2
        if not disabled:
            e[66]=value
            if (before^value)&0x200000: e[24:40],e[40:56]=e[40:56],e[24:40]
        expected.append(tuple(e)); faults.append(dict(pc=s[56],event=0x800) if disabled else None)
    suite=DIRECTORY/'registers.bin'; write_suite(suite,cases)
    reference=run('registers-reference',mode='off',suite=suite)
    native=run('registers-strict',suite=suite,strict=True)
    actual=oracle(native)
    if actual!=oracle(reference) or any(len(part)!=len(cases) for part in actual):
        raise ValueError('Register CPU/RAM/steps/faults/cycles differ')
    for c,e,f,(words,ram),flow,fault in zip(cases,expected,faults,*actual[:3]):
        if words!=e or ram or fault!=f or flow['steps']!=(0 if f else 1):
            raise ValueError('Incorrect register result: '+c['name'])
    report=read(native/'static-report.json')
    if report['native']!=len(cases)-1 or report['stale'] or report['declined']:
        raise ValueError('Register cases did not execute natively')
    save(DIRECTORY/'registers-check.json',dict(passed=True,cases=[c['name'] for c in cases],suite=identity(suite),
        reference=compact(reference),native=compact(native),limits=['Register loading and FR bank effects, not general FP arithmetic.']))
    print(json.dumps(dict(passed=True,register_cases=len(cases),native_instructions=report['native'],fpu_disabled_fault=True)),flush=True)


def frontier():
    path=run('boot-frontier',strict=True,start='0xac010000',limit=100000,expect_stop=True)
    report=read(path/'static-report.json')
    save(DIRECTORY/'frontier.json',dict(passed=True,evidence=stopped_evidence(path)))
    print(json.dumps(dict(native=report['native'],stop=report['stop'])),flush=True)


def check_saved_registers():
    """Startup SR/VBR/FPSCR reads and DBR writes; complete architectural state."""
    cases=[]; expected=[]; faults=[]
    specs=[(0x10098,0x0122,60,1),(0x100ae,0x0022,60,0),
           (0x1009e,0x0102,57,1),(0x100a4,0x016a,66,1),(0x100b8,0x40fa,0,64)]
    for offset,op,source,dest in specs:
        values=(0,1,0x400003f2,0x700083f3) if source==57 else (0,1,0x8c004001,0xffffffff)
        for value in values:
            s=state(len(cases),0xac000000+offset); s[source]=value
            # FD is a trap for FPSCR reads only; include it in SR and DBR cases.
            if source==0: s[57]|=0x8000
            disabled=source==66 and value==0xffffffff
            if disabled: s[57]|=0x8000
            cases.append(dict(name=f'{op:04x}-{value:08x}',steps=1,state=s,
                              patches=[(offset,struct.pack('<H',op))]))
            e=list(s); e[56]+=2
            if not disabled: e[dest]=value
            expected.append(tuple(e)); faults.append(dict(pc=s[56],event=0x800) if disabled else None)
    suite=DIRECTORY/'saved-registers.bin'; write_suite(suite,cases)
    reference=run('saved-registers-reference',mode='off',suite=suite)
    native=run('saved-registers-strict',suite=suite,strict=True)
    actual=oracle(native)
    if actual!=oracle(reference) or any(len(part)!=len(cases) for part in actual):
        raise ValueError('Saved-register CPU/RAM/steps/faults/cycles differ')
    for c,e,f,(words,ram),flow,fault in zip(cases,expected,faults,*actual[:3]):
        if words!=e or ram or fault!=f or flow['steps']!=(0 if f else 1):
            raise ValueError('Incorrect saved-register result: '+c['name'])
    report=read(native/'static-report.json')
    if report['native']!=len(cases)-1 or report['stale'] or report['declined']:
        raise ValueError('Saved-register cases did not execute natively')
    save(DIRECTORY/'saved-registers-check.json',dict(passed=True,cases=[c['name'] for c in cases],
        suite=identity(suite),reference=compact(reference),native=compact(native),
        limits=['Register transfers only; no debug exception handling or general FP arithmetic.',
                'Host register transfers in delay slots remain unsupported.']))
    print(json.dumps(dict(passed=True,saved_register_cases=len(cases),native_instructions=report['native'],
                          fpu_disabled_fault=True)),flush=True)


def compare_ram(reference_entry,reference_exit,native_entry,native_exit):
    """Compare every byte without hiding differences already present at entry.

    Independent HLE boots contain varying system information. Such bytes must
    remain unchanged in both runs; every execution-produced difference fails.
    """
    if not reference_entry or len({len(x) for x in (reference_entry,reference_exit,native_entry,native_exit)})!=1:
        raise ValueError('Incomplete RAM snapshots')
    changes={}; initial=[]
    for i,(a,b,c,d) in enumerate(zip(reference_entry,reference_exit,native_entry,native_exit)):
        if a!=c:
            if b!=a or d!=c: raise ValueError(f'Differing RAM input was modified at {i:#x}')
            initial.append(i)
        elif b!=d:
            raise ValueError(f'Native RAM result differs at {i:#x}')
        if a!=b: changes[i]=b
    return changes,initial


def check_hardware():
    cases=[]; expected=[]; ccr=mmucr=0
    specs=[(0xff00001c,v) for v in (0,0x808,0xffffffff,0)]
    specs += [(0xff000010,v) for v in (0,4,0xfcfcff04,0,1)]
    for address,value in specs:
        s=state(len(cases),0xac01002a); s[0]=value; s[1]=address
        cases.append(dict(name=f'{address:08x}-{value:08x}',steps=1,state=s,
                          patches=[(0x1002a,struct.pack('<H',0x2102))]))
        if address==0xff00001c: ccr=value&0x89af&~0x808
        else: mmucr=value&0xfcfcff05&~4
        expected.append([ccr,mmucr])
    suite=DIRECTORY/'hardware.bin'; write_suite(suite,cases)
    reference=run('hardware-reference',mode='off',suite=suite)
    native=run('hardware-strict',suite=suite,strict=True)
    actual=oracle(native)
    if actual!=oracle(reference) or any(len(part)!=len(cases) for part in actual):
        raise ValueError('Control-register CPU/RAM/steps/faults/cycles differ')
    for path in (reference,native):
        if read(path/'oracle-timing.json')['hardware']!=expected:
            raise ValueError('Control-register hardware state differs')
    for c,(words,ram),flow,fault in zip(cases,*actual[:3]):
        e=list(c['state']); e[56]+=2
        if words!=tuple(e) or ram or fault or flow['steps']!=1:
            raise ValueError('Incorrect control-register store effects')
    report=read(native/'static-report.json')
    if report['native']!=len(cases) or report['control_writes']!=len(cases) or report['declined'] or report['stale']:
        raise ValueError('Control-register stores were not native')
    negatives=[]
    for name,address,mode in (('unaligned-control',0xff00001d,'host'),
                              ('unadmitted-device',0xff000020,'host'),
                              ('control-alias',0x1f00001c,'host'),
                              ('direct-mode-control',0xff00001c,'ram')):
        c=dict(cases[0],state=list(cases[0]['state']))
        c['state'][1]=address
        rejected=DIRECTORY/'hardware-rejected.bin'; write_suite(rejected,[c])
        path=run(name,mode=mode,suite=rejected,strict=True,expect_stop=True)
        r=read(path/'static-report.json')
        if r['stop']['reason']!='operation_declined' or r['stop']['pc']!=0xac01002a or r['native'] or r['writes']:
            raise ValueError('Unsafe hardware access was not rejected before its effects')
        negatives.append(dict(name=name,evidence=stopped_evidence(path)))
    # Enabling MMU is a valid host write but must stop native continuation.
    c=dict(cases[-1],steps=2); write_suite(DIRECTORY/'hardware-rejected.bin',[c])
    path=run('mmu-context-stop',suite=DIRECTORY/'hardware-rejected.bin',strict=True,expect_stop=True)
    r=read(path/'static-report.json'); stop=r['stop']
    if (stop['reason'],stop['pc'],stop['after_fetch'],r['native'],r['mmucr'])!=('unsupported_context',0xac01002c,False,1,1):
        raise ValueError('MMU transition escaped the native context guard')
    if tuple(stop['state'])!=actual[0][-1][0]: raise ValueError('MMU stop state differs')
    negatives.append(dict(name='mmu-context-stop',evidence=stopped_evidence(path)))
    # The existing 16 cases cover unchanged RAM guards, code writes and faults.
    old=read(ROOT/'private/recomp/static-v1/live/correctness.json')['groups'][1]['runs'][0]
    guards=run('startup-memory-guards',suite=ROOT/'private/recomp/static-v1/live/guards.bin')
    if oracle(guards)!=oracle(Path(old['metadata']['output'])): raise ValueError('RAM guard regression')
    save(DIRECTORY/'hardware-check.json',dict(passed=True,suite=identity(suite),cases=len(cases),
        reference=compact(reference),native=compact(native),negative_cases=negatives,
        ram_guard_cases=16,ram_guards=compact(guards),limits=['Only aligned CCR/MMUCR words in host-memory mode are admitted.']))
    print(json.dumps(dict(passed=True,hardware_cases=len(cases),negative_cases=len(negatives),ram_guard_cases=16)),flush=True)


def probe():
    if not all(read(DIRECTORY/p)['passed'] for p in ('status-check.json','registers-check.json','hardware-check.json','saved-registers-check.json','handoff-ops-check.json')):
        raise ValueError('Complete focused startup checks first')
    plan=entry_plan()
    reference=run('entry-reference',mode='off',region=True)
    native=run('entry-strict',strict=True,start='0xac010000',limit=100000,region=True)
    report=read(native/'static-report.json')
    events=capture_events(reference,plan)
    if capture_events(native,plan)!=events: raise ValueError('Native fetch sequence or intermediate CPU state differs')
    if report['native']!=len(events[0][0]) or report['stale'] or report['declined']:
        raise ValueError('Startup did not execute entirely natively')
    for key,flows in (('call_sites',('call','indirect_call')),('return_sites',('return',))):
        expected=Counter(e['pc'] for e in events[0][0] if decode(e['pc'],e['op'],host=True).flow in flows)
        if dict(report[key])!=dict(expected): raise ValueError('Startup call/return accounting differs: '+key)
    ram=[]; snapshots={}; native_snapshots={}
    for edge in ('entry','exit'):
        paths=[path/f'region-0-{edge}.ram.bin' for path in (reference,native)]
        snapshots[edge]=paths[0].read_bytes()
        native_snapshots[edge]=paths[1].read_bytes()
        if any(p.stat().st_size!=16*1024*1024 for p in paths): raise ValueError('Incomplete whole-RAM capture')
        ram.extend(identity(p) for p in paths)
        cpu=[read(path/f'region-0-{edge}.cpu.json') for path in (reference,native)]
        if any(cpu[0][k]!=cpu[1][k] for k in ('cycle_counter','guest_cycles','ccr','mmucr','startup_hardware')):
            raise ValueError('Live cycles or hardware mismatch at '+edge)
    # Also cross-check the copy/clear segment against the original retained
    # independent recording, not just the newly built interpreter.
    retained_plan=read_plan(ROOT/'config/regions.json')
    retained=capture_events(CAPTURE,retained_plan)
    current=events[0]
    keys=lambda rows:[(e['pc'],e['op'],e['delay']) for e in rows]
    for region,(fetches,boundaries) in zip(retained_plan['regions'],retained):
        start=next(i for i,e in enumerate(current[0]) if e['pc']==region['entry'])
        end=next((i for i,e in enumerate(current[0]) if i>=start and e['pc']==region['exit']),len(current[0]))
        if keys(current[0][start:end])!=keys(fetches): raise ValueError('Retained region fetches differ: '+region['name'])
        leaders={e['state'][56] for e in boundaries}
        states=[e['state'] for e in current[1] if start<=e['fetches']<=end and e['state'][56] in leaders]
        if states!=[e['state'] for e in boundaries]: raise ValueError('Retained CPU boundaries differ: '+region['name'])
    changes,initial_differences=compare_ram(snapshots['entry'],snapshots['exit'],
                                          native_snapshots['entry'],native_snapshots['exit'])
    # Preserve an independent whole-path CPU/fetch reference taken before adding
    # the native context operations and hardware snapshot instrumentation.
    original=read(DIRECTORY/'handoff-reference.json')
    if identity(Path(original['path'])/'run.json')!=original['run']:
        raise ValueError('Handoff reference identity changed')
    if capture_events(Path(original['path']),plan)!=events:
        raise ValueError('Original handoff CPU/fetch reference differs')
    if current[1][-1]['state'][56]!=0x0c020000 or keys(current[0][-2:])!=[(0x8c004410,0x002b,False),(0x8c004412,0x0009,True)]:
        raise ValueError('Main-image entry was not reached through the expected RTE handoff')
    record=dict(passed=True,entry_plan=plan,reference=compact(reference),native=compact(native),
        reference_events=identity(reference/'region-events.jsonl'),native_events=identity(native/'region-events.jsonl'),
        ram=ram,matched_cpu_words=69,matched_boundaries=len(current[1]),native_fetches=report['native'],
        ram_results_match=True,whole_ram_identical=not initial_differences,
        unchanged_initial_ram_differences=initial_differences,
        changed_ram_bytes=len(changes),copied_bytes=8288,initially_cleared_bytes=4480,
        live_cycle_endpoints_match=True,control_registers_match=True,matched_hardware_words=214,
        retained_reference=str(CAPTURE),handoff_reference=original,
        checkpoint=dict(pc=0x0c020000,next='Advance through the main-image initialization phase; choose a meaningful observed marker before extending the goal.'),
        limits=['First main-image handoff only; its first instruction has not executed. Not title screen or gameplay.',
                'No game-instruction interpreter fallback after the recorded entry; HLE loader runs before arming.',
                'Independent HLE boots can have different inputs; all such RAM bytes must remain unchanged in both runs.',
                'Flycast retains hardware services; live cycle equality is checked at the entry and exit snapshots.'])
    save(DIRECTORY/'boot-check.json',record)
    shutil.copy2(ROOT/'build/flycast/research-build.json',DIRECTORY/'build.json')
    print(json.dumps(dict(passed=True,native_fetches=report['native'],cpu_boundaries=len(current[1]),
                         changed_ram_bytes=len(changes),pc='0x0c020000',ram_results_match=True,
                         unchanged_initial_ram_differences=len(initial_differences))),flush=True)


def cleanup_plan():
    if not all(read(DIRECTORY/name)['passed'] for name in ('calls-check.json','boot-check.json','registers-check.json','hardware-check.json','saved-registers-check.json','handoff-ops-check.json')):
        raise ValueError('Incomplete checks')
    files=[]
    def add(path,reason):
        path=path.resolve(); relative=path.relative_to(ROOT).as_posix()
        files.append(dict(path=relative,bytes=path.stat().st_size,sha256=digest(path),reason=reason))
    for name in read(DIRECTORY/'fixtures.json')['suites']:
        path=DIRECTORY/(name+'.bin')
        if path.exists(): add(path,'regenerable subset or mutation of retained function fixture')
    for name in ('status.bin','status-interrupt-stop.bin','registers.bin','hardware.bin','hardware-rejected.bin','saved-registers.bin','handoff.bin','handoff-negative.bin'):
        path=DIRECTORY/name
        if path.exists(): add(path,'regenerable focused startup fixture')
    for r in read(DIRECTORY/'runs.json'):
        trace=Path(r['output']).resolve(); runtime=Path(r['runtime']).resolve()
        if trace.parent!=ROOT/'private/traces' or runtime.parent!=ROOT/'private/flycast' or trace.name!=runtime.name or '-native-' not in trace.name:
            raise ValueError('Cleanup containment mismatch')
        for path in runtime.rglob('*'):
            if path.is_file(): add(path,'completed disposable native-check run home')
        # Keep CPU/event references and concise results. Whole-RAM snapshots
        # can be reconstructed; the original copy/clear capture stays protected.
        for path in trace.glob('*.ram.bin'): add(path,'validated regenerable startup RAM snapshots')
    native=Path(read(DIRECTORY/'boot-check.json')['native']['metadata']['output'])
    events=native/'region-events.jsonl'
    if events.exists():
        if digest(events)!=read(DIRECTORY/'boot-check.json')['native_events']['sha256']:
            raise ValueError('Validated native event stream changed')
        add(events,'native event stream verified identical to retained interpreter checkpoint capture')
    handoff=Path(read(DIRECTORY/'handoff-reference.json')['path'])
    reference=Path(read(DIRECTORY/'boot-check.json')['reference']['metadata']['output'])/'region-events.jsonl'
    if reference.exists() and reference.parent!=handoff and digest(reference)==digest(handoff/'region-events.jsonl'):
        add(reference,'duplicate interpreter events; original handoff reference retained')
    previous=ROOT/'private/recomp/static-v1/live/kernel.inc'
    if previous.exists():
        if digest(previous)!=read(previous.parent/'generation.json')['generated']['sha256']: raise ValueError('Prior generated code changed')
        add(previous,'superseded small memory-pilot kernel; metadata and results retained')
    baseline=read(ROOT/'private/recomp/static-v1/live/previous-build.json')
    preserved=[identity(ROOT/p) for p in ('private/files/1ST_READ.BIN','private/recomp/dream-functions-v1/suite.bin',
        'build/flycast/Release/flycast.exe','private/recomp/static-v1/boot/kernel.inc',
        'private/recomp/static-v1/boot/calls-check.json','private/recomp/static-v1/boot/boot-check.json',
        'private/recomp/static-v1/boot/status-check.json','private/recomp/static-v1/boot/registers-check.json',
        'private/recomp/static-v1/boot/hardware-check.json','private/recomp/static-v1/boot/saved-registers-check.json',
        'private/recomp/static-v1/boot/handoff-ops-check.json','private/recomp/static-v1/boot/handoff-reference.json')]
    for name in ('region-events.jsonl','region-0-entry.cpu.json','region-0-exit.cpu.json','run.json'):
        preserved.append(identity(handoff/name))
    for name in ('region-0-entry.ram.bin','region-0-exit.ram.bin','region-1-entry.ram.bin','region-1-exit.ram.bin','region-events.jsonl'):
        preserved.append(identity(CAPTURE/name))
    for source in baseline['aot_sources']:
        path=Path(source['file'])
        if digest(path)!=source['sha256']: raise ValueError('Retained v8 generated code changed')
        preserved.append(identity(path))
    if digest(Path(baseline['fp_source']))!=baseline['fp_source_sha256']: raise ValueError('Retained FP changed')
    preserved.append(identity(Path(baseline['fp_source'])))
    plan=DIRECTORY/'cleanup.json'
    sequence=1
    while Path(str(plan)+'.applied.json').exists():
        sequence+=1; plan=DIRECTORY/f'cleanup-{sequence}.json'
    save(plan,dict(schema=1,workspace=str(ROOT),protected_paths=['private/recomp/live-v8-split','private/recomp/dream-functions-v1',CAPTURE.relative_to(ROOT).as_posix()],
                   preserved_checks=preserved,files=files))
    print(json.dumps(dict(manifest=str(plan),files=len(files),bytes=sum(r['bytes'] for r in files))))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('command',choices=('prepare','check_calls','check_status','check_registers','check_hardware','check_saved_registers','frontier','probe','cleanup_plan'))
    a=p.parse_args(); globals()[a.command]()
