"""Bounded, naturally booted driving-route probes with explicit input evidence."""
import argparse
import json
from pathlib import Path
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(ROOT/'src/recompiler/discovery'))
from roots import read,identity,jsonl,digest,CAPTURE
from boot import save
import menu
from graph_perf import interval

DIRECTORY=ROOT/'private/recomp/static-v1/driving'


def strict_start(goal):
    start=goal.get('static_start','0xac010000')
    if start not in ('0xac008300','0xac010000'):
        raise ValueError('Expected disc-bootstrap or main-executable strict entry')
    return start


def execution_scope(start):
    strict_start(dict(static_start=start))
    return dict(native_scope_start=start,pre_main_disc_bootstrap_interpreted=start=='0xac010000')

# These headers implement exclusively native execution;
# changing them cannot change the independent interpreter or hardware host.
# Keep their identities in records, but exclude them from host equivalence.
NATIVE_ONLY_HEADERS={'src/runtime/flycast/debug/f355_fast_fp.h','src/runtime/flycast/debug/f355_fast_memory.h',
    'src/runtime/flycast/debug/f355_fast_onchip.h',
    'src/runtime/flycast/debug/f355_fast_vram.h',
    'src/runtime/flycast/debug/f355_fast_poll.h',
    'src/runtime/flycast/debug/f355_static_impl.h','src/runtime/flycast/debug/f355_fast_code.h',
    'src/runtime/flycast/debug/f355_fast_impl.h'}


def same_host_contract(left,right):
    if not left or not right:return False
    def host(c):
        result=dict(c)
        result['runtime_sources']=[s for s in c['runtime_sources'] if s['file'] not in NATIVE_ONLY_HEADERS]
        return result
    return host(left)==host(right)


def host_contract(build):
    """Bind reference reuse to the exact hardware/input runtime, not AOT bytes."""
    sources=sorted((dict(file=e['file'].replace('\\','/'),sha256=e['sha256'])
        for e in build['maintained_files'] if e['file'].replace('\\','/').startswith('src/runtime/flycast/')
        or e['file'].replace('\\','/')=='tools/flycast/run.ps1'),key=lambda e:e['file'])
    required={'src/runtime/flycast/debug/f355_menu.cpp','src/runtime/flycast/debug/f355_trace.cpp','src/runtime/flycast/integration.cmake','tools/flycast/run.ps1'}
    if not required<={e['file'] for e in sources}:raise ValueError('Incomplete host/input source identity')
    return dict(integration=build['integration'],upstream=build['upstream'],
        fp_upstream=build['fp_upstream'],configuration=build['configure_arguments'],
        runtime_sources=sources)


def driving_inputs(events,first,last,continuous_throttle=True):
    """Check applied controller state over the measured window, not just intent."""
    if first>=last:raise ValueError('Empty driving window')
    inputs=[e for e in events if e['type']=='input']
    if any(a['frame']>b['frame'] for a,b in zip(inputs,inputs[1:])):
        raise ValueError('Unordered applied inputs')
    preceding=[e for e in inputs if e['frame']<=first]
    if not preceding:raise ValueError('Missing applied input at driving start')
    active=[dict(preceding[-1],frame=first)]+[e for e in inputs if first<e['frame']<last]
    segments=[]
    for i,e in enumerate(active):
        end=active[i+1]['frame'] if i+1<len(active) else last
        if continuous_throttle and e['throttle']<=0:raise ValueError('Throttle was released inside driving window')
        if end>e['frame']:segments.append(dict(first=e['frame'],last=end,steering=e['steering'],throttle=e['throttle'],brake=e['brake']))
    if not any(e['throttle']>0 for e in segments):raise ValueError('No applied throttle during driving')
    if not any(e['steering'] for e in segments):raise ValueError('No applied steering during driving')
    return segments


def scanout_clocks(rows,last):
    """Compare every requested clock; retain but exclude an explicit shutdown tail."""
    frames=rows[1:-1]
    if (not rows or rows[0].get('semantics')!='video_scanout_not_unique_images'
        or rows[-1].get('type')!='end' or rows[-1].get('frames')!=len(frames)
        or not 0<last<=len(frames)
        or [r.get('frame') for r in frames]!=list(range(1,len(frames)+1))
        or any(a['cycles']>=b['cycles'] for a,b in zip(frames,frames[1:]))):
        raise ValueError('Incomplete or unordered scanout clocks')
    return [(r['frame'],r['cycles']) for r in frames[:last]]


