"""Measure sustained scanout speed; keep capture-free pacing tied to correctness."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import subprocess
import driving
from roots import ROOT,read,jsonl,identity,digest
from boot import save
import menu

DIRECTORY=ROOT/'private/recomp/static-v1/driving-parity'
CONFIG=ROOT/'config/driving-goal.json'
PHASES=(3460,4460,5260,6060,6860,7660,8060)


def timing_rows(rows):
    if (not rows or rows[0].get('semantics')!='video_scanout_not_unique_images'
        or rows[-1].get('type')!='end'):
        raise ValueError('Incomplete or unsupported timing')
    clock=rows[0]['clock_hz'];frames=rows[1:-1]
    if clock<=0 or not frames or rows[-1]['frames']!=len(frames):raise ValueError('Invalid timing length/clock')
    for i,row in enumerate(frames,1):
        if row.get('frame')!=i or not math.isfinite(row['wall_seconds']):raise ValueError('Missing or invalid scanout')
    if any(b['cycles']<=a['cycles'] or b['wall_seconds']<=a['wall_seconds'] for a,b in zip(frames,frames[1:])):
        raise ValueError('Nonmonotonic timing')
    return clock,{r['frame']:r for r in frames}


def interval(frames,clock,first,last):
    if first>=last or first not in frames or last not in frames:raise ValueError('Invalid timing interval')
    a,b=frames[first],frames[last]
    guest=(b['cycles']-a['cycles'])/clock;wall=b['wall_seconds']-a['wall_seconds']
    return dict(first_frame=first,last_frame=last,emulated_seconds=guest,wall_seconds=wall,speed_ratio=guest/wall)


def analyse(rows,first,last,windows=(60,300)):
    clock,frames=timing_rows(rows)
    result=interval(frames,clock,first,last)
    durations=sorted((frames[i+1]['wall_seconds']-frames[i]['wall_seconds'])*1000 for i in range(first,last))
    result['scanout_wall_ms']={name:durations[math.ceil(len(durations)*p)-1]
        for name,p in [('p50',.5),('p95',.95),('p99',.99),('max',1)]}
    result['rolling']=[]
    for count in windows:
        if count<1 or count>last-first:raise ValueError('Invalid rolling window')
        samples=[interval(frames,clock,i,i+count) for i in range(first,last-count+1)]
        result['rolling'].append(dict(scanouts=count,windows=len(samples),
            worst=min(samples,key=lambda s:s['speed_ratio'])))
    return result


def report(path):
    rows=jsonl(path/'frame-timing.jsonl');meta=read(path/'run.json')
    goal=read(CONFIG)
    phases=goal.get('pacing_phases',PHASES)
    if (len(phases)<2 or any(type(f) is not int for f in phases)
        or list(phases)!=sorted(set(phases))
        or not 0<phases[0]<phases[-1]<goal['frames']):
        raise ValueError('Invalid pacing phase boundaries')
    result=dict(run=identity(path/'run.json'),timing=identity(path/'frame-timing.jsonl'),
        executable_sha256=meta['executable_sha256'],driving=analyse(rows,*goal['driving_window']),
        whole_run=analyse(rows,1,rows[-1]['frames'],windows=tuple(w for w in (60,300) if w<rows[-1]['frames'])),
        phases=[analyse(rows,a,b,windows=tuple(w for w in (60,300) if w<=b-a)) for a,b in zip(phases,phases[1:])],
        limits=['Raw video scanout timing, not unique image or display presentation cadence.',
                'All pauses are included; capture-free runs are identified separately.'])
    return result


def validate(path,correctness,profiled=None,allow_throttle_release=False):
    proof=read(correctness);native=Path(ROOT/proof['native']['path']).parent
    if (not proof.get('passed') or proof.get('prefix_only',True) or
        proof.get('game_instruction_interpreter_fallback')!=0 or proof['config']!=identity(CONFIG)):
        raise ValueError('Full independent driving comparison required')
    for item in [proof['native'],proof['reference'],*sum(proof['checkpoints'],[]),*sum(proof['images'],[])]:
        if identity(ROOT/item['path'])!=item:raise ValueError('Changed correctness evidence')
    meta=read(path/'run.json');accepted=read(native/'run.json');goal=read(CONFIG)
    for key in ('executable_sha256','disc_sha256','initial_vmus','flash_seed_sha256','rtc_seed','frame_limit',
        'mode','static_mode','static_policy','static_fast','static_start','static_limit','static_dispatch','aot_mode'):
        if meta[key]!=accepted[key]:raise ValueError('Pacing run differs from validated configuration: '+key)
    if meta['region_plan_sha256'] or meta['oracle_suite_sha256']:raise ValueError('Diagnostic recorder enabled')
    actions=[dict(a,flags=0) for a in goal['actions']]
    if meta['menu_plan_sha256']!=hashlib.sha256(menu.plan_bytes(actions)).hexdigest():
        raise ValueError('Expected identical inputs with snapshot flags cleared')
    events=jsonl(path/'menu-events.jsonl');actual_frames=events[-1].get('frames',0)
    slack=proof.get('shutdown_slack',0)
    if slack not in (0,1,2) or not goal['frames']<=actual_frames<=goal['frames']+slack:
        raise ValueError('Run ended outside its validated shutdown boundary')
    menu.validate_menu(events,actions,actual_frames)
    def markers(events):return [{k:v for k,v in e.items() if k!='flags'} for e in events if e['type'] in ('action','input')]
    if markers(events)!=markers(jsonl(native/'menu-events.jsonl')):raise ValueError('Input PC/cycle/poll markers differ')
    counter=read(path/'static-report.json')
    if (not counter['complete'] or not counter['armed'] or counter['policy']!='strict' or counter['stop']
        or counter['stale'] or counter['declined']):raise ValueError('Incomplete strict native run')
    # Shutdown is requested at the last scanout and serviced by the main loop;
    # final instruction totals can include a small variable tail. Compare the
    # synchronous scanout clocks and input markers instead of that tail.
    clocks=lambda p:driving.scanout_clocks(jsonl(p/'frame-timing.jsonl'),goal['frames'])
    if clocks(path)!=clocks(native):raise ValueError('Guest scanout clocks differ')
    driving.driving_inputs(events,*goal['driving_window'],continuous_throttle=not allow_throttle_release)
    result=report(path)
    reference_timing=report(native)['driving']['emulated_seconds']
    if result['driving']['emulated_seconds']!=reference_timing:raise ValueError('Guest duration differs')
    result.update(passed=True,capture_free=True,profiled=profiled,correctness=identity(correctness),
        matched_scanout_clocks=goal['frames'],shutdown_extra_scanouts=actual_frames-goal['frames'],
        continuous_throttle_required=not allow_throttle_release,
        matched_input_markers=len(markers(events)),game_instruction_interpreter_fallback=0,
        **driving.execution_scope(meta['static_start']),
        final_counters={key:counter[key] for key in ('native','slots','reads','writes','bios_services')})
    result['limits']+=['This run checks inputs, native completion and timing; full CPU/RAM/hardware/images belong to the linked correctness run.']
    return result


def run(correctness,profiled=False,audio_diagnostics=False,allow_throttle_release=False):
    proof=read(correctness);native=read(ROOT/proof['native']['path'])
    if digest(ROOT/'build/flycast/Release/flycast.exe')!=native['executable_sha256']:
        raise ValueError('Validate the current executable before measuring pacing')
    goal=read(CONFIG);DIRECTORY.mkdir(parents=True,exist_ok=True)
    # Subsequent full runs replace checkpoint-check.json. Keep this small proof
    # stable so each pacing measurement remains tied to its validated build.
    bound=DIRECTORY/('correctness-'+Path(proof['native']['path']).parent.name+'.json')
    save(bound,proof)
    plan=DIRECTORY/'pacing-plan.bin';plan.write_bytes(menu.plan_bytes([dict(a,flags=0) for a in goal['actions']]))
    args=['pwsh','-NoProfile','-File',str(ROOT/'tools/recomp/discovery/live_run.ps1'),
        '-Label','driving-pacing-profile' if profiled else 'driving-pacing','-Mode','Baseline','-Frames',str(goal['frames']),
        '-StaticMode','host','-StaticPolicy','strict','-StaticFast','on','-StaticStart',native['static_start'],
        '-StaticLimit',str(goal['instruction_limit']),'-MenuPlan',str(plan),
        '-VmuSeed',str(menu.VMU),'-FlashSeed',str(menu.FLASH),'-RtcSeed','0x905f0000']
    if audio_diagnostics:args.append('-AudioDiagnostics')
    launch=json.loads(subprocess.run(args,text=True,capture_output=True,check=True).stdout)
    if launch['ExitCode']!=0:raise ValueError('Pacing run failed: '+str(launch))
    result=validate(Path(launch['Output']),bound,profiled=profiled,allow_throttle_release=allow_throttle_release)
    record=DIRECTORY/'pacing.json';records=read(record) if record.exists() else []
    records.append(result);save(record,records)
    return result


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run',type=Path,help='Analyse an existing completed run')
    parser.add_argument('--correctness',type=Path,help='Full checkpoint-check.json; required to launch or validate capture-free pacing')
    parser.add_argument('--output',type=Path)
    parser.add_argument('--directory',type=Path,default=DIRECTORY,help='Directory for this experiment\'s pacing ledger and bound correctness proof')
    parser.add_argument('--plan',type=Path,default=CONFIG,help='Validated route, with optional pacing_phases scanout boundaries')
    parser.add_argument('--audio-diagnostics',action='store_true')
    parser.add_argument('--allow-throttle-release',action='store_true',help='Recorded driving may coast/brake; still require applied throttle and steering within its verified driving window')
    parser.add_argument('--phases',type=int,nargs='+',help='Override default analysis boundaries when the route has no pacing_phases; does not change replay inputs')
    parser.add_argument('--profiled',action='store_true',default=None,help='Mark a diagnostic run for attachment of the separate sampler')
    a=parser.parse_args();DIRECTORY=a.directory.resolve();CONFIG=a.plan.resolve()
    if a.phases is not None:PHASES=a.phases
    if a.run:result=validate(a.run,a.correctness,profiled=a.profiled,allow_throttle_release=a.allow_throttle_release) if a.correctness else report(a.run)
    elif a.correctness:result=run(a.correctness,profiled=bool(a.profiled),audio_diagnostics=a.audio_diagnostics,allow_throttle_release=a.allow_throttle_release)
    else:parser.error('--run or --correctness required')
    if a.output:save(a.output,result)
    print(json.dumps(result),flush=True)
