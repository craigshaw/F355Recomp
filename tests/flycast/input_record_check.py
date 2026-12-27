"""Bounded live recording, conversion and independent interpreter/native replay."""
import json
from pathlib import Path
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tests/recompiler/discovery'))
sys.path.insert(0,str(ROOT/'tools/flycast'))
import driving
from input_recording import convert
from roots import read,jsonl,identity,digest
from boot import save
import menu

DIRECTORY=ROOT/'private/recomp/static-v1/race-cycle/input-check'


def check():
    DIRECTORY.mkdir(parents=True,exist_ok=True)
    actions=[dict(frame=1800,buttons=8,flags=0,steering=-1234,throttle=54321,brake=12345),
        dict(frame=1808,buttons=0,flags=3)]
    plan=DIRECTORY/'record-plan.bin';plan.write_bytes(menu.plan_bytes(actions))
    args=['pwsh','-NoProfile','-File',str(ROOT/'tools/recomp/discovery/live_run.ps1'),
        '-Label','input-record-check','-Mode','Baseline','-Frames','1840','-StaticMode','host',
        '-StaticPolicy','strict','-StaticFast','on','-StaticStart','0xac010000','-StaticLimit','100000000000',
        '-MenuPlan',str(plan),'-MenuHandoff','1809','-RecordInput',
        '-VmuSeed',str(menu.VMU),'-FlashSeed',str(menu.FLASH),'-RtcSeed','0x905f0000']
    launch=subprocess.run(args,text=True,capture_output=True)
    if launch.returncode:raise RuntimeError(launch.stdout+launch.stderr)
    source=Path(json.loads(launch.stdout)['Output'])
    counter=read(source/'static-report.json')
    if not counter['armed'] or not counter['complete'] or counter['stop'] or counter['stale'] or counter['declined']:
        raise ValueError('Recording source did not complete strictly')
    source_frames=jsonl(source/'menu-events.jsonl')[-1]['frames']
    if not 1840<=source_frames<=1842:raise ValueError('Recording source exited outside its bounded tail')
    route=convert(jsonl(source/'controller-recording.jsonl'),[1808,1840])
    config=DIRECTORY/'replay.json';save(config,route)
    driving.DIRECTORY=DIRECTORY
    # Stop is serviced asynchronously by the UI. Accept at most two extra
    # shutdown scanouts, comparing every requested clock/checkpoint below.
    reference=driving.run('reference',config,shutdown_slack=2)
    native=driving.run('native',config,shutdown_slack=2)
    driving.compare()
    paths=[Path(r['path']) for r in (reference,native)]
    for suffix in ('.cpu.json','.ram.bin','.png'):
        if len({digest(p/('menu-1808'+suffix)) for p in (source,*paths)})!=1:
            raise ValueError('Recording source and replay checkpoint differ: '+suffix)
    clocks=lambda p:[(r['frame'],r['cycles']) for r in jsonl(p/'frame-timing.jsonl') if 'frame' in r and r['frame']<=route['frames']]
    if clocks(paths[0])!=clocks(paths[1]):raise ValueError('Replay guest scanout clocks differ')
    if clocks(source)!=clocks(paths[0])[:source_frames]:raise ValueError('Recording guest clocks differ from replay')
    result=dict(passed=True,recording=identity(source/'controller-recording.jsonl'),source=identity(source/'run.json'),
        replay=identity(config),comparison=identity(DIRECTORY/'checkpoint-check.json'),
        matched_source_checkpoint=1808,matched_replay_checkpoints=[1808,1840],matched_scanouts=route['frames'],
        game_instruction_interpreter_fallback=0,
        shutdown_extra_scanouts={r['kind']:r['shutdown_extra_scanouts'] for r in (reference,native)},
        limits=['The independent reference deliberately interprets game instructions.',
            'Checks recording/conversion/input semantics around the intro skip; does not establish a completed race or race-cycle performance.'])
    save(DIRECTORY/'check.json',result);print(json.dumps(result),flush=True)


if __name__=='__main__':check()
