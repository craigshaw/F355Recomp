"""Measure the approved driving speed goal against an independent reference."""
import argparse
import json
from pathlib import Path
import driving
from roots import ROOT,read,identity,digest
from boot import save

DIRECTORY=ROOT/'private/recomp/static-v1/driving-performance'
CONFIG=ROOT/'config/driving-goal.json'
AUDIO_DIAGNOSTICS=False


def reference():
    driving.DIRECTORY=DIRECTORY
    result=driving.run('reference',CONFIG,audio_diagnostics=AUDIO_DIAGNOSTICS)
    if not result['complete']:raise ValueError('Incomplete independent reference')


def run(profiled=False):
    driving.DIRECTORY=DIRECTORY
    result=driving.run('native',CONFIG,audio_diagnostics=AUDIO_DIAGNOSTICS)
    result['executable_sha256']=read(Path(result['path'])/'run.json')['executable_sha256']
    result['profiled']=profiled
    try:
        if not result['complete']:raise ValueError('Incomplete native driving run')
        driving.compare();driving.check_driving(CONFIG)
        result['validation']=read(DIRECTORY/'driving-check.json')
        result['comparison']=read(DIRECTORY/'checkpoint-check.json')
    except Exception as error:
        result['validation_error']=str(error)
        raise
    finally:
        runs=read(DIRECTORY/'measurements.json') if (DIRECTORY/'measurements.json').exists() else []
        runs.append(result);save(DIRECTORY/'measurements.json',runs)


def profile():
    """Record a diagnostic run; attach the separate bounded sampler to its PID."""
    run(profiled=True)


def validate_measurement(run,executable,config):
    check=run.get('comparison',{});validation=run.get('validation',{})
    if (not run['complete'] or run['profiled'] or run.get('validation_error') or
        run['executable_sha256']!=executable or not check.get('passed') or
        check.get('prefix_only',True) or check.get('game_instruction_interpreter_fallback')!=0 or
        not validation.get('passed') or check.get('native')!=run['run'] or
        validation.get('native')!=run['run'] or check.get('config')!=config or run['config']!=config):
        raise ValueError('Two validated unprofiled runs of the current build and workload required')
    timing=validation['timing']
    if timing['emulated_seconds']<60 or timing['wall_seconds']>63.2 or timing['speed_ratio']<0.95:
        raise ValueError('Driving speed target not reached')


def accept():
    runs=read(DIRECTORY/'measurements.json')[-2:]
    if len(runs)!=2 or runs[0]['run']==runs[1]['run']:raise ValueError('Two independent natural boots required')
    executable=read(ROOT/'build/flycast/research-build.json')['executable_sha256']
    if digest(ROOT/'build/flycast/Release/flycast.exe')!=executable:raise ValueError('Stale executable build record')
    for run in runs:
        validate_measurement(run,executable,identity(CONFIG))
        if identity(Path(run['path'])/'run.json')!=run['run']:raise ValueError('Changed run metadata')
        check=run['comparison']
        for item in [check['reference'],*sum(check['checkpoints'],[]),*sum(check['images'],[])]:
            if identity(ROOT/item['path'])!=item:raise ValueError('Changed comparison evidence: '+item['path'])
    result=dict(passed=True,runs=[r['run'] for r in runs],timings=[r['validation']['timing'] for r in runs],
        executable_sha256=executable,measurements=identity(DIRECTORY/'measurements.json'))
    save(DIRECTORY/'acceptance.json',result);print(json.dumps(result),flush=True)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('mode',choices=('reference','run','profile','accept'))
    p.add_argument('--directory',type=Path,default=DIRECTORY)
    p.add_argument('--audio-diagnostics',action='store_true',help='Record optional audio-buffer evidence; captured runs are not pacing acceptance')
    a=p.parse_args();DIRECTORY=a.directory.resolve();AUDIO_DIAGNOSTICS=a.audio_diagnostics;globals()[a.mode]()
