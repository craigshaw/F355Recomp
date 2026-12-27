"""Compare sampled bootstrap RAM fill and drawing-stack prefixes exactly."""
import argparse
import struct
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from boot import run,save,state,write_suite,compact
from driving_queue_check import equal


def check(directory,drawing=False):
    directory.mkdir(parents=True,exist_ok=True)
    generation=ROOT/'private/recomp/static-v1/feasibility/generated/driving-fast.json'
    record=read(generation);ops=dict(record['opcodes'])
    fill=0xc008374;draw=0xc008ad0;store=0xc01008a;load=0xc0084f0
    expected={fill:(0x4510,0x8ffd,0x2466),draw:(0x7ff0,0x1f43,0x1f52,0x1f61,
        0xd20d,0x2f22,0x53f2,0x9114,0x3138,0x6213,0x4108,0x312c,0x4108,0x4108,0x4108,0x4100)}
    if drawing:
        expected[draw]+=(0x50f3,0x3108,0x920a,0x312c,0x4108,0x63f2,0x331c,0x2f32,
            0x51f1,0x2312,0x7f10,0x000b,0x0009)
        expected[0xc008f20]=(0x52f4,0x7201,0x1f24,0x85f1,0x7001,0x81f1,0x600f,
            0x6203,0x53fb,0x8536,0x3203,0x8b04,0xe000,0x81f1,0x63f1,0x7301,
            0x2f31,0x52f3,0x7201,0x1f23,0x53f1,0x51f3,0x3132,0x8bc9)
        if not {draw,0xc008af0,0xc008f20}<=set(record['hooks'])&set(record['onchip_entries']):
            raise ValueError('Expected connected drawing hooks and stack mappings')
    if draw not in record['onchip_entries'] or fill not in record['hooks']:
        raise ValueError('Expected sampled drawing mapping and fill-loop entry hook')
    if ops[store]!=0x2102 or ops[load]!=0x51f2:raise ValueError('Changed setup/readback operations')
    code={}
    for entry,words in expected.items():
        if tuple(ops[entry+2*j] for j in range(len(words)))!=words:raise ValueError('Changed fixture bytes')
        code[entry]=struct.pack('<'+'H'*len(words),*words)
    cases=[];names=[];expected_fast=0
    def append(s,outer_steps,patches,**name):
        cases.append(dict(state=s,steps=outer_steps,patches=patches));names.append(name)
    def initial(pc):
        s=state(len(cases),pc);s[57]=0x700000f0;return s
    def setup(address,value):
        s=initial(store|0x80000000);s[0]=value;s[1]=address
        append(s,1,[(store&0xffffff,struct.pack('<H',ops[store]))],kind='setup')
    def readback(address):
        s=initial(load|0x80000000);s[15]=address-8
        append(s,1,[(load&0xffffff,struct.pack('<H',ops[load]))],kind='readback',address=address)
    for alias in (0,0x80000000,0xa0000000):
        for count,steps in ((1,1),(1,2),(1,3),(2,2),(2,4),(2,5),(8,16),(8,17),(512,1025)):
            s=initial(fill|alias);s[4]=0x8c704000;s[5]=count;s[6]=0x00c0c0c0
            append(s,steps,[(fill&0xffffff,code[fill]),
                (0x702ffc,b'\xa5'*4104)],kind='fill',alias=alias,count=count,steps=steps)
            if steps==2*count+1:expected_fast+=3*count
    for oix in (0,1):
        setup(0xff00001c,0x20|(oix<<7))
        banks=(0x7c000200,0x7e000200 if oix else 0x7c002200)
        for alias in (0,0x80000000,0xa0000000):
            for stack in (*banks,0x8c700200):
                for steps in (1,4,6,7,16,*((28,) if drawing else ())):
                    patches=[(draw&0xffffff,code[draw]),(0x8b10,struct.pack('<I',0x8ced4000)),
                        (0x8b0a,struct.pack('<HH',0x01df,0x027f))]
                    for bank in banks:
                        for offset in range(0,16,4):setup(bank+offset,bank+offset+0x1234)
                    if stack==0x8c700200:patches.append((stack&0xffffff,b'\x5a'*16))
                    s=initial(draw|alias);s[15]=stack+16;s[4]=0x12345678;s[5]=137;s[6]=0x00abcdef
                    if steps==28:s[4]=321;s[58]=0x8c008a2a
                    append(s,steps,patches,kind='drawing',alias=alias,oix=oix,stack=stack,steps=steps)
                    if steps==(28 if drawing else 16):expected_fast+=29 if drawing else 16
                    # OCR is outside the RAM snapshot: compare both banks via
                    # guest loads, including the untouched bank and stack words.
                    for bank in banks:
                        for offset in range(0,16,4):readback(bank+offset)
    if drawing:
        for oix in (0,1):
            setup(0xff00001c,0x20|(oix<<7))
            banks=(0x7c000200,0x7e000200 if oix else 0x7c002200)
            for alias in (0,0x80000000,0xa0000000):
                for stack in (*banks,0x8c700200):
                    # Direct continuation entry must work independently of the
                    # connected caller, including the final ordinary-RAM write.
                    values=(0x8ced4000,0x00123456,479,639)
                    for bank in banks:
                        for offset,value in enumerate(values):setup(bank+4*offset,value)
                    patches=[(draw&0xffffff,code[draw]),(0x8b0c,struct.pack('<H',639))]
                    if stack==0x8c700200:patches.append((0x700200,struct.pack('<4I',*values)))
                    s=initial(0xc008af0|alias);s[15]=stack;s[1]=0;s[58]=0x8c008a2a
                    append(s,12,patches,kind='drawing_continuation',alias=alias,oix=oix,stack=stack)
                    expected_fast+=13
                    for bank in banks:
                        for offset in range(0,16,4):readback(bank+offset)
                for stack in (banks[1],0x8c700200):
                    # Signed halfword counter rollover, both interior branch
                    # outcomes, and unsigned outer-counter rollover/exit.
                    for column,bound,counter,limit in ((6,8,2,10),(7,8,9,10),(32767,0,0xffffffff,0)):
                        taken=column==6 or column==32767
                        total=19 if taken else 24
                        for steps in (6,12,total):
                            words={0:(column<<16)|0x7fff,4:limit,12:counter,16:0xffffffff,44:0x8c700300}
                            for bank in banks:
                                for offset,value in words.items():setup(bank+offset,value)
                            patches=[(0x8f20,code[0xc008f20]),(0x70030c,struct.pack('<H',bound))]
                            if stack==0x8c700200:
                                patches.extend((0x700200+off,struct.pack('<I',value)) for off,value in words.items())
                            s=initial(0xc008f20|alias);s[15]=stack
                            append(s,steps,patches,kind='drawing_counter',alias=alias,oix=oix,stack=stack,
                                column=column,bound=bound,counter=counter,limit=limit,steps=steps)
                            if steps==total:expected_fast+=total
                            for bank in banks:
                                for offset in words:readback(bank+offset)
    suite=directory/'stack.bin';write_suite(suite,cases)
    save(directory/'fixtures.json',dict(generation=identity(generation),suite=identity(suite),cases=names))
    results=[]
    for budget in (1000000,17,1):
        reference=run('bootstrap-stack-reference',mode='off',suite=suite,cycle_budget=budget)
        native=run('bootstrap-stack-native',suite=suite,strict=True,fast='on',cycle_budget=budget)
        equal(reference,native);counter=read(native/'static-report.json')
        if counter['stop'] or counter['stale'] or counter['declined']:raise ValueError('Unexpected native boundary')
        if budget==1000000 and counter['fast_instructions']<expected_fast:
            raise ValueError('Sampled bootstrap operations escaped direct execution')
        results.append(dict(cycle_budget=budget,reference=compact(reference),native=compact(native)))
    result=dict(passed=True,cases=len(cases),region_cases=sum(n['kind'] not in ('setup','readback') for n in names),
        fixtures=identity(directory/'fixtures.json'),runs=results,game_instruction_interpreter_fallback=0,
        limits=['Independent references deliberately interpret fixture instructions.',
            'CPU/RAM/hardware and exact timing are compared, with CPU readback of both OCR banks.',
            'Focused fixtures do not establish natural-boot or full-cycle performance.'])
    save(directory/'check.json',result)
    print({k:result[k] for k in ('passed','cases','region_cases')},flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--directory',type=Path,default=ROOT/'private/recomp/static-v1/race-cycle/bootstrap-stack-check')
    parser.add_argument('--drawing',action='store_true',help='Also check the connected pixel helper and drawing counter branches')
    args=parser.parse_args();check(args.directory.resolve(),args.drawing)
