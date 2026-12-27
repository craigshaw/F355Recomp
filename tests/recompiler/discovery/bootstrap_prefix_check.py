"""Bind a strict natural-bootstrap prefix to retained independent checkpoints."""
import argparse
from pathlib import Path
import driving
import menu
from roots import ROOT,read,identity,digest,jsonl
from boot import save


def check(native,build_path,reference_path,output):
    record=read(reference_path);reference=ROOT/Path(record['run']['path']).parent
    build=read(build_path);frames=record['frames']
    if identity(reference/'run.json')!=record['run'] or identity(ROOT/record['plan']['path'])!=record['plan']:
        raise ValueError('Changed independent reference inputs')
    if not driving.same_host_contract(record['host_contract'],driving.host_contract(build)):
        raise ValueError('Reference hardware/input host differs')
    left,right=[read(p/'run.json') for p in (reference,native)]
    if (left['mode']!='Baseline' or left['static_mode']!='off' or left['aot_mode']!='off'
        or right['static_start']!='0xac008300' or right['static_mode']!='host'
        or right['static_policy']!='strict' or right['aot_mode']!='off'
        or right['executable_sha256']!=build['executable_sha256']):
        raise ValueError('Incorrect reference/native execution policy or build')
    for key in ('disc_sha256','flash_seed_sha256','rtc_seed','initial_vmus','menu_plan_sha256','frame_limit'):
        if left[key]!=right[key]:raise ValueError('Different input: '+key)
    if right['frame_limit']!=frames:raise ValueError('Different prefix length')
    counter=read(native/'static-report.json')
    if not counter['complete'] or not counter['armed'] or counter['stop'] or counter['stale'] or counter['declined']:
        raise ValueError('Incomplete strict native prefix')
    events=[jsonl(p/'menu-events.jsonl') for p in (reference,native)]
    for path,rows in zip((reference,native),events):
        if read(path/'process-exit.json')['exit_code'] or not frames<=rows[-1]['frames']<=frames+2:
            raise ValueError('Unexpected close or shutdown tail')
        menu.validate_menu(rows,record['actions'],rows[-1]['frames'],max_capture_lag=2)
    markers=[[e for e in rows if e['type'] in ('action','input')] for rows in events]
    if markers[0]!=markers[1]:raise ValueError('Input markers differ')
    if driving.scanout_clocks(jsonl(reference/'frame-timing.jsonl'),frames)!=driving.scanout_clocks(jsonl(native/'frame-timing.jsonl'),frames):
        raise ValueError('Guest scanout clocks differ')
    pairs=[]
    for action in record['actions']:
        if not action['flags']&2:continue
        for suffix in ('.cpu.json','.ram.bin'):
            paths=[p/f'menu-{action["frame"]}{suffix}' for p in (reference,native)]
            equal=read(paths[0])==read(paths[1]) if suffix=='.cpu.json' else digest(paths[0])==digest(paths[1])
            if not equal:raise ValueError('Checkpoint differs: '+paths[0].name)
            pairs.append([identity(p) for p in paths])
    if not pairs:raise ValueError('No state checkpoints')
    result=dict(passed=True,reference=identity(reference/'run.json'),native=identity(native/'run.json'),build=identity(build_path),
        checkpoints=pairs,matched_scanout_clocks=frames,matched_markers=len(markers[1]),
        shutdown_extra_scanouts=dict(reference=events[0][-1]['frames']-frames,native=events[1][-1]['frames']-frames),
        native_instructions=counter['native'],game_instruction_interpreter_fallback=0,strict_start='0xac008300',
        limits=['The independent reference deliberately interprets game instructions.',
            'A bounded asynchronous shutdown tail is retained but excluded from requested-clock comparison.',
            'Captured bootstrap prefix, not full-cycle or performance acceptance.'])
    save(output,result)
    print(dict(passed=True,checkpoints=len(pairs)//2,clocks=frames,native=counter['native'],shutdown_extra_scanouts=result['shutdown_extra_scanouts']),flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run',type=Path,required=True)
    parser.add_argument('--build',type=Path,required=True)
    parser.add_argument('--reference',type=Path,default=ROOT/'private/recomp/static-v1/race-cycle/bootstrap-prefix-reference.json')
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args();check(args.run.resolve(),args.build.resolve(),args.reference.resolve(),args.output.resolve())