def run(kind,config,audio_diagnostics=False,shutdown_slack=0):
    if shutdown_slack not in (0,1,2):raise ValueError('Invalid shutdown slack')
    goal=read(config);frames=goal['frames'];actions=goal['actions']
    if kind=='survey':actions=[dict(a,flags=a['flags']&1) for a in actions]
    config_identity=identity(config)
    build=read(ROOT/'build/flycast/research-build.json')
    if digest(ROOT/'build/flycast/Release/flycast.exe')!=build['executable_sha256']:
        raise ValueError('Host build/executable identity differs')
    contract=host_contract(build)
    if not actions or not 0<actions[-1]['frame']<frames<=1000000:
        raise ValueError('Bounded run must include every action and a final release interval')
    if [(a['frame'],a['buttons']) for a in actions if a['frame'] in (1800,1808)]!=[(1800,8),(1808,0)]:
        raise ValueError('Preserve the validated intro skip')
    DIRECTORY.mkdir(parents=True,exist_ok=True)
    plan=DIRECTORY/'input-plan.bin';plan.write_bytes(menu.plan_bytes(actions))
    native=kind=='native'
    args=['pwsh','-NoProfile','-File',str(ROOT/'tools/recomp/discovery/live_run.ps1'),
        '-Label','driving-'+kind,'-Mode','Play' if kind=='survey' else 'Baseline',
        '-StaticMode','host' if native else 'off','-Frames',str(frames),
        '-MenuPlan',str(plan),'-VmuSeed',str(menu.VMU),'-FlashSeed',str(menu.FLASH),'-RtcSeed','0x905f0000']
    if native:args+=['-StaticPolicy','strict','-StaticStart',strict_start(goal),'-StaticLimit',str(goal.get('instruction_limit',20000000000)),'-StaticFast','on']
    if audio_diagnostics:args.append('-AudioDiagnostics')
    record=json.loads(subprocess.run(args,text=True,capture_output=True,check=True).stdout)
    path=Path(record['Output'])
    ledger=read(DIRECTORY/'runs.json') if (DIRECTORY/'runs.json').exists() else []
    ledger.append(dict(kind=kind,config=config_identity,actions=actions,frames=frames,**record))
    save(DIRECTORY/'runs.json',ledger)
    if record['ExitCode']!=0:raise ValueError('Host exited unsuccessfully: '+str(path))
    events=jsonl(path/'menu-events.jsonl')
    report=read(path/'static-report.json') if native else None
    actual_frames=events[-1].get('frames',0)
    completed=events[-1].get('complete') and frames<=actual_frames<=frames+shutdown_slack
    if native:
        if report['policy']!='strict' or not report['armed']:raise ValueError('Native execution did not arm')
        completed=completed and report['complete'] and not report['stop'] and not report['stale'] and not report['declined']
    if completed:menu.validate_menu(events,actions,actual_frames,max_capture_lag=2)
    result=dict(kind=kind,path=str(path),run=identity(path/'run.json'),config=config_identity,host_contract=contract,
        complete=bool(completed),counters=report,metrics=read(path/'metrics.json'),
        requested_frames=frames,shutdown_slack=shutdown_slack,shutdown_extra_scanouts=max(0,actual_frames-frames),
        actions=[e for e in events if e['type'] in ('action','input')],
        images=[e for e in events if e['type']=='image'],
        limits=['Survey uses the host dynarec for route discovery; it is not a native correctness oracle.',
                'A completed input script alone does not establish race entry or driving duration.',
                'Interpreter reference runs execute game instructions deliberately; native zero fallback is scoped to the configured strict entry.'])
    if native:result.update(execution_scope(strict_start(goal)))
    save(DIRECTORY/(kind+'.json'),result)
    if native and report['stop']:save(DIRECTORY/'frontier.json',result)
    print(json.dumps(dict(path=str(path),complete=result['complete'],stop=report['stop'] if report else None,images=result['images'])),flush=True)
    return result


