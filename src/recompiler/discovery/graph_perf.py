"""Matched CFG timing in emulated seconds, independent of menu image cadence."""
import argparse
import json
import statistics
from pathlib import Path
from roots import ROOT, read, jsonl, identity
from boot import run
from live_check import save
from connected import plan_bytes

DIRECTORY=ROOT/'private/recomp/static-v1/graph'


def interval(path,first,last):
    rows=jsonl(path/'frame-timing.jsonl')
    if rows[0].get('semantics')!='video_scanout_not_unique_images' or rows[-1].get('type')!='end':
        raise ValueError('Incomplete or unsupported frame timing')
    frames={r['frame']:r for r in rows if 'frame' in r}
    if first>=last or any(f not in frames for f in range(first,last+1)):
        raise ValueError('Missing timing interval')
    a,b=frames[first],frames[last]
    seconds=(b['cycles']-a['cycles'])/rows[0]['clock_hz']
    wall=b['wall_seconds']-a['wall_seconds']
    if seconds<=0 or wall<=0:raise ValueError('Nonpositive timing interval')
    return dict(first_frame=first,last_frame=last,emulated_seconds=seconds,wall_seconds=wall,
        speed_ratio=seconds/wall,scanouts_per_emulated_second=(last-first)/seconds,
        scanouts_per_wall_second=(last-first)/wall,real_time_speedup_needed=wall/seconds)


def benchmark(frames):
    plan=DIRECTORY/'benchmark-region.bin'
    plan.write_bytes(plan_bytes(dict(schema=3,regions=[dict(entry=0xac010000,exit=0,
        max_fetches=20000000000,blocks=[[0xac010000,0xac010002],[0x0c020734,0x0c020736]],
        rtc_seed=0x905f0000,exit_frame=frames-1)])))
    reference=read(ROOT/'private/recomp/static-v1/menu/reference.json')
    kinds=('fetch','boundary','disturbance','frame_boundary')
    expected_events=[e for e in jsonl(Path(reference['path'])/'region-events.jsonl') if e['type'] in kinds]
    records=[];expected=None
    for index,dispatch in enumerate(('instruction','graph','graph','instruction')):
        path=run('graph-benchmark-'+str(index),strict=True,start='0xac010000',limit=20000000000,
            frames=frames,flash_seed=ROOT/'private/recomp/static-v1/main-loop/console-flash.bin',
            rtc_seed='0x905f0000',dispatch=dispatch,
            region=True,region_path=plan,
            vmu_seed=ROOT/'private/flycast/20261002T132501719Z-play-controller-prerun/data')
        report=read(path/'static-report.json');metrics=read(path/'metrics.json')
        timing=interval(path,50,frames-1)
        events=[e for e in jsonl(path/'region-events.jsonl') if e['type'] in kinds]
        if events!=expected_events[:len(events)]:raise ValueError('Benchmark differs from independent CPU/fetch/event prefix')
        workload=({k:report[k] for k in ('native','slots','reads','writes','bios_services')},
            {k:metrics[k] for k in ('frames','disc_reads','disc_sectors','disc_request_fingerprint')},timing['emulated_seconds'])
        if expected is None:expected=workload
        elif expected!=workload:raise ValueError('Benchmark workloads differ')
        if report['stale'] or report['declined']:raise ValueError('Incomplete native benchmark')
        record=dict(run=identity(path/'run.json'),path=str(path),dispatch=dispatch,timing=timing,
            counters={k:report[k] for k in ('native','calls','instruction_dispatches','direct_links')},metrics=metrics,
            matched_reference=reference['run'],matched_events=len(events),
            capture=identity(path/'region-events.jsonl'))
        records.append(record)
        save(DIRECTORY/'benchmark.json',dict(complete=False,runs=records))
        print(json.dumps(record),flush=True)
    times={mode:statistics.median(r['timing']['wall_seconds'] for r in records if r['dispatch']==mode)
        for mode in ('instruction','graph')}
    result=dict(complete=True,runs=records,median_seconds=times,speedup=times['instruction']/times['graph'],
        limits=['Same executable, CFG partition and lookup; toggles direct links only.',
                'Short startup workload with compact correctness capture; menu timing requires the full menu run.',
                'CPU/fetch/event prefix matches the retained interpreter; complete RAM/images are checked by the menu milestone.'])
    save(DIRECTORY/'benchmark.json',result)
    print(json.dumps(dict(complete=True,median_seconds=times,speedup=result['speedup'])),flush=True)


