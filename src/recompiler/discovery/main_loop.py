"""Bounded native initialization and first top-level loop milestone."""
import argparse
import json
from pathlib import Path
from roots import ROOT, read, jsonl, identity, digest
from connected import plan_bytes,cpu_words
from boot import run, save, stopped_evidence

DIRECTORY=ROOT/'private/recomp/static-v1/main-loop'


def plan():
    DIRECTORY.mkdir(exist_ok=True)
    leaders=[0xac010000,0x8c004440,0x0c020000]
    leaders+=list(range(0x0c020520,0x0c02077a,2))
    p=dict(schema=2,regions=[dict(name='initialization-and-first-loop',entry=0xac010000,
        exit=0x0c020734,exit_predecessor=0x0c020778,max_fetches=2000000000,
        rtc_seed=0x905f0000,
        blocks=[[pc,pc+2] for pc in leaders])])
    (DIRECTORY/'region.bin').write_bytes(plan_bytes(p))
    save(DIRECTORY/'plan.json',p)
    return p


def reference():
    p=plan()
    seed=DIRECTORY/'console-flash.bin'
    path=run('main-loop-reference',mode='off',region=True,region_path=DIRECTORY/'region.bin',frames=1800,
        flash_seed=seed if seed.exists() else None,rtc_seed='0x905f0000')
    events=jsonl(path/'region-events.jsonl')
    complete=events[-1].get('complete') is True
    save(DIRECTORY/'reference.json',dict(path=str(path),run=identity(path/'run.json'),
        plan=p,complete=complete,summary=[e for e in events if e['type'] in ('region_end','fetch_digest','end')]))
    print(json.dumps(dict(path=str(path),complete=complete,summary=read(DIRECTORY/'reference.json')['summary'])))
    if not complete: raise ValueError('Incomplete main-loop reference: '+str(path))


def frontier():
    plan()
    seed=DIRECTORY/'console-flash.bin'
    if not seed.exists():
        meta=read(Path(read(DIRECTORY/'reference.json')['path'])/'run.json')
        seed.write_bytes((Path(meta['runtime'])/'data/dc_nvmem.bin').read_bytes())
    path=run('main-loop-frontier',strict=True,start='0xac010000',limit=2000000000,
        region=True,region_path=DIRECTORY/'region.bin',expect_stop=None,frames=1800,flash_seed=seed,rtc_seed='0x905f0000')
    evidence=stopped_evidence(path)
    save(DIRECTORY/'frontier.json',dict(path=str(path),evidence=evidence))
    check_prefix(path)
    report=evidence['static_report']
    print(json.dumps(dict(path=str(path),native=report['native'],stop=report['stop'])))
    if not report['stop']: verify()


def verify():
    from boot import compare_ram
    reference=Path(read(DIRECTORY/'reference.json')['path'])
    native=Path(read(DIRECTORY/'frontier.json')['path'])
    check_prefix(native)
    a,b=[jsonl(p/'region-events.jsonl') for p in (reference,native)]
    reports=[]
    for path,events in ((reference,a),(native,b)):
        reports.append(validate_events(events))
        boundaries=[e for e in events if e['type']=='boundary']
        for edge,index in (('entry',0),('exit',-1)):
            if cpu_words(path/f'region-0-{edge}.cpu.json')!=boundaries[index]['state']:
                raise ValueError('CPU snapshot differs from its recorded boundary')
    if reports[0]!=reports[1]: raise ValueError('Full ordered fetch digest or event count differs')
    report=read(native/'static-report.json')
    if report['stop'] or report['stale'] or report['declined'] or report['native']!=reports[0][0]['fetches']:
        raise ValueError('Not entirely native through loop completion')
    ram={}
    for edge in ('entry','exit'):
        ram[edge]=[(p/f'region-0-{edge}.ram.bin').read_bytes() for p in (reference,native)]
        cpus=[read(p/f'region-0-{edge}.cpu.json') for p in (reference,native)]
        for field in ('guest_cycles','cycle_counter','startup_hardware'):
            if cpus[0][field]!=cpus[1][field]:raise ValueError('Hardware/cycle mismatch: '+edge+' '+field)
        if all('store_queues' in c for c in cpus) and cpus[0]['store_queues']!=cpus[1]['store_queues']:
            raise ValueError('Store queue mismatch: '+edge)
    changes,inputs=compare_ram(ram['entry'][0],ram['exit'][0],ram['entry'][1],ram['exit'][1])
    save(DIRECTORY/'check.json',dict(passed=True,reference=identity(reference/'run.json'),native=identity(native/'run.json'),
        native_fetches=report['native'],bios_services=report['bios_services'],matched_summary=reports[0],
        changed_ram_bytes=len(changes),unchanged_input_bytes=inputs,matched_cpu_words=69,
        checkpoint='0x0c020776 -> 0x0c020778 (slot) -> 0x0c020734'))
    print(json.dumps(read(DIRECTORY/'check.json')))


