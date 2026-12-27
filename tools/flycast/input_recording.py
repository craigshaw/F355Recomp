"""Convert a completed frame-latched controller capture into a bounded input plan."""
import argparse
import bisect
import json
from pathlib import Path
import sys

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'src/recompiler/discovery'))
from menu import plan_bytes,normalized_actions
from roots import identity


def convert(rows,checkpoints=()):
    if (not rows or {k:v for k,v in rows[0].items() if k!='handoff_frame'}!=dict(type='header',schema=1,sampling='first_poll_per_scanout',port=0)
        or rows[-1].get('type')!='end' or not rows[-1].get('complete') or rows[-1].get('dropped')!=0):
        raise ValueError('Incomplete or unsupported controller recording')
    end=rows[-1];samples=[s for s in rows[1:-1] if s.get('type')=='input']
    scripts=[s for s in rows[1:-1] if s.get('type')=='script']
    if not samples or len(samples)!=end['changes'] or rows[1:-1]!=scripts+samples:
        raise ValueError('Missing controller states')
    prefix=[{k:v for k,v in s.items() if k!='type'} for s in scripts]
    normalized_actions(prefix)
    handoff=rows[0]['handoff_frame']
    if type(handoff) is not int or not prefix[-1]['frame']<handoff<=end['frames']:
        raise ValueError('Invalid scripted handoff')
    if not 1<=end['frames']<=999990 or end['polls']<samples[-1]['poll']:
        raise ValueError('Invalid recording duration')
    for a,b in zip(samples,samples[1:]):
        if b['frame']<=a['frame'] or b['poll']<=a['poll'] or b['cycles']<=a['cycles']:
            raise ValueError('Unordered controller recording')
    if samples[0]['poll']<1 or samples[-1]['frame']>end['frames']:
        raise ValueError('Controller sample outside recording')
    observed=[{k:s[k] for k in ('frame','buttons','steering','throttle','brake')} | dict(flags=0) for s in samples]
    normalized_actions(observed)
    controls=lambda a:tuple(a.get(k,0) for k in ('buttons','steering','throttle','brake'))
    actions=list(prefix)
    for sample in observed:
        if sample['frame']<handoff:
            preceding=[a for a in prefix if a['frame']<=sample['frame']]
            if controls(sample)!=controls(preceding[-1] if preceding else {}):
                raise ValueError('Recorded controls disagree with scripted prefix')
        elif controls(sample)!=controls(actions[-1]):
            actions.append(sample)
    frames=[a['frame'] for a in actions];by_frame={a['frame']:a for a in actions}
    for frame in checkpoints:
        if type(frame) is not int or not frames[0]<=frame<=end['frames']:
            raise ValueError('Checkpoint outside recorded controls')
        by_frame[frame]=dict(actions[bisect.bisect_right(frames,frame)-1],frame=frame,flags=3)
    # A short bounded tail supplies an explicit release without overwriting the
    # final physical input. It must be validated by the new reference replay.
    by_frame[end['frames']+2]=dict(frame=end['frames']+2,buttons=0,flags=0,steering=0,throttle=0,brake=0)
    actions=[by_frame[f] for f in sorted(by_frame)]
    plan_bytes(actions)
    if [(a['frame'],a['buttons']) for a in actions if a['frame'] in (1800,1808)]!=[(1800,8),(1808,0)]:
        raise ValueError('Recorded route does not preserve the validated intro skip')
    return dict(schema=2,frames=end['frames']+10,instruction_limit=200000000000,
        description='Recorded controller route; review successful finish and second-race driving, then validate against the interpreter.',
        actions=actions)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('recording',type=Path);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--checkpoint',type=int,action='append',default=[])
    a=p.parse_args()
    if a.output.exists():raise ValueError('Refusing to overwrite an existing route')
    rows=[json.loads(line) for line in a.recording.read_text().splitlines()]
    result=convert(rows,a.checkpoint);result['recording']=identity(a.recording.resolve())
    a.output.parent.mkdir(parents=True,exist_ok=True)
    a.output.write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(dict(output=str(a.output),frames=result['frames'],actions=len(result['actions']))))


if __name__=='__main__':main()
