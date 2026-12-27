"""Floating-point kernel admission metadata and pinned external compilation."""
import hashlib
import json
from pathlib import Path
import subprocess

PIN='51a148c7bf9191fa8593e707c4996cf887076b33'

def descriptor(op):
    n=(op>>8)&15; m=(op>>4)&15
    # kind, n, m: the live adapter uses this only for guards and memory bounds.
    # Arithmetic is emitted by dream-recomp, never interpreted by this metadata.
    if op>>12==15:
        low=op&15
        names={0:'Binary',1:'Binary',2:'Binary',3:'Binary',4:'Binary',5:'Binary',
               6:'LoadIndex',7:'StoreIndex',8:'Load',9:'LoadPost',10:'Store',11:'StorePre',12:'Move',14:'Mac'}
        if low in names: return names[low],n,m
        exact={0x0d:'Fsts',0x1d:'Flds',0x2d:'Float',0x3d:'Truncate',0x4d:'Bits',0x5d:'Bits',
               0x6d:'Sqrt',0x7d:'Rsqrt',0x8d:'Constant',0x9d:'Constant',0xad:'ConvertDouble',0xbd:'ConvertSingle'}
        if op&255 in exact:
            if op&255 in (0xad,0xbd) and n&1: return None
            return exact[op&255],n,m
        if op&0xf1ff==0xf0fd: return 'SinCos',n&14,0
        if op&0xf0ff==0xf0ed: return 'Inner',n&12,(n&3)*4
        if op&0xf3ff==0xf1fd: return 'Transform',n&12,0
    if op&0xf0ff==0x005a: return 'FpulToReg',n,0
    if op&0xf0ff==0x405a: return 'RegToFpul',n,0
    if op&0xf0ff==0x4052: return 'FpulStore',n,0
    if op&0xf0ff==0x4056: return 'FpulLoad',n,0
    return None

def emit_kernels(ops,output,emitter,source_name):
    """Run the pinned emitter without the research host's adapter functions."""
    if not ops: raise ValueError('No external FP kernels requested')
    root=Path(__file__).resolve().parents[3]/'third_party/dream-recomp'
    args=['git','-c',f'safe.directory={root.as_posix()}','-C',str(root)]
    if subprocess.check_output([*args,'rev-parse','HEAD'],text=True).strip()!=PIN: raise ValueError('Wrong external compiler revision')
    subprocess.run([*args,'diff','--quiet','HEAD','--'],check=True)
    (output/'fp-opcodes.txt').write_text('\n'.join(f'{op:04x}' for op in ops)+'\n')
    source=output/source_name
    result=subprocess.run([str(emitter.resolve()),str(output/'fp-opcodes.txt'),str(source)],capture_output=True,text=True,check=True)
    return source, json.loads(result.stdout), root


def generate(ops,output,emitter,source_name='fp-generated.cpp'):
    ops=sorted(op for op in ops if descriptor(op))
    source, emission, root = emit_kernels(ops,output,emitter,source_name)
    upstream_hash=hashlib.sha256(source.read_bytes()).hexdigest()
    wrappers=['\n#include "debug/f355_fp.h"','namespace f355aot {']
    for op in ops:
        kind,n,m=descriptor(op)
        wrappers.append(f'Result fp_{op:04x}(State& s,Memory& mem,bool) {{ return f355fp::execute(s,mem,dream::gen::f355_fp_{op:04x},{{f355fp::Kind::{kind},{n},{m}}}); }}')
    wrappers.append('}\n')
    with source.open('a') as f: f.write('\n'.join(wrappers))
    report=dict(upstream=PIN,kernels=len(ops),opcode_list=ops,emitter_sha256=hashlib.sha256(emitter.read_bytes()).hexdigest(),
                upstream_generated_sha256=upstream_hash,generated_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
                emission=emission,runtime_root=str(root.resolve()))
    (output/'fp.json').write_text(json.dumps(report,indent=2)+'\n')
    return report
