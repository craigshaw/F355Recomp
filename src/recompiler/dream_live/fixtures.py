"""Deterministic FP mode, numerical, memory, code-guard and fault fixtures."""
import argparse
import contextlib
import io
import itertools
import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from prepare import state
from protocol import write_suite
from check_live import compare,digest,read
from dream_live.fp import descriptor

def prepare(output):
    cases=[]
    def add(name,ops,mode=0x40001,updates=None,patches=(),native=True,steps=None,exception=None):
        pc=0x8cd00000+len(cases)*0x20
        s=state(len(cases),pc); s[58]=0x8cffee00; s[66]=mode
        for j in range(16): s[j]=0x8c800100+j*0x80
        for j in range(32): s[24+j]=struct.unpack('<I',struct.pack('<f',(-1 if j&1 else 1)*(j+1)/8))[0]
        s[65]=0x3f900000
        for index,value in (updates or {}).items(): s[index]=value&0xffffffff
        source=struct.pack('<'+'H'*len(ops),*ops)
        cases.append(dict(name=name,pc=pc,source_hex=source.hex(),steps=steps or len(ops),state=s,
                          patches=[(pc&0xffffff,source),(0x800000,bytes(range(256))*16),*patches],
                          expected_external=native,expected_exception=exception))
    # Arithmetic register aliases, even/odd FP pairs and front/back pair moves.
    ops=[0xf000|(n<<8)|(m<<4)|low for low in range(13) for n,m in ((2,4),(3,5),(0,0),(15,14))]
    ops += [0xf24e,0xf00e,0xfffe]
    ops += [0xf000|(n<<8)|low for low in (0x0d,0x1d,0x2d,0x3d,0x4d,0x5d,0x6d,0x7d,0x8d,0x9d,0xad,0xbd) for n in (2,3,14)]
    ops += [0xf0fd,0xfefd,0xf4ed,0xf5ed,0xf1fd,0xfdfd,0x025a,0x005a,0x425a,0x405a,0x4252,0x4256]
    pr0={'Mac','Rsqrt','Constant','SinCos','Inner','Transform'}
    for op in sorted(set(ops)):
        supported=descriptor(op) is not None
        kind,n,m=descriptor(op) or descriptor(op&~0x100)
        for pr,sz,dn,rm in itertools.product((0,1),repeat=4):
            mode=(pr<<19)|(sz<<20)|(dn<<18)|rm
            # Toggle the logical bank flag while supplying the active banks in
            # the protocol, just as Flycast's context does after an FR switch.
            if (n+rm+dn)&1: mode|=1<<21
            updates={}
            if kind in ('LoadIndex','StoreIndex'):
                base=m if kind=='LoadIndex' else n
                updates[0]=0x46400040 if base==0 else 0x20
            native=supported and not((pr and kind in pr0) or (not pr and kind in ('ConvertDouble','ConvertSingle'))
                                     or (pr and kind=='Bits' and m==5 and n&1))
            add(f'mode-{op:04x}-{mode:06x}',[op,0x0009],mode,updates,native=native)
    # Valid finite edge values exercise overflow, cancellation, signed zero,
    # subnormal results, FMAC fusion and integer-conversion boundaries.
    values=[0,0x80000000,0x00800000,0x80800000,0x3f800001,0xbf800000,0x7f7fffff,0xff7fffff,
            0x4effffff,0x4f000000,0xcf000000,0xcf000001]
    for op in (0xf240,0xf241,0xf242,0xf243,0xf244,0xf245,0xf24e,0xf23d,0xf26d,0xf27d):
        for i,bits in enumerate(values):
            for mode in (0,1,0x40000,0x40001):
                add(f'finite-{op:04x}-{bits:08x}-{mode:x}',[op,0x0009],mode,{26:bits,28:values[(i+3)%len(values)],24:0x3f800001})
    for bits in (0x7fc12345,0x7f812345,0x7f800000,0xff800000,1,0x80000001):
        add(f'special-single-{bits:08x}',[0xf240,0x0009],updates={26:bits},native=False)
        add(f'raw-move-{bits:08x}',[0xf24c,0x0009],updates={28:bits})
    for high,low in ((0x7ff81234,0x56789abc),(0x7ff00000,0),(0,1)):
        add(f'special-double-{high:x}-{low:x}',[0xf240,0x0009],0xc0001,{26:high,27:low},native=False)
    add('unused-nan-register',[0xf240,0x0009],updates={38:0x7fc12345})
    add('special-conversion-fpul',[0xf2ad,0x0009],0xc0001,{65:0x7fc12345},native=False)
    add('special-matrix',[0xf1fd,0x0009],updates={40:0x7fc12345},native=False)
    # Memory aliases, pair ordering and pair preflight. Guard failures must leave
    # native state untouched before the original instruction executes once.
    for sz in (0,1):
        for alias in (0x0c000000,0x8c000000,0xac000000):
            for op in (0xf248,0xf249,0xf24a,0xf24b,0xf358,0xf35a):
                add(f'alias-{op:04x}-{alias:x}-sz{sz}',[op,0x0009],0x40001|(sz<<20),
                    {2:alias+0x800100,3:alias+0x800100,4:alias+0x800100,5:alias+0x800100})
    add('pair-alignment-fallback',[0xf248,0x0009],0x140001,{4:0x8c800104},native=False)
    add('mirror-prestore-fallback',[0xf24b,0x0009],updates={2:0x8d800104},native=False)
    add('disabled-ocr-fallback',[0xf24a,0x0009],updates={2:0x7c000040},native=False)
    # Enable OCR through the original CCR handler, test both pair halves, disable.
    add('enabled-ocr-pair',[0x2342,0xf56a,0xf758,0x23b2],0x140001,
        {3:0xff00001c,4:0x20,5:0x7c000040,11:0},native=None)
    # Live mode changes remain original instructions; following kernels must see
    # current SZ/FR/PR and host rounding, not a cached entry-mode assumption.
    add('live-size-switch',[0xf248,0xf3fd,0xf358,0xf3fd,0xf648],native=None)
    add('live-bank-switch',[0xf24c,0xfbfd,0xf64c,0xfbfd,0xf84c],native=None)
    add('live-precision-switch',[0x416a,0xf240,0x436a,0xf240],updates={1:0xc0001,3:0x40000},native=None)
    add('live-fpul-transfers',[0x425a,0xf22d,0xf23d,0x035a,0x4452,0x4456],native=None)
    add('fpu-disabled',[0xf240,0x0009],updates={57:0x700083f2},native=False,exception=0x800)
    add('fpu-disabled-slot',[0xb004,0xf24a],updates={57:0x700083f2},native=False,steps=1,exception=0x820)
    add('native-fp-slot',[0xb004,0xf240],native=None,steps=1)
    add('native-fp-store-slot',[0xb004,0xf24b],native=None,steps=1)
    # A native integer store changes the following FP opcode after generation.
    pc=0x8cd00000+len(cases)*0x20
    add('changed-fp-code',[0x2121,0xf240,0x0009],updates={1:pc+2,2:0xf241},native=False)
    # Reuse admitted PC/opcode pairs with FD set. Exception/state comparison
    # verifies these without relying on counters aggregated at the shared PC.
    for op in (0x025a,0x425a,0x4252,0x4256):
        original=next(c for c in cases if c['source_hex'].startswith(struct.pack('<H',op).hex()))
        fault=dict(original); fault['state']=list(original['state']); fault['state'][57]|=0x8000
        fault.update(name=f'fpul-disabled-{op:04x}',expected_external=None,expected_exception=0x800)
        cases.append(fault)
    output.mkdir(parents=True,exist_ok=False)
    write_suite(output/'suite.bin',cases)
    (output/'suite.json').write_text(json.dumps(dict(schema=1,kind='external-fp',suite_sha256=digest(output/'suite.bin'),
        cases=[{k:v for k,v in c.items() if k!='patches'} for c in cases]),indent=2)+'\n')
    print(f'Prepared {len(cases)} FP cases in {output}')

