"""Raw FP memory transfers, including four-byte-aligned doubles and store queues."""
import struct
from main_loop import DIRECTORY
from boot import run,save,state,write_suite,oracle,compact
from roots import ROOT,read,identity
from sh4 import decode


def check():
    locations=read(ROOT/'private/recomp/static-v1/boot/generation.json')['locations']
    ops={}
    for pc,op in locations:
        i=decode(pc,op,host=True)
        if not i.kind.startswith('fmov_'): continue
        load=i.kind in ('fmov_load','fmov_post','fmov_indexload')
        base=i.m if load else i.n;reg=i.n if load else i.m
        if base: ops.setdefault((i.kind,reg&1),(pc,op))
    cases=[];expected=[];queue_expect=[];queue=[0]*16
    for (kind,parity),(pc,op) in ops.items():
        i=decode(pc,op,host=True);load=kind in ('fmov_load','fmov_post','fmov_indexload')
        base=i.m if load else i.n;reg=i.n if load else i.m
        for size in (4,8):
            for bank in (0,1):
                for target in ((0x8c800004,) if load else (0x8c800004,0xe000001c,0xe0000024)):
                    s=state(len(cases),pc);s[57]=0x700000f0;s[66]=0x40000|(0x100000 if size==8 else 0)|(bank<<21)
                    s[0]=4;s[base]=target-(4 if 'index' in kind else 0)+(size if kind=='fmov_pre' else 0)
                    s[24:56]=[0x80000000,0x7fc12345,0,0x3f800000]*8
                    payload=struct.pack('<II',0x7fcabcde,0x80000000) if load else bytes(8)
                    patches=[(pc&0xffffff,struct.pack('<H',op)),(0x800004,payload)]
                    e=list(s);e[56]+=2;ram={}
                    index=24+reg if size==4 else (40 if reg&1 else 24)+(reg&14)
                    if load: e[index:index+size//4]=list(struct.unpack('<II',payload))[:size//4]
                    else:
                        values=s[index:index+size//4]
                        if target>>28==0xe:
                            offset=(target&63)//4
                            for j,v in enumerate(values):queue[(offset+j)%16]=v
                        else:
                            data=struct.pack('<'+'I'*len(values),*values)
                            ram={0x800004+j:v for j,v in enumerate(data) if v}
                    if kind=='fmov_post':e[base]+=size
                    if kind=='fmov_pre':e[base]=target
                    cases.append(dict(name=f'{kind}-{parity}-{size}-{bank}-{target:x}',state=s,steps=1,patches=patches))
                    expected.append((tuple(e),ram));queue_expect.append(list(queue))
    # Late startup uses a GBR-relative store in a taken branch's delay slot.
    lookup=dict(locations);pc=0x0c0d1c02
    branch=decode(pc,lookup[pc],host=True)
    for value in (0,0xffffffff,0x81234567):
        s=state(len(cases),pc);s[0]=value;s[59]=0x8c800000
        e=list(s);e[56]=branch.target
        ram={0x80000c+j:v for j,v in enumerate(value.to_bytes(4,'little')) if v}
        cases.append(dict(name='gbr-branch-slot',state=s,steps=1,
            patches=[(pc&0xffffff,struct.pack('<HH',lookup[pc],lookup[pc+2]))]))
        expected.append((tuple(e),ram));queue_expect.append(list(queue))
    suite=DIRECTORY/'memory-ops.bin';write_suite(suite,cases)
    reference=run('loop-memory-reference',mode='off',suite=suite)
    native=run('loop-memory-native',suite=suite,strict=True)
    actual=oracle(native)
    if actual!=oracle(reference):raise ValueError('FP memory CPU/RAM/fault/cycle mismatch')
    for j,(row,want) in enumerate(zip(actual[0],expected)):
        if row!=want:raise ValueError('Independent FP bit-transfer expectation: '+cases[j]['name'])
    for path in (native,reference):
        if read(path/'oracle-timing.json')['store_queues']!=queue_expect:raise ValueError('Store queue word mismatch')
    report=read(native/'static-report.json')
    if report['native']!=len(cases)+3 or report['stale'] or report['declined']:raise ValueError('Memory transfers not entirely native')
    save(DIRECTORY/'memory-check.json',dict(passed=True,cases=len(cases),suite=identity(suite),reference=compact(reference),native=compact(native)))
    print(dict(passed=True,cases=len(cases)))


if __name__=='__main__':check()
