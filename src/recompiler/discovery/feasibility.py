"""Reproduce natural boot/menu A/B measurements and snapshot equivalence."""
import argparse
import json
import subprocess
from pathlib import Path
from roots import ROOT,read,identity,jsonl,digest
from live_check import save
from graph_perf import interval
import menu

DIRECTORY=ROOT/'private/recomp/static-v1/feasibility'


def verify(kind,path):
    goal=read(menu.GOAL);reference=Path(read(ROOT/'private/recomp/static-v1/menu/reference.json')['path'])
    report=read(path/'static-report.json');meta=read(path/'run.json')
    markers,images,end=menu.validate_menu(jsonl(path/'menu-events.jsonl'),goal['actions'],goal['frames']-(kind=='recorded'),max_capture_lag=1)
    expected=[e for e in jsonl(reference/'menu-events.jsonl') if e['type']=='action']
    if markers!=expected:raise ValueError('Input PC/cycle/poll markers differ')
    retained_meta=read(reference/'run.json')
    for key in ('flash_seed_sha256','rtc_seed','initial_vmus','disc_sha256'):
        if meta[key]!=retained_meta[key]:raise ValueError('Hardware input differs: '+key)
    if meta['aot_mode']!='off' or report['policy']!='strict' or not report['complete'] or not report['armed'] or report['stop'] or report['stale'] or report['declined']:
        raise ValueError('Incomplete native execution')
    if report.get('fast_enabled',False)!=(kind=='fast'):raise ValueError('Wrong fast-block policy')
    if kind=='fast' and not report['fast_instructions']:raise ValueError('Fast blocks not executed')
    checks=[]
    for frame in goal['checkpoints'].values():
        for suffix in ('.png','.cpu.json','.ram.bin'):
            name='menu-'+str(frame)+suffix
            if suffix=='.cpu.json':equal=read(path/name)==read(reference/name)
            else:equal=digest(path/name)==digest(reference/name)
            if not equal:raise ValueError('Checkpoint differs: '+name)
            checks.append(identity(path/name))
    result=dict(passed=True,kind=kind,path=str(path),run=identity(path/'run.json'),
        reference=identity(reference/'run.json'),checkpoints=checks,input_markers=len(markers),
        image_readback=[dict(requested_frame=e['requested_frame'],callback_frame=e['captured_frame'],lag=e['captured_frame']-e['requested_frame']) for e in images],
        timing=interval(path,goal['checkpoints']['selection_changed'],goal['checkpoints']['sustained']),
        metrics=read(path/'metrics.json'),counters=report,
        limits=['Natural boot from observed entry; no snapshot load. Zero game-instruction interpreter fallback.',
            'All 69 CPU words, RAM, saved hardware and images compared at four menu checkpoints, plus ten exact input markers.',
            'CPU/RAM snapshots occur at exact requested frames. Asynchronous UI readback may start one scanout later; PNG bytes must still match the reference exactly.',
            'Fast mode has no per-fetch digest. Focused differential block tests cover finer execution boundaries.',
            'Normal Flycast audio/video pacing remains enabled; this measures delivered speed, not uncapped throughput or available headroom.',
            'Video scanouts measure guest time; distinct rendered-image cadence and gameplay speed are not established.'])
    if kind=='recorded':
        actual=jsonl(path/'region-events.jsonl');expected=jsonl(reference/'region-events.jsonl')
        result['recorded_execution']=menu.validate_capture(actual,goal['frames']-1)
        kinds={'fetch','boundary','disturbance','frame_boundary','fetch_digest','region_end','frame_exit'}
        if [e for e in actual if e['type'] in kinds]!=[e for e in expected if e['type'] in kinds]:
            raise ValueError('Recorded CPU/fetch/interrupt sequence differs')
        for stem in ('region-0-entry','region-0-exit'):
            for suffix in ('.cpu.json','.ram.bin'):
                name=stem+suffix
                if digest(path/name)!=digest(reference/name):raise ValueError('Recorded endpoint differs: '+name)
                checks.append(identity(path/name))
        result['ordered_execution_match']=True
    save(DIRECTORY/('menu-'+kind+'.json'),result)
    print(json.dumps({k:result[k] for k in ('passed','kind','path','timing')}),flush=True)
    return result


def run(kind):
    goal=read(menu.GOAL);plan=DIRECTORY/'menu-plan.bin';plan.write_bytes(menu.plan_bytes(goal['actions']))
    args=['pwsh','-NoProfile','-File',str(ROOT/'tools/recomp/discovery/live_run.ps1'),
        '-Label','feasibility-'+kind,'-Mode','Baseline','-StaticMode','host','-StaticPolicy','strict',
        '-StaticStart','0xac010000','-StaticLimit','20000000000','-Frames',str(goal['frames']),
        '-MenuPlan',str(plan),'-VmuSeed',str(menu.VMU),'-FlashSeed',str(menu.FLASH),'-RtcSeed','0x905f0000',
        '-StaticFast','on' if kind=='fast' else 'off']
    if kind=='recorded':args+=['-RegionPlan',str(ROOT/'private/recomp/static-v1/graph/menu/region.bin')]
    execution=subprocess.run(args,text=True,capture_output=True,check=True)
    record=json.loads(execution.stdout);path=Path(record['Output'])
    ledger=read(DIRECTORY/'runs.json') if (DIRECTORY/'runs.json').exists() else []
    ledger.append(dict(kind=kind,**record));save(DIRECTORY/'runs.json',ledger)
    if record['ExitCode']!=0:raise ValueError('Nonzero process exit: '+str(path))
    verify(kind,path)


def compare():
    guarded=read(DIRECTORY/'menu-guarded.json');fast=read(DIRECTORY/'menu-fast.json')
    if not guarded['passed'] or not fast['passed']:raise ValueError('Unverified run')
    a,b=[read(Path(r['path'])/'run.json') for r in (guarded,fast)]
    if a['executable_sha256']!=b['executable_sha256']:raise ValueError('A/B executable differs')
    for key in ('disc_sha256','flash_seed_sha256','rtc_seed','initial_vmus','menu_plan_sha256'):
        if a[key]!=b[key]:raise ValueError('A/B input differs: '+key)
    result=dict(passed=True,guarded=identity(DIRECTORY/'menu-guarded.json'),fast=identity(DIRECTORY/'menu-fast.json'),
        speedup=guarded['timing']['wall_seconds']/fast['timing']['wall_seconds'],
        fast_fraction=fast['counters']['fast_instructions']/fast['counters']['native'],
        steady_menu=fast['timing'])
    save(DIRECTORY/'comparison.json',result);print(json.dumps(result),flush=True)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--menu',choices=['guarded','fast','recorded']);p.add_argument('--path',type=Path);p.add_argument('--compare',action='store_true')
    a=p.parse_args()
    if a.compare:compare()
    elif a.path:verify(a.menu,a.path)
    elif a.menu:run(a.menu)
