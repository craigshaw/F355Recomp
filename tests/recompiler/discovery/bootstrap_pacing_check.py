"""Repeat isolated capture-free startup checks, including pre-video audio."""
import argparse
import hashlib
import json
import subprocess
from pathlib import Path
import driving
import driving_pacing as pacing
import menu_transitions as audio
from roots import ROOT,read,identity,jsonl
from boot import save
import menu

DIRECTORY=ROOT/'private/recomp/static-v1/race-cycle'


def check(path,build_path,prefix_path,reference_path):
    prefix=read(prefix_path);build=read(build_path);reference=read(reference_path)
    if not prefix['passed'] or prefix['build']!=identity(build_path):raise ValueError('Validate this build first')
    accepted=read(ROOT/prefix['native']['path']);meta=read(path/'run.json')
    if not driving.same_host_contract(reference['host_contract'],driving.host_contract(build)):
        raise ValueError('Different independent reference host contract')
    for key in ('executable_sha256','disc_sha256','initial_vmus','flash_seed_sha256','rtc_seed',
        'mode','static_mode','static_policy','static_fast','static_start','static_limit','static_dispatch','aot_mode'):
        if meta[key]!=accepted[key]:raise ValueError('Changed prefix contract: '+key)
    actions=[dict(frame=f,buttons=0,flags=0,steering=0,throttle=0,brake=0) for f in (1,30,60,119)]
    if (meta['frame_limit']!=301 or meta['oracle_suite_sha256'] or meta['region_plan_sha256']
        or not meta['audio_diagnostics'] or meta['menu_plan_sha256']!=hashlib.sha256(menu.plan_bytes(actions)).hexdigest()):
        raise ValueError('Expected capture-free 301-scanout neutral startup with audio diagnostics')
    events=jsonl(path/'menu-events.jsonl');actual=events[-1]['frames']
    if read(path/'process-exit.json')['exit_code'] or not 301<=actual<=303:raise ValueError('Unexpected run end')
    # Before video initialization the first controller poll is at scanout 59;
    # the neutral action at scanout 1 is superseded by scanout 30, unpolled.
    if events[0]!=dict(type='header',schema=2,actions=4):raise ValueError('Unexpected input envelope')
    digital=[{k:v for k,v in r.items() if k not in menu.ANALOG} for r in events if r['type']!='input']
    digital[0]=dict(type='header',schema=1,actions=4)
    menu.validate_menu(digital,[{k:v for k,v in a.items() if k not in menu.ANALOG} for a in actions],actual)
    wanted=[dict(type='input',action_frame=a,frame=f,poll=p,buttons=0,steering=0,throttle=0,brake=0)
        for a,f,p in ((30,59,1),(60,60,2),(119,119,61))]
    if [r for r in events if r['type']=='input']!=wanted:raise ValueError('Unexpected startup controller polls')
    markers=lambda rows:[{k:v for k,v in r.items() if k not in ('flags',*menu.ANALOG)}
        for r in rows if r['type']=='action']
    prefix_reference=(ROOT/prefix['reference']['path']).parent
    if markers(events)!=markers(jsonl(prefix_reference/'menu-events.jsonl')):raise ValueError('Input markers differ')
    ref=(ROOT/reference['run']['path']).parent
    if identity(ref/'run.json')!=reference['run']:raise ValueError('Changed independent reference')
    rows=jsonl(path/'frame-timing.jsonl')
    if driving.scanout_clocks(rows,301)!=driving.scanout_clocks(jsonl(ref/'frame-timing.jsonl'),301):
        raise ValueError('Guest clocks differ')
    counter=read(path/'static-report.json')
    if (not counter['complete'] or not counter['armed'] or counter['policy']!='strict'
        or counter['stop'] or counter['stale'] or counter['declined']):raise ValueError('Native execution failed')
    settings,pushes,callbacks=audio.audio_rows(jsonl(path/'audio-timing.jsonl'))
    _,frames=pacing.timing_rows(rows);end=frames[301]['wall_seconds']
    return dict(run=identity(path/'run.json'),build=identity(build_path),prefix=identity(prefix_path),
        matched_scanout_clocks=301,game_instruction_interpreter_fallback=0,
        performance=pacing.analyse(rows,1,301),audio=audio.whole_boot_audio(pushes,callbacks,end),
        settings=settings,produced_audio=audio.compare_audio(ref,path,300),
        shortage_callbacks=[r for r in callbacks if r['wall_seconds']<end and r['delivered']!=r['requested']],
        shutdown_extra_scanouts=actual-301,
        limits=['Short startup validation only; full-cycle correctness and sustained performance remain separate.',
            'The independent reference deliberately interprets game instructions.'])


def run(directory,build,prefix,reference,repeats=2):
    directory.mkdir(parents=True,exist_ok=True)
    plan=directory/'input.bin';plan.write_bytes(menu.plan_bytes([
        dict(frame=f,buttons=0,flags=0,steering=0,throttle=0,brake=0) for f in (1,30,60,119)]))
    results=[]
    for i in range(repeats):
        args=['pwsh','-NoProfile','-File',str(ROOT/'tools/recomp/discovery/live_run.ps1'),
            '-Label',directory.name+'-'+str(i+1),'-Mode','Baseline','-Frames','301',
            '-StaticMode','host','-StaticPolicy','strict','-StaticFast','on','-StaticStart','0xac008300',
            '-StaticLimit','200000000000','-MenuPlan',str(plan),'-VmuSeed',str(menu.VMU),
            '-FlashSeed',str(menu.FLASH),'-RtcSeed','0x905f0000','-AudioDiagnostics']
        launch=json.loads(subprocess.run(args,text=True,capture_output=True,check=True).stdout)
        # Keep the completed run discoverable even when validation rejects a
        # missing audio endpoint or another external playback failure.
        ledger=directory/'runs.json';runs=read(ledger) if ledger.exists() else []
        runs.append(launch);save(ledger,runs)
        result=check(Path(launch['Output']),build,prefix,reference);results.append(result)
        save(directory/'check.json',dict(complete=len(results)==repeats,runs=results,
            whole_boot_audio_accepted=all(r['audio']['underruns']==0 for r in results)))
        print(dict(run=result['run']['path'],shortages=result['audio']['underruns'],
            speed=result['performance']['speed_ratio'],worst_second=result['performance']['rolling'][0]['worst']['speed_ratio']),flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--directory',type=Path,required=True)
    parser.add_argument('--build',type=Path,required=True)
    parser.add_argument('--prefix',type=Path,required=True)
    parser.add_argument('--reference',type=Path,default=DIRECTORY/'bootstrap-resume-correctness-20261011/reference.json')
    args=parser.parse_args();run(args.directory.resolve(),args.build.resolve(),args.prefix.resolve(),args.reference.resolve())
