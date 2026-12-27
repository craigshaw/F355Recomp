"""Exceptional single-precision operands on the observed native menu path."""
import math
import struct
from menu import DIRECTORY
from boot import run,save,state,write_suite,oracle,compact,stopped_evidence
from roots import ROOT,read,identity,jsonl
from dream_live.fp import descriptor

VALUES=(0x7f800000,0xff800000,0x7fc12345,0xffc54321,0x7f812345,0xff854321,1,0x80000001)


def check():
    lookup=dict(read(ROOT/'private/recomp/static-v1/boot/generation.json')['locations'])
    selected={}
    for pc,op in lookup.items():
        d=descriptor(op)
        if not d:continue
        kind,n,m=d
        if kind=='Binary' and n!=m:selected.setdefault(('Binary',op&15),(pc,op,d))
        elif kind=='Mac' and len({n,m,0})==3:selected.setdefault((kind,0),(pc,op,d))
        elif kind in ('Truncate','Sqrt','Rsqrt','Inner','Transform'):selected.setdefault((kind,0),(pc,op,d))
    cases=[];expected=[]
    def add(name,item,mode,updates):
        pc,op,d=item;s=state(len(cases),pc);s[57]=0x700000f0;s[66]=mode
        s[24:56]=[0x3f800000]*32
        if d[0]=='Transform':s[40:56]=[0x3f800000 if j%5==0 else 0 for j in range(16)]
        for i,v in updates:s[i]=v
        cases.append(dict(name=name,state=s,steps=1,patches=[(pc&0xffffff,struct.pack('<H',op))]))
        kind,n,m=d;want={}
        f=lambda bits:struct.unpack('<f',struct.pack('<I',bits))[0]
        if kind=='Binary' and op&15 in (4,5):
            a,b=f(s[24+n]),f(s[24+m]);want[57]=s[57]|int(a==b if op&15==4 else a>b)
        elif kind=='Truncate':
            a=f(s[24+n]);want[65]=0x80000000 if math.isnan(a) or a<=-2147483648 else 0x7fffffff if a>=2147483648 else int(a)&0xffffffff
        elif kind=='Binary' and op&15==2:
            a,b=f(s[24+n]),f(s[24+m])
            if math.isinf(a) and abs(b)==1 or math.isinf(b) and abs(a)==1:want[24+n]=0x7f800000|((s[24+n]^s[24+m])&0x80000000)
        expected.append(want)
    pairs=[(v,0x3f800000) for v in VALUES]+[(0x3f800000,v) for v in VALUES]
    pairs += [(0x7f800000,0),(0,0x7f800000),(0x7f800000,0xff800000),(0x7fc12345,0x7f854321),(0x7f812345,0x7fc54321)]
    for (kind,sub),item in selected.items():
        _,op,(_,n,m)=item
        for base_mode in (0,1,0x40000,0x40001):
            mode=base_mode|((len(cases)&1)<<21)
            if kind in ('Binary','Mac'):
                for a,b in pairs:add(f'{kind}-{sub}-{a:x}-{b:x}-{mode:x}',item,mode,[(24+n,a),(24+m,b)])
                if kind=='Mac':
                    for v in VALUES:add('Mac-fr0-special',item,mode,[(24,v)])
            elif kind in ('Truncate','Sqrt','Rsqrt'):
                for v in VALUES:add(kind+'-special',item,mode,[(24+n,v)])
            elif kind in ('Inner','Transform'):
                for v in VALUES:
                    add(kind+'-vector-special',item,mode,[(24+n,v)])
                    add(kind+'-other-special',item,mode,[(24+m if kind=='Inner' else 40,v)])
    # Reuse actual observed CPU states as well as constructed edge cases.
    reference_path=read(DIRECTORY/'reference.json')['path']
    from pathlib import Path
    for e in jsonl(Path(reference_path)/'region-events.jsonl'):
        if e['type']!='boundary':continue
        s=e['state'];pc=s[56];op=lookup.get(pc&0x1fffffff,0);d=descriptor(op)
        if not d or d[0] not in ('Binary','Mac','Truncate','Sqrt','Rsqrt','Inner','Transform') or s[66]&0x80000:continue
        if not any(v&0x7f800000==0x7f800000 or (v&0x7f800000==0 and v&0x7fffff) for v in s[24:56]):continue
        cases.append(dict(name=f'observed-{pc:x}',state=s,steps=1,patches=[(pc&0xffffff,struct.pack('<H',op))]));expected.append({})
    suite=DIRECTORY/'fp-special.bin';write_suite(suite,cases)
    reference=run('menu-fp-reference',mode='off',suite=suite)
    native=run('menu-fp-native',suite=suite,strict=True)
    a,b=oracle(reference),oracle(native)
    if a!=b:
        differences=[]
        for j,(x,y) in enumerate(zip(a[0],b[0])):
            if x!=y:differences.append(dict(index=j,name=cases[j]['name'],state=cases[j]['state'],opcode=lookup[cases[j]['state'][56]&0x1fffffff],words=[(i,hex(v),hex(w)) for i,(v,w) in enumerate(zip(x[0],y[0])) if v!=w]))
        save(DIRECTORY/'fp-differences.json',differences)
        if differences:raise ValueError('FP mismatches: '+str([(e['index'],e['name'],hex(e['state'][66]),e['words']) for e in differences[:30]]))
        raise ValueError('FP step, fault or cycle mismatch')
    for j,(row,want) in enumerate(zip(b[0],expected)):
        if row[1] or any(row[0][k]!=v for k,v in want.items()):raise ValueError('Independent FP expectation: '+cases[j]['name'])
    report=read(native/'static-report.json')
    if report['native']!=len(cases) or report['stale'] or report['declined']:raise ValueError('FP cases not entirely native')
    save(DIRECTORY/'fp-check.json',dict(passed=True,cases=len(cases),suite=identity(suite),
        reference=compact(reference),native=compact(native)))
    print(dict(passed=True,cases=len(cases)))

if __name__=='__main__':check()
