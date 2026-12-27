"""Capture-free menu/race-entry timing with optional audio-buffer diagnostics."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import subprocess
import driving
import driving_pacing as pacing
from roots import ROOT, read, jsonl, identity
from boot import save
import menu

DIRECTORY=ROOT/'private/recomp/static-v1/menu-transitions'
CONFIG=ROOT/'config/driving-goal.json'
WINDOWS=((2180,2400),(2400,2700),(2700,3000),(3000,3300),(3500,3960),(3960,4460))


def audio_rows(rows):
    if (not rows or rows[0].get('type')!='header' or rows[0].get('schema')!=1
        or rows[0].get('origin')!='first_video_scanout' or not rows[0].get('synchronized')
        or rows[-1].get('type')!='end'):
        raise ValueError('Incomplete or unsynchronised audio record')
    header,end=rows[0],rows[-1]
    if header.get('sample_rate')!=44100 or header.get('backend') not in ('sdl2','directsound'):
        raise ValueError('Unsupported playback diagnostic backend')
    pushes=[r for r in rows if r['type']=='push'];callbacks=[r for r in rows if r['type']=='consume']
    if (end['push_drops'] or end['callback_drops'] or len(pushes)!=end['pushes']
        or len(callbacks)!=end['callbacks'] or not pushes or not callbacks):
        raise ValueError('Missing/dropped audio events')
    for stream in (pushes,callbacks):
        if any(not math.isfinite(r['wall_seconds']) for r in stream):
            raise ValueError('Invalid audio timestamp')
        if any(a['wall_seconds']>b['wall_seconds'] for a,b in zip(stream,stream[1:])):
            raise ValueError('Unordered audio events')
    if any(not math.isfinite(r['wait_seconds']) or r['wait_seconds']<0 for r in pushes):
        raise ValueError('Invalid audio push duration')
    if any(not 0<=r['delivered']<=r['requested'] for r in callbacks):
        raise ValueError('Invalid playback count')
    return header,pushes,callbacks


def audio_window(pushes,callbacks,first,last):
    used=[r for r in callbacks if first<=r['wall_seconds']<last]
    if not used:raise ValueError('No playback callbacks in timing window')
    gaps=[dict(start=a['wall_seconds'],end=b['wall_seconds'],
        gap_ms=1000*(b['wall_seconds']-a['wall_seconds']),
        compute_gap_ms=1000*max(0,b['wall_seconds']-a['wall_seconds']-a['wait_seconds']))
        for a,b in zip(pushes,pushes[1:]) if first<=b['wall_seconds']<last]
    missing=sum(r['requested']-r['delivered'] for r in used)
    return dict(callbacks=len(used),underruns=sum(r['requested']!=r['delivered'] for r in used),
        missing_samples=missing,inserted_silence_ms=missing*1000/44100,
        worst_delivery=max(gaps,key=lambda r:r['gap_ms']) if gaps else None,
        worst_compute_gap=max(gaps,key=lambda r:r['compute_gap_ms']) if gaps else None)


def whole_boot_audio(pushes,callbacks,last):
    """Include playback before the first scanout (negative diagnostic times)."""
    first=min(pushes[0]['wall_seconds'],callbacks[0]['wall_seconds'])
    result=audio_window(pushes,callbacks,first,last)
    result.update(first_wall_seconds=first,last_wall_seconds=last,
        scope='All playback callbacks from startup through the requested endpoint; excludes shutdown tail.')
    return result


def compare_audio(reference,native,last_frame=8060):
    """Compare generated buffers; playback starvation is a separate wall-time fact."""
    left,right=[audio_rows(jsonl(p/'audio-timing.jsonl')) for p in (reference,native)]
    keys=('backend','sample_rate','buffer_frames','pcm_fingerprint')
    if any(left[0].get(k)!=right[0].get(k) for k in keys) or left[0].get('pcm_fingerprint')!='fnv1a64_stereo_u32':
        raise ValueError('Audio content/settings contract differs')
    streams=[[(r['frame'],r['samples'],r['pcm_hash']) for r in rows[1] if r['frame']<=last_frame] for rows in (left,right)]
    if streams[0]!=streams[1]:
        mismatch=next((i for i,(a,b) in enumerate(zip(*streams)) if a!=b),min(map(len,streams)))
        raise ValueError(f'Generated audio buffers differ at {mismatch}: {[s[mismatch:mismatch+1] for s in streams]}')
    return dict(passed=True,buffers=len(streams[0]),samples=sum(r[1] for r in streams[0]),last_frame=last_frame,
        reference=identity(reference/'audio-timing.jsonl'),native=identity(native/'audio-timing.jsonl'),
        limits=['Equal 64-bit diagnostic fingerprints are supporting evidence, not a cryptographic/sample-by-sample proof.',
            'This compares produced audio; wall-time shortages and physical speaker output are separate.'])


def report(path):
    meta=read(path/'run.json');clock,frames=pacing.timing_rows(jsonl(path/'frame-timing.jsonl'))
    goal=read(CONFIG);actions=[dict(a,flags=0) for a in goal['actions'] if a['frame']<=meta['frame_limit']]
    if (meta['menu_plan_sha256']!=hashlib.sha256(menu.plan_bytes(actions)).hexdigest()
        or meta['oracle_suite_sha256'] or meta['region_plan_sha256']):
        raise ValueError('Expected capture-free route without an instruction recorder')
    menu.validate_menu(jsonl(path/'menu-events.jsonl'),actions,meta['frame_limit'])
    if read(path/'process-exit.json')['exit_code']!=0:raise ValueError('Run failed')
    audio=audio_rows(jsonl(path/'audio-timing.jsonl')) if meta.get('audio_diagnostics') else None
    windows=[]
    for first,last in WINDOWS+(((4460,8060),) if meta['frame_limit']>=8060 else ()):
        interval=pacing.interval(frames,clock,first,last)
        if audio:interval['audio']=audio_window(audio[1],audio[2],frames[first]['wall_seconds'],frames[last]['wall_seconds'])
        windows.append(interval)
    result=dict(run=identity(path/'run.json'),timing=identity(path/'frame-timing.jsonl'),
        executable_sha256=meta['executable_sha256'],windows=windows,capture_free=True)
    if meta['static_mode']=='host':
        counter=read(path/'static-report.json')
        if (meta['static_policy']!='strict' or not counter['complete'] or not counter['armed']
            or counter['policy']!='strict' or counter['stop'] or counter['stale'] or counter['declined']):
            raise ValueError('Incomplete strict native run')
        result['game_instruction_interpreter_fallback']=0
    if audio:result.update(audio=identity(path/'audio-timing.jsonl'),audio_settings=audio[0])
    result['limits']=['Audio callbacks measure backend starvation, not a recording of physical speaker output.',
        'Timing/inputs and strict completion alone do not establish full state/image correctness.']
    return result


def run(kind,frames,profiled=False,diagnostics=True):
    DIRECTORY.mkdir(parents=True,exist_ok=True);goal=read(CONFIG)
    actions=[dict(a,flags=0) for a in goal['actions'] if a['frame']<=frames]
    plan=DIRECTORY/f'input-{frames}.bin';plan.write_bytes(menu.plan_bytes(actions))
    args=['pwsh','-NoProfile','-File',str(ROOT/'tools/recomp/discovery/live_run.ps1'),
        '-Label','transition-'+kind+('-profile' if profiled else ''),'-Mode','Baseline' if kind=='native' else 'Play',
        '-Frames',str(frames),'-StaticMode','host' if kind=='native' else 'off',
        '-StaticPolicy','strict' if kind=='native' else 'hybrid','-StaticFast','on' if kind=='native' else 'off',
        '-StaticStart','0xac010000','-StaticLimit',str(goal['instruction_limit']),'-MenuPlan',str(plan),
        '-VmuSeed',str(menu.VMU),'-FlashSeed',str(menu.FLASH),'-RtcSeed','0x905f0000']
    if diagnostics:args.append('-AudioDiagnostics')
    launch=subprocess.run(args,text=True,capture_output=True)
    if launch.returncode:raise RuntimeError(launch.stdout+launch.stderr)
    path=Path(json.loads(launch.stdout)['Output']);result=report(path);result['profiled']=profiled
    ledger=DIRECTORY/'runs.json';records=read(ledger) if ledger.exists() else []
    records.append(result);save(ledger,records)
    return result


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--run',type=Path);p.add_argument('--kind',choices=('native','host'),default='native')
    p.add_argument('--frames',type=int,choices=(4460,8070),default=4460)
    p.add_argument('--profiled',action='store_true');p.add_argument('--no-audio-diagnostics',action='store_true')
    p.add_argument('--output',type=Path)
    a=p.parse_args();result=report(a.run) if a.run else run(a.kind,a.frames,a.profiled,not a.no_audio_diagnostics)
    if a.output:save(a.output,result)
    print(json.dumps(result),flush=True)