def compare(prefix=False):
    records=[read(DIRECTORY/(kind+'.json')) for kind in ('reference','native')]
    if not records[0]['complete'] or (not prefix and not records[1]['complete']) or records[0]['config']!=records[1]['config']:
        raise ValueError('Different or incomplete checkpoint workloads')
    paths=[Path(r['path']) for r in records]
    for r,path in zip(records,paths):
        if identity(path/'run.json')!=r['run']:raise ValueError('Changed run identity')
    meta=[read(p/'run.json') for p in paths]
    if meta[0]['mode']!='Baseline' or meta[0]['static_mode']!='off' or meta[0]['aot_mode']!='off':
        raise ValueError('Reference must independently interpret game instructions')
    if meta[1]['static_policy']!='strict' or meta[1]['static_mode']!='host' or meta[1]['aot_mode']!='off':
        raise ValueError('Native execution policy differs')
    if meta[1]['static_start']!=strict_start(read(ROOT/records[1]['config']['path'])):
        raise ValueError('Native strict entry differs from the configured scope')
    if meta[0]['executable_sha256']!=meta[1]['executable_sha256']:
        if not same_host_contract(records[0].get('host_contract'),records[1].get('host_contract')):
            raise ValueError('Reference hardware/input runtime differs')
    for key in ('disc_sha256','flash_seed_sha256','rtc_seed','initial_vmus','menu_plan_sha256','frame_limit'):
        if meta[0][key]!=meta[1][key]:raise ValueError('Mismatched input: '+key)
    events=[jsonl(p/'menu-events.jsonl') for p in paths]
    markers=[[e for e in rows if e['type'] in ('action','input')] for rows in events]
    expected=markers[0][:len(markers[1])] if prefix else markers[0]
    if expected!=markers[1]:raise ValueError('CPU/cycle/controller markers differ')
    checkpoints=[]
    for e in events[1]:
        if e['type']!='action' or not e['flags']&2:continue
        stem='menu-'+str(e['frame'])
        for suffix in ('.cpu.json','.ram.bin'):
            files=[p/(stem+suffix) for p in paths]
            if suffix=='.cpu.json':equal=read(files[0])==read(files[1])
            else:equal=digest(files[0])==digest(files[1])
            if not equal:raise ValueError('CPU/RAM/hardware differs: '+stem+suffix)
            checkpoints.append([identity(f) for f in files])
    if not checkpoints:raise ValueError('No synchronous state checkpoints')
    images=[]
    wanted=[e['frame'] for e in events[1] if e['type']=='action' and e['flags']&1]
    observed=[e for e in events[1] if e['type']=='image']
    if [e['requested_frame'] for e in observed]!=wanted or any(not e['ok'] for e in observed):
        raise ValueError('Missing native image checkpoint')
    for e in events[1]:
        if e['type']=='image':
            files=[p/e['file'] for p in paths]
            if digest(files[0])!=digest(files[1]):raise ValueError('Rendered image differs: '+e['file'])
            images.append([identity(f) for f in files])
    compared_frames=events[1][-1]['frames'] if prefix else meta[1]['frame_limit']
    clocks=[scanout_clocks(jsonl(p/'frame-timing.jsonl'),compared_frames) for p in paths]
    if clocks[0]!=clocks[1]:raise ValueError('Guest scanout clocks differ')
    result=dict(passed=True,reference=records[0]['run'],native=records[1]['run'],config=records[0]['config'],
        frames=compared_frames,matched_scanout_clocks=compared_frames,
        shutdown_slack=max(r.get('shutdown_slack',0) for r in records),
        shutdown_extra_scanouts={r['kind']:r.get('shutdown_extra_scanouts',0) for r in records},
        prefix_only=prefix,matched_markers=len(markers[1]),checkpoints=checkpoints,images=images,
        native_instructions=records[1]['counters']['native'],bios_services=records[1]['counters']['bios_services'],
        game_instruction_interpreter_fallback=0,
        **execution_scope(meta[1]['static_start']),
        limits=['Natural boot and synchronous full CPU/RAM/hardware checkpoints; no snapshot resume.',
                'The reference deliberately interprets game instructions. Native zero fallback applies from native_scope_start; earlier disc-bootstrap interpretation is reported separately.',
                'Fast execution has no ordered per-instruction digest. This validates only the recorded bounded prefix.'])
    save(DIRECTORY/('prefix-check.json' if prefix else 'checkpoint-check.json'),result)
    print(json.dumps({k:v for k,v in result.items() if k not in ('checkpoints','images','limits')}),flush=True)


def check_driving(config):
    goal=read(config);check=read(DIRECTORY/'checkpoint-check.json');record=read(DIRECTORY/'native.json')
    if not check['passed'] or check['config']!=identity(config) or check['native']!=record['run'] or not record['complete']:
        raise ValueError('Verify the full current driving workload first')
    first,last=goal['driving_window']
    if not 0<first<last<goal['frames']:raise ValueError('Driving window outside bounded run')
    path=Path(record['path']);events=jsonl(path/'menu-events.jsonl')
    segments=driving_inputs(events,first,last)
    timing=interval(path,first,last)
    if timing['emulated_seconds']<60:raise ValueError('Less than 60 emulated seconds of driving')
    frames={e['frame'] for e in events if e['type']=='action' and e['flags']==3}
    if not {first,last}<=frames:raise ValueError('Missing driving endpoint CPU/RAM/image checkpoints')
    result=dict(passed=True,comparison=identity(DIRECTORY/'checkpoint-check.json'),native=record['run'],
        timing=timing,applied_input_segments=segments,
        limits=['Requires visual review of the matched race images to establish actual race entry and movement.',
                'Normal audio/video pacing remains enabled; this is delivered speed, not uncapped headroom.',
                'Timing measures emulated hardware cycles, not unique rendered images.'])
    save(DIRECTORY/'driving-check.json',result)
    print(json.dumps(result),flush=True)


