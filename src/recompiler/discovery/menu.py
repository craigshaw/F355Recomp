"""Deterministic title/menu inputs, rendered evidence and strict boot progression."""
import argparse
import json
import struct
import subprocess
from pathlib import Path
from roots import ROOT, read, identity, jsonl
from boot import save
from connected import plan_bytes as region_bytes

DIRECTORY=ROOT/'private/recomp/static-v1/menu'
FLASH=ROOT/'private/recomp/static-v1/main-loop/console-flash.bin'
VMU=ROOT/'private/flycast/20261002T132501719Z-play-controller-prerun/data'
GOAL=ROOT/'config/menu-goal.json'


ANALOG=('steering','throttle','brake')


def normalized_actions(actions):
    if not 1<=len(actions)<=65536: raise ValueError('Action count')
    version=2 if any(any(k in a for k in ANALOG) for a in actions) else 1
    normalized=[]
    previous=0
    for a in actions:
        allowed={'frame','buttons','flags',*ANALOG}
        if set(a)-allowed or not {'frame','buttons','flags'}<=set(a) or any(type(v) is not int for v in a.values()):
            raise ValueError('Unknown, missing or noninteger action field')
        if not previous<a['frame']<=1000000 or not 0<=a['buttons']<=65535 or not 0<=a['flags']<=3:
            raise ValueError('Invalid or unordered action')
        if not -32768<=a.get('steering',0)<=32767 or any(not 0<=a.get(k,0)<=65535 for k in ('throttle','brake')):
            raise ValueError('Invalid analog action')
        normalized.append(dict(a,**{k:a.get(k,0) for k in ANALOG}) if version==2 else dict(a))
        previous=a['frame']
    return version,normalized


def plan_bytes(actions):
    version,actions=normalized_actions(actions)
    fields=('frame','buttons','flags')+(ANALOG if version==2 else ())
    return f'F355MN0{version}'.encode()+struct.pack('<I',len(actions))+b''.join(
        struct.pack('<IIIiII' if version==2 else '<III',*(a[k] for k in fields)) for a in actions)


def run(kind,frames,actions):
    native=kind in ('native','performance')
    DIRECTORY.mkdir(parents=True,exist_ok=True)
    plan=DIRECTORY/(kind+'-plan.bin'); plan.write_bytes(plan_bytes(actions))
    save(DIRECTORY/(kind+'-plan.json'),dict(schema=1,frames=frames,actions=actions))
    args=['pwsh','-NoProfile','-File',str(ROOT/'tools/recomp/discovery/live_run.ps1'),
        '-Label','menu-'+kind,'-Mode','Play' if kind=='survey' else 'Baseline',
        '-StaticMode','host' if native else 'off','-Frames',str(frames),
        '-MenuPlan',str(plan),'-VmuSeed',str(VMU),'-FlashSeed',str(FLASH),'-RtcSeed','0x905f0000']
    if kind not in ('survey','performance'):
        region=dict(schema=3,regions=[dict(entry=0xac010000,exit=0,max_fetches=20000000000,
            blocks=[[0xac010000,0xac010002],[0x0c020734,0x0c020736]],rtc_seed=0x905f0000,exit_frame=frames-1)])
        region_path=DIRECTORY/'region.bin';region_path.write_bytes(region_bytes(region))
        save(DIRECTORY/'region.json',region)
        args+=['-RegionPlan',str(region_path)]
    if native:args+=['-StaticPolicy','strict','-StaticStart','0xac010000','-StaticLimit','20000000000']
    result=json.loads(subprocess.run(args,text=True,capture_output=True,check=True).stdout)
    path=Path(result['Output'])
    ledger=read(DIRECTORY/'runs.json') if (DIRECTORY/'runs.json').exists() else []
    ledger.append(dict(kind=kind,output=str(path),runtime=result['Runtime'],frames=frames,actions=actions))
    save(DIRECTORY/'runs.json',ledger)
    complete=False
    if (path/'region-events.jsonl').exists():complete=jsonl(path/'region-events.jsonl')[-1].get('complete',False)
    if kind=='performance':
        report=read(path/'static-report.json');end=jsonl(path/'menu-events.jsonl')[-1]
        complete=report['complete'] and report['armed'] and not report['stop'] and end.get('complete',False) and end['frames']==frames
    save(DIRECTORY/(kind+'.json'),dict(path=str(path),run=identity(path/'run.json'),frames=frames,actions=actions,complete=complete))
    if result['ExitCode']!=0: raise ValueError('Host failed: '+str(path))
    if 'Flycast has stopped:' in (path/'flycast.log').read_text() and not (path/'static-report.json').exists():
        raise ValueError('Host stopped before evidence: '+str(path))
    print(json.dumps(dict(path=str(path),complete=complete,metrics=read(path/'metrics.json'),events=jsonl(path/'menu-events.jsonl'),
        stop=read(path/'static-report.json').get('stop') if native else None)))


