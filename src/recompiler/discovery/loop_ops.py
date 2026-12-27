"""Focused arithmetic and delay-slot oracle checks for main-image initialization."""
import random
import struct
from main_loop import DIRECTORY
from boot import run, save, state, write_suite, oracle, compact
from roots import ROOT,read,identity
from sh4 import decode,signed


def check():
    locations=read(ROOT/'private/recomp/static-v1/boot/generation.json')['locations']
    selected={}
    for pc,op in locations: selected.setdefault(decode(pc,op,host=True).kind,(pc,op))
    cases=[]; expected=[]
    rng=random.Random(355)
    kinds=('negc','shad','rotcl','rotcr','rotr','mulsw','muluw','dmulu','div0s','div1','cmpstr')
    values=(0,1,0x7fffffff,0x80000000,0xffffffff,0xffff0001)
    for kind in kinds:
        pc,op=selected[kind]; i=decode(pc,op,host=True)
        inputs=[(a,b,t,q,m) for a,b in zip(values,reversed(values)) for t in (0,1) for q in (0,1) for m in (0,1)]
        inputs += [(rng.getrandbits(32),rng.getrandbits(32),j&1,j>>1&1,j>>2&1) for j in range(24)]
        if kind=='shad': inputs=[(v,c&0xffffffff,0,0,0) for v in values for c in (0,1,31,32,33,-1,-31,-32,-33,-64)]
        for a,b,t,q,m in inputs:
            s=state(len(cases),pc); s[57]=0x700000f0|t|(q<<8)|(m<<9)
            s[i.n]=a;s[i.m]=b
            a,b=s[i.n],s[i.m];e=list(s);e[56]+=2
            def sett(v): e[57]=(e[57]&~1)|int(bool(v))
            if kind=='negc': e[i.n]=(-b-t)&0xffffffff;sett(b+t!=0)
            elif kind=='shad':
                count=signed(b,32)
                e[i.n]=((a<<(b&31)) if count>=0 else (signed(a,32)>>((-count&31) or 31)))&0xffffffff
            elif kind=='rotcl': e[i.n]=((a<<1)|t)&0xffffffff;sett(a>>31)
            elif kind in ('rotcr','rotr'): e[i.n]=(a>>1)|((t if kind=='rotcr' else a&1)<<31);sett(a&1)
            elif kind=='mulsw': e[68]=(signed(a&65535,16)*signed(b&65535,16))&0xffffffff
            elif kind=='muluw': e[68]=(a&65535)*(b&65535)
            elif kind=='dmulu': e[67]=(a*b)>>32;e[68]=(a*b)&0xffffffff
            elif kind=='div0s': e[57]=(e[57]&~0x301)|((a>>31)<<8)|((b>>31)<<9)|((a^b)>>31)
            elif kind=='div1':
                shifted=((a<<1)|t)&0xffffffff
                arithmetic=shifted-b if q==m else shifted+b
                carry=arithmetic<0 or arithmetic>0xffffffff
                newq=(a>>31)^m^int(carry)
                e[i.n]=arithmetic&0xffffffff;e[57]=(e[57]&~0x101)|(newq<<8)|int(newq==m)
            elif kind=='cmpstr': sett(any(x==y for x,y in zip(a.to_bytes(4,'little'),b.to_bytes(4,'little'))))
            cases.append(dict(name=kind,state=s,steps=1,patches=[(pc&0xffffff,struct.pack('<H',op))]))
            expected.append(e)
    # The actual boot exposed SHLD in a JSR delay slot. Exercise both signs,
    # zero and oversized counts with the real mapped branch and slot bytes.
    lookup=dict(locations)
    pc=0x0c0f9754
    op=lookup[pc+2];i=decode(pc+2,op,host=True)
    for count in (0,1,31,32,0xffffffff,0xffffffe0):
        s=state(len(cases),pc);s[i.n]=0x81234567;s[i.m]=count;s[1]=0x8c900000
        e=list(s);e[56]=s[1];e[58]=pc+4;a=s[i.n]
        e[i.n]=(a<<(count&31))&0xffffffff if not count>>31 else (a>>((-count)&31) if count&31 else 0)
        cases.append(dict(name='shld-call-slot',state=s,steps=1,patches=[(pc&0xffffff,struct.pack('<HH',0x410b,op))]));expected.append(e)
    suite=DIRECTORY/'integer-ops.bin';write_suite(suite,cases)
    reference=run('loop-integer-reference',mode='off',suite=suite)
    native=run('loop-integer-native',suite=suite,strict=True)
    result=oracle(native)
    if result!=oracle(reference): raise ValueError('Integer CPU/RAM/fault/cycle oracle mismatch')
    for index,(row,e) in enumerate(zip(result[0],expected)):
        if row[0]!=tuple(e) or row[1]: raise ValueError('Independent arithmetic expectation: '+str(index)+' '+cases[index]['name'])
    report=read(native/'static-report.json')
    if report['stale'] or report['declined'] or report['native']!=len(cases)+6: raise ValueError('Not entirely native')
    save(DIRECTORY/'integer-check.json',dict(passed=True,cases=len(cases),suite=identity(suite),reference=compact(reference),native=compact(native)))
    print(dict(passed=True,cases=len(cases)))


if __name__=='__main__': check()