def validate_events(events):
    """Check completeness independently of the recorder's claimed counts."""
    if not events or events[0].get('schema')!=2 or events[-1]!=dict(type='end',complete=True,completed_regions=1):
        raise ValueError('Incomplete compact capture')
    select=lambda kind:[e for e in events if e['type']==kind]
    if any(len(select(k))!=1 for k in ('header','begin','end','region_end','fetch_digest')):
        raise ValueError('Missing or duplicate region envelope')
    end=select('region_end')[0];digest=select('fetch_digest')[0]
    fetches=select('fetch');boundaries=select('boundary')
    if (end['boundaries']!=len(boundaries) or end['disturbances']!=len(select('disturbance'))
        or digest['unique']!=len(fetches) or digest['previous']!=0x0c020778):
        raise ValueError('Capture count or loop-backedge mismatch')
    indices=[e['index'] for e in fetches]
    if indices!=sorted(set(indices)) or not indices or indices[0]!=0 or indices[-1]>=end['fetches']:
        raise ValueError('Invalid compact fetch ordering')
    keys=[(e['pc'],e['op'],e['delay']) for e in fetches]
    if len(keys)!=len(set(keys)): raise ValueError('Duplicate compact fetch key')
    if [e['index'] for e in boundaries]!=list(range(len(boundaries))) or any(len(e['state'])!=69 for e in boundaries):
        raise ValueError('Invalid CPU boundary sequence')
    times=[e['fetches'] for e in boundaries]
    if not times or times[0]!=0 or times[-1]!=end['fetches'] or times!=sorted(times):
        raise ValueError('Missing or unordered CPU endpoint')
    visits=[e for e in boundaries if e['state'][56]==0x0c020734]
    if len(visits)!=2 or visits[-1]!=boundaries[-1] or boundaries[0]['state'][56]!=0xac010000:
        raise ValueError('First loop iteration not established')
    return [end,digest]


def check_prefix(path=None):
    reference=read(DIRECTORY/'reference.json')
    if identity(Path(reference['path'])/'run.json')!=reference['run']: raise ValueError('Changed reference')
    path=path or Path(read(DIRECTORY/'frontier.json')['path'])
    kinds=('fetch','boundary','disturbance')
    rows=lambda p:[e for e in jsonl(p/'region-events.jsonl') if e['type'] in kinds]
    expected=rows(Path(reference['path'])); actual=rows(path)
    for index,(a,b) in enumerate(zip(expected,actual)):
        if a!=b:
            fields=[(i,hex(x),hex(y)) for i,(x,y) in enumerate(zip(a.get('state',[]),b.get('state',[]))) if x!=y]
            raise ValueError(f'Reference mismatch at event {index}: expected {a.get("type")} {a.get("fetches",a.get("index"))}, actual {b.get("type")} {b.get("fetches",b.get("index"))}; words {fields}; actual PC {hex(b.get("state",[0]*57)[56])}')
    if len(actual)>len(expected): raise ValueError('Native trace exceeded reference')
    save(DIRECTORY/'prefix-check.json',dict(passed=True,path=str(path),events=len(actual),
        cpu_boundaries=sum(e['type']=='boundary' for e in actual)))
    print(json.dumps(read(DIRECTORY/'prefix-check.json')))


def cleanup_plan():
    """Remove only superseded payloads and closed run homes owned by this goal."""
    from roots import CAPTURE
    reference=Path(read(DIRECTORY/'reference.json')['path'])
    latest=Path(read(DIRECTORY/'frontier.json')['path'])
    files=[]
    def add(p,reason):
        if p.is_file(): files.append(dict(**identity(p),bytes=p.stat().st_size,reason=reason))
    for entry in read(ROOT/'private/recomp/static-v1/boot/runs.json'):
        path=Path(entry['output'])
        if not any(tag in path.name for tag in ('native-main-loop-','native-loop-integer-','native-loop-memory-')): continue
        if not (path/'process-exit.json').exists(): continue
        home=Path(entry['runtime'])
        for p in home.rglob('*'): add(p,'closed run home')
        if path not in (reference,latest):
            for p in path.glob('*.ram.bin'): add(p,'superseded RAM snapshot')
            add(path/'region-events.jsonl','superseded compact trace')
    preserved=[p for path in (reference,latest) for p in path.iterdir() if p.is_file()]
    preserved += [p for p in CAPTURE.glob('*.ram.bin')]
    preserved += [p for p in (ROOT/'private/recomp/live-v8-split').iterdir() if p.is_file()]
    preserved += [ROOT/'private/recomp/static-v1/boot/kernel.inc',ROOT/'build/flycast/Release/flycast.exe']
    preserved += [DIRECTORY/'console-flash.bin']
    number=1
    while (DIRECTORY/f'cleanup-{number}.json').exists(): number+=1
    output=DIRECTORY/f'cleanup-{number}.json'
    save(output,dict(schema=1,workspace=str(ROOT),files=files,preserved_checks=[identity(p) for p in preserved],
        protected_paths=[reference.relative_to(ROOT).as_posix(),CAPTURE.relative_to(ROOT).as_posix(),'private/recomp/live-v8-split']))
    print(json.dumps(dict(manifest=str(output),files=len(files),bytes=sum(f['bytes'] for f in files))))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('command',choices=('plan','reference','frontier','check_prefix','cleanup_plan','verify'))
    globals()[p.parse_args().command]()