def validate(suite,reference,hybrid):
    compare(suite,reference,hybrid)
    meta=read(suite/'suite.json'); report=read(hybrid/'aot-report.json')
    executed={(pc,op):count for pc,op,count in report['executed_entries']}
    native_cases=0
    for c in meta['cases']:
        expectation=c['expected_external']
        if expectation is None: continue
        # The first opcode is FP in the mode/value tests. The changed-code case
        # deliberately has an integer writer first and no FP execution candidate.
        offset=2 if c['name']=='changed-fp-code' else 0
        op=int.from_bytes(bytes.fromhex(c['source_hex'])[offset:offset+2],'little')
        if c.get('expected_exception')==0x820: offset=2; op=0xf24a
        actual=executed.get(((c['pc']+offset)&0x1fffffff,op),0)>0
        if actual!=expectation: raise ValueError(f"Native admission differed in {c['name']}: {actual}")
        native_cases+=actual
    for reason in ('fp_mode','fp_special_value','memory_address','changed_opcode'):
        if not report['fallback'][reason]: raise ValueError(f'FP guard untested: {reason}')
    if report['mode']=='shadow' and report['external_fp_verified']!=report['external_fp_applied']: raise ValueError('Unverified external FP execution')
    result=dict(passed=True,cases=len(meta['cases']),native_cases=native_cases,external_applied=report['external_fp_applied'],
                external_verified=report['external_fp_verified'],reference=str(reference.resolve()),hybrid=str(hybrid.resolve()))
    (hybrid/'fp-validation.json').write_text(json.dumps(result,indent=2)+'\n'); print(json.dumps(result,indent=2))

