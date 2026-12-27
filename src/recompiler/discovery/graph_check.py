"""Multi-instruction CFG equivalence, resumption and self-modification checks."""
import json
import argparse
import struct
from pathlib import Path
from roots import ROOT, read, identity, digest
from boot import run, edit_record, stopped_evidence
from live_check import oracle, compact, save
from pilot import RETAINED, subset_records
from protocol import write_suite
from prepare import state

DIRECTORY=ROOT/'private/recomp/static-v1/graph'


def check():
    DIRECTORY.mkdir(exist_ok=True)
    source=read(RETAINED/'suite.json')
    if digest(RETAINED/'suite.bin')!=source['suite_sha256']:
        raise ValueError('Changed independent input fixture')
    old=Path(read(RETAINED/'validation.json')['oracle'])
    flow=read(old/'oracle-flow.json')['cases']
    selected=[]
    for pc in (0x8c02005e,0x8c021a20):
        selected += [i for i,c in enumerate(source['cases']) if c['pc']==pc][:4]
    records=subset_records(RETAINED/'suite.bin',selected)
    cases=[];names=[]
    def add(name,record,steps):
        data=bytearray(record);struct.pack_into('<II',data,0,steps,0)
        cases.append(data);names.append(dict(name=name,steps=steps))
    for index in selected:
        add(source['cases'][index]['name'],records[index],flow[index]['steps'])
    call=next(i for i in selected if source['cases'][i]['pc']==0x8c021a20)
    for steps in (1,2,3,7,31,32,33,64,128,219):
        add('call-budget-'+str(steps),records[call],steps)
    for alias in (0x0c000000,0xac000000):
        record=edit_record(records[call],[(56,alias+0x21a20)],
            [(0x21a50,struct.pack('<I',alias+0x21ae0))])
        add('call-alias-'+hex(alias),record,flow[call]['steps'])
    suite=DIRECTORY/'control.bin'
    suite.write_bytes(b'F355OR02'+struct.pack('<I',len(cases))+b''.join(cases))
    reference=run('graph-control-reference',mode='off',suite=suite)
    expected=oracle(reference)
    if any(expected[2]):raise ValueError('Unexpected independent fixture fault')
    evidence={};counts={}
    for dispatch in ('instruction','graph'):
        native=run('graph-control-'+dispatch,suite=suite,strict=True,dispatch=dispatch)
        if oracle(native)!=expected:raise ValueError('CPU/RAM/steps/faults/cycles differ: '+str(native))
        report=read(native/'static-report.json')
        if report['stale'] or report['declined'] or report['dispatch_mode']!=dispatch:
            raise ValueError('Incomplete native execution')
        evidence[dispatch]=compact(native)
        counts[dispatch]={k:report[k] for k in ('native','instruction_dispatches','direct_links')}
    if not (counts['graph']['direct_links']>0 and counts['instruction']['direct_links']==0
            and counts['graph']['instruction_dispatches']<counts['instruction']['instruction_dispatches']
            and counts['graph']['native']==counts['instruction']['native']):
        raise ValueError('Graph did not replace instruction dispatch')
    # A direct edge must still catch a store that changes the very next opcode.
    s=state(0,0x8c020066);s[1]=0x8c020068;s[3]=0
    stale=DIRECTORY/'self-modifying.bin'
    write_suite(stale,[dict(steps=2,state=s,patches=[(0x20066,struct.pack('<HHH',0x2132,0x7104,0x3122))])])
    stopped=run('graph-self-modifying',suite=stale,strict=True,expect_stop=True)
    report=read(stopped/'static-report.json');stop=report['stop']
    if (stop['reason'],stop['pc'],stop['after_fetch'],report['native'],report['stale'])!=('changed_opcode',0x8c020068,True,1,1):
        raise ValueError('Direct edge bypassed a modified opcode')
    save(DIRECTORY/'control-check.json',dict(passed=True,cases=names,suite=identity(suite),
        reference=compact(reference),native=evidence,counters=counts,self_modification=stopped_evidence(stopped),
        limits=['Controlled function inputs and instruction budgets; full device scheduling is checked by continuous boot.',
                'Function candidates are not a claim of recovered original source functions.']))
    print(json.dumps(dict(passed=True,cases=len(cases),counters=counts,self_modification=True)),flush=True)


def cleanup_plan():
    """Discard only closed experiment homes and superseded benchmark captures."""
    from roots import CAPTURE
    menu=DIRECTORY/'menu'
    verified=read(menu/'check.json');accepted=read(menu/'native.json')
    if not verified['passed'] or verified['native']!=accepted['run']:
        raise ValueError('Cleanup requires the accepted graph menu comparison')
    kept=[Path(accepted['path'])]
    performance=read(menu/'performance.json')
    measured=read(DIRECTORY/'menu-performance.json')
    if not measured['passed'] or measured['run']!=performance['run']:
        raise ValueError('Cleanup requires the accepted recorder-free result')
    kept.append(Path(performance['path']))
    for kind in ('reference','native'):
        kept.append(Path(read(ROOT/('private/recomp/static-v1/menu/'+kind+'.json'))['path']))
    files={}
    def add(path,reason):
        if path.is_file():files[str(path)]=dict(**identity(path),bytes=path.stat().st_size,reason=reason)
    runs=[r for r in read(ROOT/'private/recomp/static-v1/boot/runs.json') if '-native-graph-' in Path(r['output']).name]
    runs+=read(menu/'runs.json')
    status=read(ROOT/'private/recomp/static-v1/boot/status-check.json')
    for key in ('reference','native','interrupt_stop'):
        metadata=status[key]['metadata']
        runs.append(dict(output=metadata['output'],runtime=metadata['runtime']))
    for run_record in runs:
        path=Path(run_record['output'])
        if not (path/'process-exit.json').exists():raise ValueError('Run is not closed: '+str(path))
        for p in Path(run_record['runtime']).rglob('*'):add(p,'closed graph experiment run home')
        if path not in kept:
            for pattern in ('*.ram.bin','region-events.jsonl','*.png'):
                for p in path.glob(pattern):add(p,'superseded short comparison capture')
    preserved=[p for directory in kept for p in directory.iterdir() if p.is_file()]
    preserved += [p for p in CAPTURE.glob('*.ram.bin')]
    preserved += [p for p in (ROOT/'private/recomp/live-v8-split').iterdir() if p.is_file()]
    preserved += [DIRECTORY/'kernel.inc',DIRECTORY/'graph.json.gz',ROOT/'private/recomp/static-v1/boot/kernel.inc',
        ROOT/'build/flycast/Release/flycast.exe',ROOT/'private/recomp/static-v1/main-loop/console-flash.bin']
    vmu=ROOT/'private/flycast/20261002T132501719Z-play-controller-prerun/data'
    preserved += list(vmu.glob('*vmu_save_*.bin'))
    output=DIRECTORY/'cleanup.json'
    if Path(str(output)+'.applied.json').exists():raise ValueError('Cleanup was already applied')
    save(output,dict(schema=1,workspace=str(ROOT),files=list(files.values()),
        preserved_checks=[identity(p) for p in preserved],
        protected_paths=[p.relative_to(ROOT).as_posix() for p in kept]+[
            CAPTURE.relative_to(ROOT).as_posix(),'private/recomp/live-v8-split',vmu.relative_to(ROOT).as_posix()]))
    print(json.dumps(dict(manifest=str(output),files=len(files),bytes=sum(f['bytes'] for f in files.values()))))


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cleanup-plan',action='store_true')
    if parser.parse_args().cleanup_plan:cleanup_plan()
    else:check()