def cleanup_plan():
    check=read(DIRECTORY/'checkpoint-check.json')
    if not check['passed']:raise ValueError('Cleanup requires a verified pair')
    kept=set()
    for kind in ('reference','native'):
        run=ROOT/check[kind]['path']
        if identity(run)!=check[kind]:raise ValueError('Verified run identity changed')
        kept.add(run.parent)
        # Preserve the latest frontier/reference while longer validation is in
        # progress, even when it has not replaced the accepted checkpoint pair.
        latest=DIRECTORY/(kind+'.json')
        if latest.exists():kept.add(Path(read(latest)['path']))
    if (DIRECTORY/'survey.json').exists():kept.add(Path(read(DIRECTORY/'survey.json')['path']))
    files=[]
    def add(p,reason):
        if p.is_file():files.append(dict(**identity(p),bytes=p.stat().st_size,reason=reason))
    for run in read(DIRECTORY/'runs.json'):
        path=Path(run['Output']);runtime=Path(run['Runtime'])
        if not path.name.endswith('-driving-'+run['kind']) or not (path/'process-exit.json').exists():continue
        if runtime.parent!=ROOT/'private/flycast' or runtime.name!=path.name:raise ValueError('Unexpected run home')
        for p in runtime.rglob('*'):add(p,'closed driving probe home')
        if path not in kept:
            for pattern in ('*.png','*.ram.bin'):
                for p in path.glob(pattern):add(p,'superseded driving probe payload')
    graph_check=read(ROOT/'private/recomp/static-v1/graph/control-check.json')
    if graph_check['passed']:
        checks=[graph_check['reference'],*graph_check['native'].values(),graph_check['self_modification']]
        for check_run in checks:
            path=Path(check_run['metadata']['output']);runtime=Path(check_run['metadata']['runtime'])
            if identity(path/'run.json')!=check_run['run'] or not (path/'process-exit.json').exists():
                raise ValueError('Focused graph check identity/closure differs')
            if runtime.parent!=ROOT/'private/flycast' or runtime.name!=path.name or '-native-graph-' not in path.name:
                raise ValueError('Unexpected focused-test home')
            for p in runtime.rglob('*'):add(p,'closed focused graph check home')
            kept.add(path)
    preserved=[p for path in kept for p in path.iterdir() if p.is_file()]
    preserved += list(CAPTURE.glob('*.ram.bin'))
    preserved += [p for p in (ROOT/'private/recomp/live-v8-split').iterdir() if p.is_file()]
    preserved += [ROOT/'build/flycast/Release/flycast.exe',menu.FLASH]
    generated=ROOT/'private/recomp/static-v1/feasibility/generated'
    preserved += [ROOT/item['path'] for item in read(generated/'sources.json')['files']]
    number=1
    while (DIRECTORY/f'cleanup-{number}.json').exists():number+=1
    output=DIRECTORY/f'cleanup-{number}.json'
    save(output,dict(schema=1,workspace=str(ROOT),files=files,preserved_checks=[identity(p) for p in preserved],
        protected_paths=[p.relative_to(ROOT).as_posix() for p in kept]+[CAPTURE.relative_to(ROOT).as_posix(),'private/recomp/live-v8-split',menu.VMU.relative_to(ROOT).as_posix()]))
    print(json.dumps(dict(manifest=str(output),files=len(files),bytes=sum(f['bytes'] for f in files))),flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('kind',choices=('survey','reference','native','compare','compare_prefix','check_driving','cleanup_plan'))
    parser.add_argument('--plan',type=Path)
    parser.add_argument('--directory',type=Path,default=DIRECTORY,
        help='Separate experiment ledger and comparison records; preserve accepted baselines')
    parser.add_argument('--audio-diagnostics',action='store_true')
    parser.add_argument('--shutdown-slack',type=int,choices=(0,1,2),default=0,
        help='Allow up to two explicitly reported scanouts while UI shutdown is serviced after the requested boundary')
    args=parser.parse_args()
    DIRECTORY=args.directory.resolve()
    if args.kind=='compare_prefix':compare(prefix=True)
    elif args.kind in ('compare','cleanup_plan'):globals()[args.kind]()
    elif args.plan:
        if args.kind=='check_driving':check_driving(args.plan.resolve())
        else:run(args.kind,args.plan.resolve(),audio_diagnostics=args.audio_diagnostics,shutdown_slack=args.shutdown_slack)
    else:parser.error('--plan is required for execution')