def check(suite,reference,hybrid):
    """Require rejection of missing native evidence and an upper-half pair write."""
    with contextlib.redirect_stdout(io.StringIO()): validate(suite,reference,hybrid)
    meta=read(suite/'suite.json')
    def unverified(path):
        data=read(path); data['external_fp_verified']-=1; path.write_text(json.dumps(data))
    def missing_admission(path):
        data=read(path)
        case=next(c for c in meta['cases'] if c['expected_external'] is True)
        key=[case['pc']&0x1fffffff,int.from_bytes(bytes.fromhex(case['source_hex'])[:2],'little')]
        entry=next(e for e in data['executed_entries'] if e[:2]==key)
        entry[0]=0x0cfffffe  # Preserve accounting while removing the required PC.
        path.write_text(json.dumps(data))
    def upper_pair(path):
        target=next(i for i,c in enumerate(meta['cases']) if c['name']=='alias-f24a-8c000000-sz1')
        data=bytearray(path.read_bytes()); cursor=12
        for i in range(len(meta['cases'])):
            cursor+=4+69*4
            count=struct.unpack_from('<I',data,cursor)[0]; cursor+=4
            for j in range(count):
                if i==target and struct.unpack_from('<I',data,cursor)[0]==0x800104:
                    data[cursor+4]^=1; path.write_bytes(data); return
                cursor+=5
        raise ValueError('Missing upper-half store byte in valid reference evidence')
    corruptions=[('unverified external kernel','aot-report.json',unverified),
                 ('missing native admission','aot-report.json',missing_admission),
                 ('upper-half pair store','oracle-results.bin',upper_pair)]
    rejected=[]
    for name,file,mutate in corruptions:
        with tempfile.TemporaryDirectory(prefix='fp-negative-',dir=hybrid.parent) as temp:
            run=Path(temp)
            for f in ('run.json','process-exit.json','flycast.log','aot-report.json',
                      'oracle-results.bin','oracle-timing.json','oracle-exceptions.json'):
                shutil.copy2(hybrid/f,run/f)
            mutate(run/file)
            try:
                with contextlib.redirect_stdout(io.StringIO()): validate(suite,reference,run)
            except ValueError as error: rejected.append(dict(check=name,error=str(error)))
            else: raise ValueError(f'FP validator accepted corruption: {name}')
    (hybrid/'fp-negative-checks.json').write_text(json.dumps(dict(passed=True,rejected=rejected),indent=2)+'\n')
    print(f'{len(rejected)} external FP corruption checks passed')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__); sub=p.add_subparsers(dest='command',required=True)
    s=sub.add_parser('prepare'); s.add_argument('output',type=Path)
    for command in ('compare','check'):
        s=sub.add_parser(command)
        for name in ('suite','reference','hybrid'): s.add_argument(name,type=Path)
    a=p.parse_args()
    if a.command=='prepare': prepare(a.output)
    elif a.command=='compare': validate(a.suite,a.reference,a.hybrid)
    else: check(a.suite,a.reference,a.hybrid)