def menu_performance(run_new=True):
    """Measure a naturally booted menu without per-fetch correctness recording."""
    import menu
    menu.DIRECTORY=DIRECTORY/'menu'
    correctness=read(menu.DIRECTORY/'check.json')
    if not correctness['passed']:raise ValueError('Validate the complete graph menu first')
    goal=read(menu.GOAL)
    # Keep the same buttons and pixel checkpoints, without duplicate RAM dumps.
    actions=[dict(a,flags=a['flags']&1) for a in goal['actions']]
    if run_new:menu.run('performance',goal['frames'],actions)
    record=read(menu.DIRECTORY/'performance.json');path=Path(record['path'])
    if record['run']!=identity(path/'run.json'):raise ValueError('Changed performance run identity')
    reference=Path(read(menu.DIRECTORY/'reference.json')['path'])
    report=read(path/'static-report.json');meta=read(path/'run.json')
    native_record=read(menu.DIRECTORY/'native.json')
    native_identity=identity(Path(native_record['path'])/'run.json')
    if correctness['native']!=native_record['run'] or native_identity!=native_record['run']:
        raise ValueError('Changed accepted native run identity')
    native_meta=read(Path(native_record['path'])/'run.json')
    if meta['executable_sha256']!=native_meta['executable_sha256']:
        raise ValueError('Performance executable differs from the validated native run')
    if not record['complete'] or report['policy']!='strict' or report['stale'] or report['declined'] or meta['aot_mode']!='off':
        raise ValueError('Performance run did not stay entirely native')
    if meta['region_plan_sha256'] or (path/'region-events.jsonl').exists():
        raise ValueError('Per-fetch recorder was enabled')
    for field in ('initial_vmus','flash_seed_sha256','rtc_seed','disc_sha256'):
        if meta[field]!=native_meta[field]:raise ValueError('Performance hardware input differs: '+field)
    markers,images,_=menu.validate_menu(jsonl(path/'menu-events.jsonl'),actions,goal['frames'])
    old_markers=[e for e in jsonl(reference/'menu-events.jsonl') if e['type']=='action']
    without_flags=lambda rows:[{k:v for k,v in e.items() if k!='flags'} for e in rows]
    if without_flags(markers)!=without_flags(old_markers):
        raise ValueError('Input PC/cycle/poll markers differ from the recorded reference')
    for e in images:
        name=e['file']
        if (path/name).read_bytes()!=(reference/name).read_bytes():
            raise ValueError('Performance run rendered checkpoint differs: '+name)
    result=dict(passed=True,run=record['run'],correctness=identity(menu.DIRECTORY/'check.json'),
        menu=interval(path,goal['checkpoints']['selection_changed'],goal['checkpoints']['sustained']),
        native_instructions=report['native'],game_instruction_interpreter_fallback=0,
        matched_input_markers=len(markers),
        metrics=read(path/'metrics.json'),matched_images=[identity(path/e['file']) for e in images],
        limits=['Same natural boot and controller script, with per-fetch recording disabled.',
                'Instruction-byte guards, exact host timing, native counters and FP adapter remain enabled.',
                'Pixels and strict native completion are checked here; CPU/RAM equivalence belongs to the separate recorded run.',
                'One sustained-menu sample, not a gameplay or final shipping-performance claim.'])
    save(DIRECTORY/'menu-performance.json',result)
    print(json.dumps(result),flush=True)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--run',type=Path)
    p.add_argument('--first',type=int,default=2460)
    p.add_argument('--last',type=int,default=2760)
    p.add_argument('--frames',type=int,default=120)
    p.add_argument('--menu',action='store_true',help='After full correctness validation, measure the naturally booted menu without the fetch recorder')
    p.add_argument('--check-menu',action='store_true',help='Revalidate an existing recorder-free result without another boot')
    a=p.parse_args()
    if a.menu or a.check_menu:menu_performance(not a.check_menu)
    elif a.run:print(json.dumps(interval(a.run,a.first,a.last)))
    else:benchmark(a.frames)
