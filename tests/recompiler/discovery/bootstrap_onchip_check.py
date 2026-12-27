"""Check sampled bootstrap stack regions, OCR banks and strict side exits."""
import argparse
import struct
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from roots import ROOT,read,identity
from boot import run,save,state,write_suite,compact,stopped_evidence,oracle
from driving_queue_check import equal


def check(directory,counter_loops=False):
    directory.mkdir(parents=True,exist_ok=True)
    generated=ROOT/'private/recomp/static-v1/feasibility/generated'
    generation=read(generated/'driving-fast.json');ops=dict(generation['opcodes'])
    entry=0xc0084f0;store=0xc01008a
    if not {entry,entry+6}<=set(generation.get('onchip_entries',[])) or ops[store]!=0x2102:
        raise ValueError('Expected the sampled bootstrap loop and original setup store')
    code=struct.pack('<7H',*(ops[entry+2*j] for j in range(7)))
    if code!=struct.pack('<7H',0x51f2,0x7101,0x1f12,0x931b,0x52f2,0x3233,0x8bf8):
        raise ValueError('Bootstrap fixture bytes changed')
    cases=[];names=[];expected_fast=0
    def setup(address,value):
        s=state(len(cases),store|0x80000000);s[57]=0x700000f0;s[0]=value;s[1]=address
        return dict(state=s,steps=1,patches=[(store&0xffffff,struct.pack('<H',ops[store]))])
    def add_setup(address,value):
        cases.append(setup(address,value));names.append(dict(kind='setup',address=address,value=value))
    for oix in (0,1):
        add_setup(0xff00001c,0x20|(oix<<7))
        # The host banks OCR using address bit 13 or bit 25. Seed distinct values
        # at both banks so CPU readback detects wrong indexing and unintended writes.
        for address in (0x7c000100,0x7c002100,0x7e000100,0x7ffffffc):
            low=address&0xfff;bank1=0x7e000000 if oix else 0x7c002000
            for alias in (0,0x80000000,0xa0000000):
                for offset,steps in ((0,1),(0,3),(0,7),(6,4)):
                    add_setup(0x7c000000|low,7);add_setup(bank1|low,13)
                    s=state(len(cases),(entry+offset)|alias);s[57]=0x700000f0;s[15]=address-8
                    limit=8 if alias else 20 # both branch outcomes, including equality
                    cases.append(dict(state=s,steps=steps,patches=[(entry&0xffffff,code),(0x8530,struct.pack('<H',limit))]))
                    names.append(dict(kind='region',entry=entry+offset,address=address,alias=alias,oix=oix,steps=steps))
                    expected_fast+=steps
                    for bank in (0x7c000000,bank1):
                        s=state(len(cases),(entry+8)|alias);s[57]=0x700000f0;s[15]=(bank|low)-8
                        cases.append(dict(state=s,steps=1,patches=[(entry&0xffffff,code)]))
                        names.append(dict(kind='readback',bank=bank,oix=oix))
    if counter_loops:
        if entry not in generation.get('batched_counters',[]):raise ValueError('Counter loop is not batched')
        add_setup(0xff00001c,0x20)
        for alias in (0,0x80000000,0xa0000000):
            for address,initial,bound,steps in (
                *((0x7e000100,0,8,n) for n in (8,13,14,15,27,28,29,55,56)),
                (0x7e000100,0xfffffffe,3,35), # unsigned wrap while signed count increases
                (0x7e000100,0x7fffffff,0,140), # first increment wraps the signed maximum
                (0x7e000100,0x80000000,0x7fff,140),
                (0x7e000100,0xffff8000,0x8003,21), # sign-extended negative literal bound
                (0x8c700100,0,12,84), # existing ordinary RAM path
                (0x8c008530,0xffff0005,5,42)): # store overlaps and changes the bound
                patches=[(entry&0xffffff,code)]
                if address>>29==3:add_setup(address,initial)
                else:patches.append((address&0xffffff,struct.pack('<I',initial)))
                patches.append((0x8530,struct.pack('<H',bound)))
                s=state(len(cases),entry|alias);s[57]=0x700000f0;s[15]=address-8
                cases.append(dict(state=s,steps=steps,patches=patches))
                names.append(dict(kind='region',entry=entry,address=address,initial=initial,bound=bound,steps=steps))
                expected_fast+=steps
    suite=directory/'onchip.bin';write_suite(suite,cases)
    save(directory/'fixtures.json',dict(generation=identity(generated/'driving-fast.json'),suite=identity(suite),cases=names))
    results=[]
    for budget in (1000000,17,1):
        reference=run('bootstrap-onchip-reference',mode='off',suite=suite,cycle_budget=budget)
        native=run('bootstrap-onchip-native',suite=suite,strict=True,fast='on',cycle_budget=budget)
        equal(reference,native);counter=read(native/'static-report.json')
        if counter['stop'] or counter['stale'] or counter['declined']:
            raise ValueError('On-chip fixtures did not complete natively')
        if budget==1000000 and counter['fast_instructions']<expected_fast:
            raise ValueError('Selected bootstrap operations escaped the fast path')
        results.append(dict(cycle_budget=budget,reference=compact(reference),native=compact(native)))
    rejected=[]
    for name,ccr,address in (('disabled',0,0x7e000100),('unaligned',0x20,0x7e000101)):
        s=state(0,entry|0x80000000);s[57]=0x700000f0;s[15]=address-8
        negative=directory/(name+'.bin')
        write_suite(negative,[setup(0xff00001c,ccr),dict(state=s,steps=1,patches=[(entry&0xffffff,code)])])
        path=run('bootstrap-onchip-'+name,suite=negative,strict=True,fast='on',expect_stop=True)
        counter=read(path/'static-report.json')
        if counter['native']!=1 or counter['declined']!=1 or counter['stale'] or counter['stop']['pc']!=(entry|0x80000000):
            raise ValueError('Unsafe OCR access did not stop before its effects')
        if counter['stop']['state'][:16]!=s[:16]:raise ValueError('Rejected OCR access changed registers')
        rejected.append(stopped_evidence(path))
    batch_check=None
    if counter_loops:
        s=state(0,entry|0x80000000);s[57]=0x700000f0;s[15]=0x7e000100-8
        long_case=dict(state=s,steps=3500,patches=[(entry&0xffffff,code),(0x8530,struct.pack('<H',20000))])
        setup_cases=[setup(0xff00001c,0x20),setup(0x7e000100,0)]
        long_suite=directory/'long-counter.bin';write_suite(long_suite,setup_cases+[long_case])
        reference=run('bootstrap-counter-long-reference',mode='off',suite=long_suite)
        native=run('bootstrap-counter-long-native',suite=long_suite,strict=True,fast='on')
        equal(reference,native);counter=read(native/'static-report.json')
        if counter['fast_code_checks']>=100:raise ValueError('Counter iterations were not batched')
        # Stop midway through the loop at an exact global instruction limit.
        short_suite=directory/'limited-counter-reference.bin'
        write_suite(short_suite,setup_cases+[dict(long_case,steps=14)])
        short_reference=run('bootstrap-counter-limit-reference',mode='off',suite=short_suite)
        limited=run('bootstrap-counter-limit-native',suite=long_suite,strict=True,fast='on',limit=16,expect_stop=True)
        stopped=read(limited/'static-report.json')
        if (stopped['stop']['reason']!='instruction_limit' or stopped['native']!=16
            or stopped['stop']['after_fetch'] or stopped['stop']['state']!=list(oracle(short_reference)[0][-1][0])):
            raise ValueError('Batched loop crossed the instruction limit')
        batch_check=dict(reference=compact(reference),native=compact(native),fast_code_checks=counter['fast_code_checks'],
            limited_reference=compact(short_reference),limited_native=stopped_evidence(limited))
    save(directory/'check.json',dict(passed=True,fixtures=identity(directory/'fixtures.json'),cases=len(cases),
        region_cases=sum(n['kind']=='region' for n in names),runs=results,rejected=rejected,
        counter_batch=batch_check,
        game_instruction_interpreter_fallback=0,limits=['References deliberately interpret fixture instructions.',
            'OCR writes are checked by subsequent CPU readback; ordinary RAM/hardware/timing are also compared.',
            'Fixture correctness does not establish natural-boot speed or whole-cycle acceptance.']))
    print(dict(passed=True,cases=len(cases),region_cases=sum(n['kind']=='region' for n in names),budgets=[1000000,17,1]),flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--directory',type=Path,default=ROOT/'private/recomp/static-v1/race-cycle/bootstrap-onchip-check')
    parser.add_argument('--counter-loops',action='store_true',help='Also check repeated counter loops, bound aliasing and strict instruction limits')
    args=parser.parse_args();check(args.directory.resolve(),args.counter_loops)