def validate_capture(events,exit_frame):
    if not events or events[0].get('schema')!=3 or events[-1]!=dict(type='end',complete=True,completed_regions=1):
        raise ValueError('Incomplete frame capture')
    select=lambda kind:[e for e in events if e['type']==kind]
    for kind in ('header','begin','region_end','fetch_digest','frame_exit','end'):
        if len(select(kind))!=1:raise ValueError('Invalid capture envelope: '+kind)
    end=select('region_end')[0]; fetches=select('fetch'); boundaries=select('boundary')
    if end['boundaries']!=len(boundaries) or end['disturbances']!=len(select('disturbance')):
        raise ValueError('Capture count mismatch')
    if select('fetch_digest')[0]['unique']!=len(fetches):raise ValueError('Fetch count mismatch')
    indices=[e['index'] for e in fetches]
    keys=[(e['pc'],e['op'],e['delay']) for e in fetches]
    if not indices or indices[0]!=0 or indices!=sorted(set(indices)) or indices[-1]>=end['fetches'] or len(set(keys))!=len(keys):
        raise ValueError('Invalid compact fetch sequence')
    if [e['index'] for e in boundaries]!=list(range(len(boundaries))) or any(len(e['state'])!=69 for e in boundaries):
        raise ValueError('Invalid CPU checkpoints')
    counts=[e['fetches'] for e in boundaries]
    if not counts or counts[0]!=0 or counts[-1]!=end['fetches'] or counts!=sorted(counts) or boundaries[0]['state'][56]!=0xac010000:
        raise ValueError('Missing CPU endpoints')
    frames=[e['frame'] for e in select('frame_boundary')]
    entries=[e for e in select('snapshot') if e['name']=='region-0-entry']
    if len(entries)!=1:raise ValueError('Missing entry frame')
    first=max(1,entries[0]['frame'])
    if not first<exit_frame or frames!=list(range(first,exit_frame)) or select('frame_exit')[0]['frame']!=exit_frame:
        raise ValueError('Missing frame checkpoint or premature completion')
    return dict(fetches=end['fetches'],boundaries=len(boundaries),interrupts_and_exceptions=end['disturbances'],
        digest=select('fetch_digest')[0],exit=select('frame_exit')[0])


def validate_menu(events,actions,exit_frame,*,max_capture_lag=0):
    # captured_frame records CPU scanout when the asynchronous UI callback starts,
    # not the GPU image's originating frame. Callers allowing lag must separately
    # establish image identity; exact-frame validation remains the default.
    if max_capture_lag<0:raise ValueError('Invalid capture lag')
    version,actions=normalized_actions(actions)
    fields=('frame','buttons','flags')+(ANALOG if version==2 else ())
    if not events or events[0]!=dict(type='header',schema=version,actions=len(actions)) or events[-1].get('type')!='end':
        raise ValueError('Incomplete menu envelope')
    actual=[e for e in events if e['type']=='action']
    if [{k:e[k] for k in fields} for e in actual]!=actions:
        raise ValueError('Input script differs')
    end=events[-1]
    if not end.get('complete') or end['frames']!=exit_frame or end['actions']!=len(actions) or not end['polls']:
        raise ValueError('Incomplete input run')
    images=[e for e in events if e['type']=='image']
    wanted=[a['frame'] for a in actions if a['flags']&1]
    if [e['requested_frame'] for e in images]!=wanted or any(not e['ok'] or not 0<=e['captured_frame']-e['requested_frame']<=max_capture_lag for e in images):
        raise ValueError('Missing, failed or delayed rendered checkpoint')
    if version==2:
        inputs=[e for e in events if e['type']=='input']
        if len(inputs)!=len(actions):raise ValueError('Input action was not polled')
        for i,(a,e) in enumerate(zip(actual,inputs)):
            next_frame=actual[i+1]['frame'] if i+1<len(actual) else exit_frame+1
            if e['action_frame']!=a['frame'] or not a['frame']<=e['frame']<next_frame or e['poll']!=a['polls']+1 or any(e[k]!=a[k] for k in ('buttons',*ANALOG)):
                raise ValueError('Applied controller input differs')
    return actual,images,end


