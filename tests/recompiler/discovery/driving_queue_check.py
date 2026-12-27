"""Exercise real native queue transfers against the pinned interpreter buffer."""
import sys
import argparse
import struct
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from sh4 import decode
from boot import run,save,state,write_suite,oracle,compact

DIRECTORY=ROOT/'private/recomp/static-v1/driving-performance'


def fixtures():
    generation=ROOT/'private/recomp/static-v1/feasibility/generated/driving-fast.json'
    record=read(generation);ops=dict(record['opcodes']);regions={r['entry']:r for r in record['regions']}
    entries=(0xc0049b2,0xc0286c4,0xc024242,0xc0c2d66,0xc03ec22,0xc0c56da)
    cases=[];names=[];instructions=0
    for address in (0xe0000000,0xe000001c,0xe000003c,0xe1000020,0xe3ffffb8):
        for mode in (0,0x40001,0x100000,0x340001):
            size=8 if mode&0x100000 else 4
            for entry in entries:
                r=regions[entry];locations=r['linear']+([r['branch']] if r['branch'] else [])+([r['slot']] if r['slot'] else [])
                code=struct.pack('<'+'H'*len(locations),*(ops[p] for p in locations))
                # Flush semantics have their own QACR-configured fixtures.
                if decode(locations[-1],ops[locations[-1]],host=True).kind=='pref':locations=locations[:-1]
                s=state(len(cases),entry|0x80000000);s[57]=0x700000f0;s[66]=mode
                s[:16]=[0x8c700000+j*256 for j in range(16)]
                s[24:56]=[0x3f800000+j*0x10101 for j in range(32)]
                if entry==0xc0049b2:s[3]=address;s[1]=0x12345678
                elif entry==0xc0286c4:s[1]=address
                elif entry==0xc024242:s[0]=0x10;s[11]=(address-0x10)&0xffffffff;s[1]=0x8c707000
                elif entry==0xc03ec22:s[1]=address;s[2]=address+4;s[8]=0x8c707000
                elif entry==0xc0c56da:s[0]=address
                steps=len(locations)-int(r['slot'] is not None)
                patches=[(entry&0xffffff,code)]
                if entry==0xc0c2d66:
                    # The actual region now includes its PC-relative queue
                    # pointer load and both FSCHG instructions around the pair.
                    transfer_size=4 if size==8 else 8
                    literal=((entry+4)&~3)+(ops[entry]&255)*4
                    patches.append((literal&0xffffff,struct.pack('<I',address+2*transfer_size)))
                cases.append(dict(state=s,steps=steps,patches=patches))
                names.append(dict(entry=entry,address=address,mode=mode,steps=steps))
                instructions+=len(locations)
    path=DIRECTORY/'direct-queue.bin';write_suite(path,cases)
    save(DIRECTORY/'direct-queue-fixtures.json',dict(cases=names,instructions=instructions,generation=identity(generation),suite=identity(path)))
    return path,names,instructions


def equal(reference,native):
    if oracle(reference)!=oracle(native):raise ValueError('Queue transfer CPU/RAM/steps/faults/cycles differ')
    left=read(reference/'oracle-timing.json');right=read(native/'oracle-timing.json')
    for field in ('store_queues','hardware','startup_hardware'):
        if left[field]!=right[field]:
            differences=[i for i,(a,b) in enumerate(zip(left[field],right[field])) if a!=b]
            raise ValueError('Queue transfer '+field+' differs: '+str(differences[:12]))


def check():
    suite,names,instructions=fixtures()
    reference=run('driving-direct-queue-reference',mode='off',suite=suite)
    native=run('driving-direct-queue-native',suite=suite,strict=True,fast='on')
    equal(reference,native);report=read(native/'static-report.json')
    if report['fast_instructions']!=instructions or report['fast_rejected'] or report['declined'] or report['stale']:
        raise ValueError('Queue fixtures did not stay entirely in direct native regions')
    short_ref=run('driving-direct-queue-deadline-reference',mode='off',suite=suite,cycle_budget=17)
    short_native=run('driving-direct-queue-deadline-native',suite=suite,strict=True,fast='on',cycle_budget=17)
    equal(short_ref,short_native)
    save(DIRECTORY/'direct-queue-check.json',dict(passed=True,cases=len(names),instructions=instructions,
        reference=compact(reference),native=compact(native),deadline_reference=compact(short_ref),deadline_native=compact(short_native)))
    print(dict(passed=True,cases=len(names),fast_instructions=report['fast_instructions']),flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--directory',type=Path,default=DIRECTORY)
    DIRECTORY=parser.parse_args().directory.resolve();DIRECTORY.mkdir(parents=True,exist_ok=True);check()
