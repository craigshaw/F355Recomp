"""PREF store-queue effects in the menu path's conditional and ordinary slots."""
import struct
from menu import DIRECTORY
from boot import run,save,state,write_suite,oracle,compact,stopped_evidence
from roots import ROOT,read,identity
from sh4 import decode


def check():
    lookup=dict(read(ROOT/'private/recomp/static-v1/boot/generation.json')['locations'])
    cases=[];expected=[];queues=[];queue=[0]*16
    store=0xac01002a
    def add(name,pc,regs,steps=1,patches=()):
        s=state(len(cases),pc);s[57]=0x700000f0
        for i,v in regs:s[i]=v
        c=dict(name=name,state=s,steps=steps,patches=list(patches))
        cases.append(c);e=list(s);e[56]+=2
        return s,e
    for address in (0xff000038,0xff00003c):
        s,e=add('qacr-area3',store,[(0,12),(1,address)],patches=[(store&0xffffff,struct.pack('<H',lookup[store&0x1fffffff]))])
        expected.append((tuple(e),{}));queues.append(list(queue))
    for j in range(16):
        value=0x81234500+j*13
        s,e=add('fill-sq',store,[(0,value),(1,0xe0000000+4*j)],patches=[(store&0xffffff,struct.pack('<H',lookup[store&0x1fffffff]))])
        queue[j]=value;expected.append((tuple(e),{}));queues.append(list(queue))
    for pc in (0x0c0c51cc,0x0c0be390,0x0c0be3b8):
        branch=decode(pc,lookup[pc],host=True);pref=decode(pc+2,lookup[pc+2],host=True)
        for t in (0,1):
            for address in (0xe0800000,0xe0800020,0xe080001f,0xe080003f,0x8c800000):
                taken=branch.kind=='bra' or not t
                s,e=add(f'pref-slot-{pc:x}-{t}-{address:x}',pc,[(57,0x700000f0|t),(pref.n,address)],
                    steps=1 if taken else 2,patches=[(pc&0xffffff,struct.pack('<HH',lookup[pc],lookup[pc+2]))])
                e[56]=branch.target if taken else pc+4
                ram={}
                if address>>26==0x38:
                    offset=address&0xffffe0;bank=(address>>5)&1
                    payload=struct.pack('<8I',*queue[bank*8:bank*8+8])
                    ram={offset+j:v for j,v in enumerate(payload) if v}
                expected.append((tuple(e),ram));queues.append(list(queue))
    suite=DIRECTORY/'pref-ops.bin';write_suite(suite,cases)
    reference=run('menu-pref-reference',mode='off',suite=suite)
    native=run('menu-pref-native',suite=suite,strict=True)
    actual=oracle(native)
    if actual!=oracle(reference):raise ValueError('PREF CPU/RAM/steps/fault/cycle mismatch')
    for j,(row,e) in enumerate(zip(actual[0],expected)):
        if row!=e:raise ValueError('Independent store-queue expectation: '+cases[j]['name'])
    for path in (native,reference):
        if read(path/'oracle-timing.json')['store_queues']!=queues:raise ValueError('Unexpected queue mutation')
    report=read(native/'static-report.json')
    if report['native']!=78 or report['stale'] or report['declined']:raise ValueError('PREF cases not entirely native')
    # Direct-RAM mode must reject the device effect before calling the SQ host.
    s=state(0,0x0c0c51ce);s[0]=0xe0800000
    negative=DIRECTORY/'pref-direct-negative.bin'
    write_suite(negative,[dict(name='direct-sq-rejected',state=s,steps=1,patches=[(0x0c51ce,struct.pack('<H',0x0083))])])
    rejected=run('menu-pref-direct-negative',mode='ram',suite=negative,strict=True,expect_stop=True)
    stop=read(rejected/'static-report.json')
    if stop['native'] or stop['stop']['reason']!='operation_declined':raise ValueError('Direct RAM admitted a device effect')
    save(DIRECTORY/'pref-check.json',dict(passed=True,cases=len(cases),direct_negative=True,suite=identity(suite),
        reference=compact(reference),native=compact(native),negative=stopped_evidence(rejected)))
    print(dict(passed=True,cases=len(cases),direct_negative=True))

if __name__=='__main__':check()
