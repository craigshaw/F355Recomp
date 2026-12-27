"""Adversarial multi-block unit fixtures and same-build dispatch comparison."""
import argparse
import json
from pathlib import Path
import struct
from check_live import compare,read,digest,report
from prepare import state
from protocol import write_suite


def prepare(output):
    cases=[]
    def add(name,ops,steps,alias=0x8c000000,regs=None,expected=None,hints=(),exception=None):
        pc=alias+0xe00000+len(cases)*0x100
        s=state(0,pc)
        for i,v in (regs or {}).items(): s[i]=v&0xffffffff
        source=struct.pack('<'+'H'*len(ops),*ops)
        cases.append(dict(name=name,pc=pc,source_hex=source.hex(),steps=steps,state=s,
            expected_registers={str(k):v for k,v in (expected or {}).items()},expected_exception=exception,
            unit_hints=[[pc+2*src,ops[src],pc+2*dst] for src,dst in hints],
            patches=[(pc&0xffffff,source)]))
        return pc
    for alias in (0x0c000000,0x8c000000,0xac000000):
        for stop in (7,18,20):
            # Enter, cross the backward edge repeatedly, and stop mid-unit.
            add(f'unit-loop-{alias:x}-steps{stop}',[0xe100,0xe206,0x7101,0x4210,0x8bfc,0x0009],stop,alias)
        ops=[0xe100,0xb005,0x7101,0x7102,0xa006,0x7104,9,9,0x7108,0x000b,0x7110,9,0x7120,9]
        add(f'unit-static-call-{alias:x}',ops,8,alias,expected={1:63},hints=[(9,3)])
        pc=alias+0xe00000+len(cases)*0x100
        indirect=list(ops); indirect[1]=0x430b
        add(f'unit-indirect-call-{alias:x}',indirect,8,alias,{3:pc+16},expected={1:63},hints=[(1,8),(9,3)])
        # Hint one callee, actually call another. The resulting guest PC wins.
        unknown=indirect+[0x7140,0x000b,0x7180]
        pc=alias+0xe00000+len(cases)*0x100
        add(f'unit-unseen-callee-{alias:x}',unknown,8,alias,{3:pc+28},expected={1:0xffffffe7},hints=[(1,8),(9,3)])
        pc=alias+0xe00000+len(cases)*0x100
        add(f'unit-modified-target-{alias:x}',[0x2121,0xa001,9,9,0xe401,0x7401,9],5,alias,
            {1:pc+8,2:0xe407},expected={4:8})
    # The taken branch executes its slot once. The next unit member must see FD.
    add('unit-fpu-disabled-after-slot',[0xa002,0x430e,9,9,0xf240,9],2,
        regs={3:0x700083f2},exception=0x800)
    # Combined integer/FP loop; mode and arithmetic still use the original cycles.
    add('unit-fp-loop',[0xf09d,0xf28d,0xe206,0xf200,0x4210,0x8bfc,9],22)
    # A long linear unit must retain a shared instruction budget across old blocks.
    add('unit-linear-budget',[0x7101]*100,85,regs={1:0},expected={1:85})
    output.mkdir(parents=True,exist_ok=False)
    write_suite(output/'suite.bin',cases)
    (output/'suite.json').write_text(json.dumps(dict(schema=1,suite_sha256=digest(output/'suite.bin'),
        cases=[{k:v for k,v in c.items() if k!='patches'} for c in cases]),indent=2)+'\n')
    print(f'Prepared {len(cases)} native unit cases: {output}')


def validate(suite,reference,hybrid):
    compare(suite,reference,hybrid)
    a=report(hybrid); timing=read(hybrid/'oracle-timing.json')
    if a['units_enabled'] and a['blocks_enabled'] and timing['initial_cycles']>1 and not a['direct_links']:
        raise ValueError('No direct native unit edges executed')
    if (not a['units_enabled'] or not a['blocks_enabled']) and a['direct_links']:
        raise ValueError('Disabled units executed direct links')
    if a['unit_calls']+a['direct_links']!=a['block_calls']:
        raise ValueError('Native unit accounting differs')
    if not a['fallback']['changed_opcode']: raise ValueError('Unit target code guard untested')
    result=dict(passed=True,cases=len(read(suite/'suite.json')['cases']),mode=a['mode'],
        cycles=timing['initial_cycles'],unit_calls=a['unit_calls'],direct_links=a['direct_links'])
    (hybrid/'unit-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(result,indent=2))


def benchmark(enabled,disabled,output):
    runs={'units':enabled,'blocks':disabled}; stats={k:report(p) for k,p in runs.items()}
    meta={k:read(p/'run.json') for k,p in runs.items()}; metrics={k:read(p/'metrics.json') for k,p in runs.items()}
    for field in ('executable_sha256','aot_source_sha256','fp_source_sha256','disc_sha256','initial_vmus','frame_limit','aot_mode','aot_blocks'):
        if meta['units'][field]!=meta['blocks'][field]: raise ValueError(f'Unit benchmark inputs differ: {field}')
    if meta['units']['aot_mode']!='commit' or meta['units']['aot_blocks']!='on': raise ValueError('Wrong benchmark mode')
    if not stats['units']['units_enabled'] or stats['blocks']['units_enabled']: raise ValueError('Wrong unit switches')
    if not stats['units']['direct_links'] or stats['blocks']['direct_links']: raise ValueError('Wrong direct-link activity')
    for field in ('frames','disc_reads','disc_sectors','disc_request_fingerprint'):
        if metrics['units'][field]!=metrics['blocks'][field]: raise ValueError(f'Unit benchmark activity differs: {field}')
    if metrics['units']['frames']!=meta['units']['frame_limit']: raise ValueError('Incomplete unit boot')
    result=dict(passed=True,runs={k:str(p.resolve()) for k,p in runs.items()},metrics=metrics,
        direct_links=stats['units']['direct_links'],unit_calls=stats['units']['unit_calls'],
        wall_reduction_percent=100*(1-metrics['units']['wall_seconds']/metrics['blocks']['wall_seconds']),
        limits=['Independent bounded boots; not deterministic gameplay or a statistical performance claim.'])
    output.write_text(json.dumps(result,indent=2)+'\n'); print(json.dumps(result,indent=2))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__); sub=p.add_subparsers(dest='command',required=True)
    s=sub.add_parser('prepare'); s.add_argument('output',type=Path)
    s=sub.add_parser('compare')
    for name in ('suite','reference','hybrid'): s.add_argument(name,type=Path)
    s=sub.add_parser('benchmark')
    for name in ('enabled','disabled','output'): s.add_argument(name,type=Path)
    a=p.parse_args()
    if a.command=='prepare': prepare(a.output)
    elif a.command=='compare': validate(a.suite,a.reference,a.hybrid)
    else: benchmark(a.enabled,a.disabled,a.output)
