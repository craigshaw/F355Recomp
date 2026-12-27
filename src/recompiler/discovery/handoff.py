"""Reference capture and focused checks for the main-image handoff."""
import argparse
import struct
from pathlib import Path
from boot import (DIRECTORY, read, save, identity, run, state,
                  write_suite, oracle, compact, entry_plan, capture_events,
                  stopped_evidence)


def reference():
    """Keep one independent interpreter reference for the current region plan."""
    plan=entry_plan(); record=DIRECTORY/'handoff-reference.json'
    if record.exists():
        previous=read(record); path=Path(previous['path'])
        if previous['plan']==plan and identity(path/'run.json')==previous['run']:
            capture_events(path,plan)
            print(dict(reference=str(path),reused=True)); return
    path=run('handoff-reference',mode='off',region=True)
    events=capture_events(path,plan)
    save(record,dict(path=str(path),run=identity(path/'run.json'),plan=plan))
    print(dict(reference=str(path),instructions=len(events[0][0]),boundaries=len(events[0][1])))


def check():
    generation=read(DIRECTORY/'generation.json')
    code=[(pc&0xffffff,struct.pack('<H',op)) for pc,op in generation['locations']]
    cases=[]; expected=[]; tlb_cases=[]
    def add(name,pc,regs=(),payload=None,fault=False,steps=1,pending=False):
        s=state(len(cases),pc); s[57]=0x700000f1
        for index,value in regs: s[index]=value
        c=dict(name=name,state=s,steps=steps,pending_interrupt=pending,
               patches=code+([] if payload is None else [payload]))
        cases.append(c)
        e=list(s); e[56]+=2
        expected.append([e,{},dict(pc=pc,event=0x800) if fault else None,0 if fault else steps])
        return s,e,expected[-1][1]
    for count in (0,1,31,32,33,0xffffffff,0xffffffe1,0xffffffe0,0xffffffdf,0x80000000):
        s,e,_=add(f'shld-{count:08x}',0x8c004826,[(0,0x81234567),(1,count)])
        shift=count if count<0x80000000 else count-0x100000000
        e[0]=((s[0]<<(count&31))&0xffffffff) if shift>=0 else (s[0]>>(-shift&31) if count&31 else 0)
    for pc,kind in ((0x8c00587c,'byte'),(0x8c005880,'word')):
        for value in (0,0x81234567,0xffffffff):
            s,e,_=add(f'swap-{kind}-{value:08x}',pc,[(5,value)])
            raw=value.to_bytes(4,'little')
            e[0]=int.from_bytes(raw[1::-1]+raw[2:] if kind=='byte' else raw[2:]+raw[:2],'little')
    specs=[(0x4356,66,True),(0x4358,60,True),(0x435a,57,True),
           (0x439e,65,False),(0x43a0,66,False),(0x43b6,59,False),
           (0x43b8,67,False),(0x43ba,68,False),(0x43be,62,False),
           (0x43c0,61,False),(0x43c6,60,False),(0x43ce,64,False)]
    specs += [(0x43a4+2*n,16+n,False) for n in range(8)]
    for offset,field,push in specs:
        for value in (0,0xffffffff,0x240001):
            if push and field==57: value &= 0x700083f3
            address=0x8c800004
            regs=[(0,address)] + ([(field,value)] if push else [])
            s,e,ram=add(f'transfer-{offset:x}-{value:x}',0x8c000000+offset,regs,
                        (0x800004,struct.pack('<I',value)))
            if push:
                e[0]-=4
                for j,byte in enumerate(value.to_bytes(4,'little')):
                    if byte: ram[0x800000+j]=byte
            else:
                e[field]=value; e[0]+=4
                if field==66 and (s[66]^value)&0x200000: e[24:40],e[40:56]=e[40:56],e[24:40]
    for offset in (0x4356,0x439e,0x43a0):
        add(f'transfer-fd-{offset:x}',0x8c000000+offset,[(0,0x8c800004),(57,0x700080f1)],fault=True)
    # Both FR banks and SZ widths, all even/odd destinations, NaN/signed-zero bits
    # and a four-byte-aligned doubleword. These are bit transfers, not arithmetic.
    for size in (4,8):
        for bank in (0,1):
            for n in range(16):
                offset=0x437a+2*(n//2 if n%2==0 else 8+n//2)
                value=(0x7fc12345,0x80000000)
                s,e,_=add(f'fmov-{size}-fr{bank}-n{n}',0x8c000000+offset,
                    [(0,0x8c800004),(66,0x40000|(0x100000 if size==8 else 0)|(bank<<21))],
                    (0x800004,struct.pack('<II',*value)))
                e[0]+=size
                index=24+n if size==4 else (40 if n&1 else 24)+(n&14)
                e[index:index+size//4]=value[:size//4]
    add('fmov-fd',0x8c00437a,[(0,0x8c800004),(57,0x700080f1)],fault=True)
    for before,after,pending in ((0x700000f1,0x400000f0,False),(0x400000f0,0x700000f1,False),
            (0x700000f1,0x000000f1,False),(0x700000f1,0x200000f1,False),
            (0x700000f1,0x40000001,True),(0x700000f1,0x50000001,True),
            (0x700000f1,0x40000060,True)):
        s,e,_=add(f'rte-{before:x}-{after:x}-irq{pending}',0x8c004410,
            [(57,before),(61,after),(62,0x0c020000),(60,0x8c900000)],pending=pending)
        interrupt=pending and not after&0x10000000 and ((after>>4)&15)<6
        final=after|0x70000000 if interrupt else after
        if (before&0x60000000==0x60000000)!=(final&0x60000000==0x60000000):
            e[:8],e[16:24]=e[16:24],e[:8]
        e[57]=final; e[56]=s[60]+0x600 if interrupt else s[62]
        if interrupt: e[61]=after; e[62]=s[62]; e[63]=s[15]
    # Exercise all newly admitted register/array addresses; host state is read
    # without side effects. MMU stays off throughout this isolated fixture.
    addresses=[0xff000000,0xff000004,0xff000008,0xff00000c,0xff000034,
               0xffa00008,0xffa00018,0xffa00028]
    addresses += [base+index*0x100 for base in (0xf2000000,0xf3000000,0xf3800000) for index in range(4)]
    for address in addresses:
        add(f'hardware-{address:x}',0xac01002a,[(0,0),(1,address)])
    for index in (0,31,63):
        for address,value in ((0xff000010,index<<10),(0xff000000,0x0c000001),
                              (0xff000004,0x0c0001ec),(0xff000034,9)):
            add(f'tlb-setup-{index}-{address:x}',0xac01002a,[(0,value),(1,address)])
        tlb_cases.append((len(cases),index))
        add(f'ldtlb-{index}',0x8c004d70)
    suite=DIRECTORY/'handoff.bin'; write_suite(suite,cases)
    reference=run('handoff-ops-reference',mode='off',suite=suite)
    native=run('handoff-ops-strict',suite=suite,strict=True)
    actual=oracle(native); reference_results=oracle(reference)
    if actual!=reference_results or any(len(x)!=len(cases) for x in actual):
        raise ValueError('Handoff CPU/RAM/steps/faults/cycles differ')
    for c,(e,ram,fault,steps),(words,changes),flow,observed in zip(cases,expected,*actual[:3]):
        if tuple(e)!=words or ram!=changes or fault!=observed or steps!=flow['steps']:
            raise ValueError('Architectural expectation differs: '+c['name'])
    hardware=read(native/'oracle-timing.json')['startup_hardware']
    if hardware!=read(reference/'oracle-timing.json')['startup_hardware']:
        raise ValueError('DMA/TLB/register state differs')
    for case,index in tlb_cases:
        e=list(hardware[case-1]); e[10+3*index:13+3*index]=[e[2],e[3],e[6]]
        if hardware[case]!=e: raise ValueError('LDTLB changed the wrong hardware state')
    report=read(native/'static-report.json')
    retired=sum(e[3]+int(c['name'].startswith('rte-')) for c,e in zip(cases,expected))
    if report['native']!=retired or report['declined'] or report['stale']:
        raise ValueError('Handoff instructions did not execute natively')
    negatives=[]
    for name,pc,regs in (
        ('context-pop-unaligned',0x8c0043a4,[(0,0x8c800001)]),
        ('context-push-mirrored',0x8c004358,[(0,0x8d800004)]),
        ('fmov-cross-ram-end',0x8c00437a,[(0,0x8cfffffc),(66,0x140000)]),
        ('hardware-word-misaligned',0xac01002a,[(1,0xff000001)]),
        ('unsupported-bus-area',0xac01002a,[(1,0x8e000000)]),
        ('unsupported-virtual-region',0xac01002a,[(1,0x6c000000)])):
        s=state(0,pc);s[57]=0x700000f1
        for k,v in regs:s[k]=v
        rejected=DIRECTORY/'handoff-negative.bin'
        write_suite(rejected,[dict(state=s,steps=1,patches=code)])
        path=run(name,suite=rejected,strict=True,expect_stop=True)
        result=read(path/'static-report.json'); stop=result['stop']; expected_state=list(s);expected_state[56]+=2
        if (stop['reason']!='operation_declined' or stop['state']!=expected_state or result['native']
                or result['writes'] or result['reads']):
            raise ValueError('Rejected operation had partial effects: '+name)
        negatives.append(dict(name=name,evidence=stopped_evidence(path)))
    save(DIRECTORY/'handoff-ops-check.json',dict(passed=True,cases=len(cases),native_instructions=retired,
        suite=identity(suite),reference=compact(reference),native=compact(native),negatives=negatives,
        limits=['Controlled fixture; no device scheduling between steps.',
                'Context restoration and raw FP transfers, not general floating-point arithmetic.']))
    print(dict(passed=True,cases=len(cases),negative_cases=len(negatives),native_instructions=retired),flush=True)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('command',choices=('reference','check'))
    globals()[p.parse_args().command]()
