"""Check sampled post-race geometry prefixes with the existing hardware oracle."""
import argparse
import struct
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from boot import run,save,state,write_suite,compact
from driving_queue_check import equal
from sh4 import decode


def check(directory):
    directory.mkdir(parents=True,exist_ok=True)
    generated=ROOT/'private/recomp/static-v1/feasibility/generated'
    record=read(generated/'driving-fast.json');ops=dict(record['opcodes'])
    regions={r['entry']:r for r in record['regions']}
    manifest=read(ROOT/'private/recomp/static-v1/manifest.json')
    image_path=ROOT/manifest['image']['path']
    if identity(image_path)!=manifest['image']:raise ValueError('Changed executable bytes')
    image=image_path.read_bytes();mapping=next(r for r in manifest['regions'] if r['id']=='main')
    first,last=0xc0c2f80,0xc0c3180
    offset=mapping['file_offset']+first-mapping['physical']
    code=image[offset:offset+last-first]
    # These sampled entries cover FP/load prefixes, an integer condition,
    # a memory delay slot and a joined FPSCR/PREF/FP-load prefix. Stop before
    # unrelated successor code; larger budgets are covered by the full replay.
    entries=((0xc0c2fd4,3),(0xc0c2ff0,8),(0xc0c3018,1),(0xc0c30ca,8))
    cases=[];names=[]
    for entry,steps in entries:
        r=regions[entry]
        if steps>len(r['linear'])+int(r['branch'] is not None):raise ValueError('Changed selected prefix')
        for alias in (0,0x80000000,0xa0000000):
            for mode in (0x40000,0x340001):
                for prefix in range(1,steps+1):
                    for low_bit in (0,1):
                        s=state(len(cases),entry|alias);s[57]=0x700000f0|low_bit;s[66]=mode
                        s[:16]=[alias|0xc701000+j*256 for j in range(16)]
                        s[24:56]=[0x3f800000+j*0x1001 for j in range(32)]
                        s[58]=(entry+64)|alias
                        if entry==0xc0c2fd4:s[decode(entry,ops[entry],host=True).n]|=low_bit
                        patches=[(first&0xffffff,code),(0x700000,struct.pack('<I',0x3f800001)*8192)]
                        for pc in r['linear']:
                            ins=decode(pc,ops[pc],host=True)
                            if ins.kind=='pcload':
                                patches.append((ins.target&0xffffff,struct.pack('<I',alias|0xc704000)))
                        cases.append(dict(state=s,steps=prefix,patches=patches))
                        names.append(dict(entry=entry,alias=alias,mode=mode,prefix=prefix,low_bit=low_bit))
    suite=directory/'regions.bin';write_suite(suite,cases)
    save(directory/'fixtures.json',dict(generation=identity(generated/'driving-fast.json'),
        image=manifest['image'],suite=identity(suite),cases=names))
    results=[]
    for budget in (1000000,17,1):
        reference=run('cycle-regions-reference',mode='off',suite=suite,cycle_budget=budget)
        native=run('cycle-regions-native',suite=suite,strict=True,fast='on',cycle_budget=budget)
        equal(reference,native);counter=read(native/'static-report.json')
        if not counter['fast_instructions'] or counter['stale'] or counter['declined']:
            raise ValueError('Cycle regions did not complete cleanly through the fast path')
        results.append(dict(cycle_budget=budget,reference=compact(reference),native=compact(native),
            fast_instructions=counter['fast_instructions']))
    result=dict(passed=True,cases=len(cases),runs=results,game_instruction_interpreter_fallback=0,
        limits=['Reference deliberately interprets synthetic prefixes of actual sampled game regions.',
                'Full gameplay state and performance require the separate natural replay.'])
    save(directory/'check.json',result);print(dict(passed=True,cases=len(cases),budgets=[r['cycle_budget'] for r in results]),flush=True)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--directory',type=Path,default=ROOT/'private/recomp/static-v1/race-cycle/fast-region-check')
    check(p.parse_args().directory.resolve())