def check_prefix():
    records=[read(DIRECTORY/(k+'.json')) for k in ('reference','native')]
    for r in records:
        if identity(Path(r['path'])/'run.json')!=r['run']:raise ValueError('Changed run identity')
    kinds=('fetch','boundary','disturbance','frame_boundary')
    rows=lambda r:[e for e in jsonl(Path(r['path'])/'region-events.jsonl') if e['type'] in kinds]
    a,b=map(rows,records)
    for index,(x,y) in enumerate(zip(a,b)):
        if x!=y:
            fields=[(i,hex(v),hex(w)) for i,(v,w) in enumerate(zip(x.get('state',[]),y.get('state',[]))) if v!=w]
            raise ValueError(f'Event {index} differs: {x.get("type")} fetch {x.get("fetches",x.get("index"))}, CPU {fields}; native {y}')
    if len(b)>len(a):raise ValueError('Native exceeded reference evidence')
    result=dict(passed=True,events=len(b),cpu_boundaries=sum(e['type']=='boundary' for e in b))
    save(DIRECTORY/'prefix-check.json',result)
    print(json.dumps(result))


def verify():
    from connected import cpu_words
    check_prefix()
    records=[read(DIRECTORY/(k+'.json')) for k in ('reference','native')]
    if records[0]['actions']!=records[1]['actions'] or records[0]['frames']!=records[1]['frames']:
        raise ValueError('Different requested workloads')
    paths=[Path(r['path']) for r in records];target=records[0]['frames']-1;actions=records[0]['actions']
    goal=read(GOAL)
    if actions!=goal['actions'] or target!=goal['frames']-1:raise ValueError('Workload differs from the visual goal')
    captures=[validate_capture(jsonl(p/'region-events.jsonl'),target) for p in paths]
    if captures[0]!=captures[1]:raise ValueError('Whole-path fetch/CPU/frame summary differs')
    menus=[validate_menu(jsonl(p/'menu-events.jsonl'),actions,target) for p in paths]
    if menus[0]!=menus[1]:raise ValueError('Input poll, cycle or screen timing differs')
    native=read(paths[1]/'static-report.json')
    if not native['complete'] or not native['armed'] or native['policy']!='strict' or native['stop'] or native['stale'] or native['declined'] or native['native']!=captures[0]['fetches']:
        raise ValueError('Not continuous strict native execution')
    identities=[read(p/'run.json') for p in paths]
    for field in ('initial_vmus','flash_seed_sha256','rtc_seed','disc_sha256','menu_plan_sha256','region_plan_sha256'):
        if identities[0][field]!=identities[1][field]:raise ValueError('Different input: '+field)
    if identities[0]['static_mode']!='off' or identities[0]['mode']!='Baseline':raise ValueError('Reference is not independent interpreter execution')
    if identities[1]['aot_mode']!='off':raise ValueError('Legacy AOT enabled')
    snapshots=['region-0-entry','region-0-exit']+['menu-'+str(a['frame']) for a in actions if a['flags']&2]
    for name in snapshots:
        if read(paths[0]/(name+'.cpu.json'))!=read(paths[1]/(name+'.cpu.json')):raise ValueError('CPU/hardware snapshot mismatch: '+name)
        if (paths[0]/(name+'.ram.bin')).read_bytes()!=(paths[1]/(name+'.ram.bin')).read_bytes():raise ValueError('RAM mismatch: '+name)
    boundaries=lambda p:[e for e in jsonl(p/'region-events.jsonl') if e['type']=='boundary']
    for p in paths:
        b=boundaries(p)
        if cpu_words(p/'region-0-entry.cpu.json')!=b[0]['state'] or cpu_words(p/'region-0-exit.cpu.json')!=b[-1]['state']:
            raise ValueError('CPU snapshot/checkpoint disagreement')
    images=[]
    for e in menus[0][1]:
        name=e['file']
        # The same deterministic PNG writer is used in both runs. Byte equality
        # establishes pixel equality too, without another imaging dependency.
        if (paths[0]/name).read_bytes()!=(paths[1]/name).read_bytes():raise ValueError('Rendered PNG differs: '+name)
        images.append(dict(frame=e['requested_frame'],reference=identity(paths[0]/name),native=identity(paths[1]/name)))
    metrics=[read(p/'metrics.json') for p in paths]
    for field in ('frames','disc_reads','disc_sectors','disc_request_fingerprint'):
        if metrics[0][field]!=metrics[1][field]:raise ValueError('Host metric mismatch: '+field)
    result=dict(passed=True,reference=records[0]['run'],native=records[1]['run'],capture=captures[0],
        bios_services=native['bios_services'],snapshots=snapshots,matched_images=images,
        sustained_frames=goal['checkpoints']['sustained']-goal['checkpoints']['selection_changed'],game_instruction_interpreter_fallback=0)
    save(DIRECTORY/'check.json',result);print(json.dumps(result))


def cleanup_plan():
    """Retain the accepted pair and remove only superseded menu-run payloads."""
    from roots import CAPTURE
    check=read(DIRECTORY/'check.json')
    records=[read(DIRECTORY/(kind+'.json')) for kind in ('reference','native')]
    if not check['passed'] or [check[k] for k in ('reference','native')]!=[r['run'] for r in records]:
        raise ValueError('Cleanup requires the current verified result')
    kept={Path(r['path']) for r in records};files=[]
    def add(path,reason):
        if path.is_file():files.append(dict(**identity(path),bytes=path.stat().st_size,reason=reason))
    for run in read(DIRECTORY/'runs.json'):
        path=Path(run['output'])
        if not path.name.endswith('-menu-'+run['kind']) or not (path/'process-exit.json').exists():continue
        for p in Path(run['runtime']).rglob('*'):add(p,'closed menu run home')
        if path not in kept:
            for pattern in ('*.ram.bin','region-events.jsonl','*.png'):
                for p in path.glob(pattern):add(p,'superseded menu survey/frontier payload')
    for run in read(ROOT/'private/recomp/static-v1/boot/runs.json'):
        path=Path(run['output'])
        if any('-native-menu-'+kind+'-' in path.name for kind in ('pref','fp')) and (path/'process-exit.json').exists():
            for p in Path(run['runtime']).rglob('*'):add(p,'closed menu instruction fixture home')
    for name in ('explore.json','goal-plan.json','survey-plan.bin','survey-plan.json','fp-differences.json'):
        add(DIRECTORY/name,'superseded survey or maintained config copy')
    preserved=[p for directory in kept for p in directory.iterdir() if p.is_file()]
    preserved += [p for p in CAPTURE.glob('*.ram.bin')]
    preserved += [p for p in (ROOT/'private/recomp/live-v8-split').iterdir() if p.is_file()]
    preserved += [ROOT/'private/recomp/static-v1/boot/kernel.inc',ROOT/'build/flycast/Release/flycast.exe',FLASH]
    preserved += [p for p in VMU.iterdir() if 'vmu_save_' in p.name]
    number=1
    while (DIRECTORY/f'cleanup-{number}.json').exists():number+=1
    output=DIRECTORY/f'cleanup-{number}.json'
    save(output,dict(schema=1,workspace=str(ROOT),files=files,preserved_checks=[identity(p) for p in preserved],
        protected_paths=[p.relative_to(ROOT).as_posix() for p in kept]+[CAPTURE.relative_to(ROOT).as_posix(),'private/recomp/live-v8-split',VMU.relative_to(ROOT).as_posix()]))
    print(json.dumps(dict(manifest=str(output),files=len(files),bytes=sum(f['bytes'] for f in files))))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('kind',choices=('survey','reference','native','performance','check_prefix','verify','cleanup_plan'))
    p.add_argument('--frames',type=int,default=2770)
    p.add_argument('--plan',type=Path)
    p.add_argument('--directory',type=Path,help='Separate result directory for an implementation comparison; supply reference.json there before verification')
    a=p.parse_args()
    if a.directory:DIRECTORY=a.directory.resolve()
    if a.kind in ('check_prefix','verify','cleanup_plan'):
        globals()[a.kind]();raise SystemExit()
    actions=read(a.plan or GOAL)['actions']
    if a.frames<=actions[-1]['frame']: raise ValueError('Leave at least one frame for the last screenshot')
    run(a.kind,a.frames,actions)
