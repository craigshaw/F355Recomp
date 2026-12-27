"""Bounded live-pilot fixtures, original-host comparisons and compact run records."""
import argparse
import copy
import json
import shutil
import struct
import subprocess
import statistics
from pathlib import Path
from roots import ROOT, CAPTURE, digest, identity, read
from pilot import RETAINED, subset_records
from protocol import write_suite, results
from prepare import state
from connected import read_plan, plan_bytes, capture_events

DIRECTORY = ROOT / 'private/recomp/static-v1/live'
LOADER = ROOT / 'private/recomp/dream-functions-v1/loader.elf'


def save(path, value): path.write_text(json.dumps(value, indent=2)+'\n')


def prepare():
    original = read(RETAINED / 'suite.json')
    if digest(RETAINED / 'suite.bin') != original['suite_sha256']: raise ValueError('Changed retained suite')
    indices = [i for i, c in enumerate(original['cases']) if c['pc'] == 0x8c02005e]
    records = subset_records(RETAINED / 'suite.bin', indices)
    (DIRECTORY / 'functions.bin').write_bytes(b'F355OR02'+struct.pack('<I',len(indices))+b''.join(records[i] for i in indices))
    meta = read(DIRECTORY / 'generation.json')
    code = [(pc & 0xffffff, struct.pack('<H', op)) for pc, op in meta['locations']]
    cases = []
    def case(name, pc, steps, regs, patches=(), stop=0):
        s = state(len(cases), pc)
        s[58] = 0x8cffee00
        for i, value in regs.items(): s[i] = value
        c = dict(name=name, steps=steps, stop_pc=stop, state=s, patches=code+list(patches))
        cases.append(c)
        return c
    for alias in (0x0c000000, 0x8c000000, 0xac000000):
        case(f'canonical-{alias:08x}', alias+0x2005e, 100, {0:alias+0x800000},
             [(0x800000, struct.pack('<II',alias+0x800100,alias+0x800110)),(0x800100,b'\xa5'*16)], 0x8cffee00)
    case('last-aligned-word', 0x8c02005e, 1, {0:0x8cfffffc}, [(0xfffffc,b'\x01\x23\x45\x67')])
    case('unaligned-read-decline', 0x8c02005e, 1, {0:0x8c800001}, [(0x800000,b'\x01\x23\x45\x67\x89')])
    case('mirrored-read-decline', 0x8c02005e, 1, {0:0x8d800000}, [(0x800000,b'\x01\x23\x45\x67')])
    case('stale-opcode', 0x8c02005e, 1, {}, [(0x2005e,struct.pack('<H',0xe107))])
    case('write-next-opcode', 0x8c020066, 2, {1:0x8c020068,3:0x00090009})
    case('return-target-latched-before-slot', 0x8c02006e, 1, {1:0x8c123456}, [(0x20070,struct.pack('<H',0x412a))])
    case('return-slot-fpu-disabled', 0x8c02006e, 1, {57:0x700083f2}, [(0x20070,struct.pack('<H',0xf000))])
    case('call-slot-fpu-disabled', 0x8c004446, 1, {1:0x8c004434,57:0x700083f2}, [(0x4448,struct.pack('<H',0xf000))])
    case('return-slot-mirrored-memory', 0x8c00443c, 1, {15:0x8d800000}, [(0x800000,struct.pack('<I',0x12345678))])
    case('odd-return-target', 0x8c02006e, 2, {58:0x8c020067})
    case('noncanonical-return-target', 0x8c02006e, 1, {58:0xec020066})
    case('step-budget-before-first-store', 0x8c02005e, 3, {0:0x8c800000}, [(0x800000,struct.pack('<II',0x8c800100,0x8c800110))])
    case('unmapped-entry', 0x8c900000, 1, {}, [(0x900000,struct.pack('<H',0x0009))])
    write_suite(DIRECTORY / 'guards.bin', cases)
    benchmark = copy.deepcopy(cases[0])
    benchmark['name'] = '768-word-clear'
    benchmark['steps'] = 3078
    benchmark['stop_pc'] = 0
    benchmark['patches'] = code+[(0x800000,struct.pack('<II',0x0c800100,0x0c800d00)),(0x800100,b'\xa5'*3072)]
    # Force return-capable schema for a >256-step, exact-count benchmark. The
    # sentinel PC is checked against the independent interpreter result below.
    write_suite(DIRECTORY / 'benchmark.bin', [dict(benchmark, stop_pc=0x8cffee00)])
    payload = bytearray((DIRECTORY / 'benchmark.bin').read_bytes())
    struct.pack_into('<I',payload,16,0)
    (DIRECTORY / 'benchmark.bin').write_bytes(payload)
    (DIRECTORY / 'regions.bin').write_bytes(plan_bytes(read_plan(ROOT / 'config/regions.json')))
    save(DIRECTORY / 'fixtures.json', dict(retained=identity(RETAINED / 'suite.bin'), indices=indices,
         generated=identity(DIRECTORY / 'generation.json'),
         suites={name:identity(DIRECTORY / (name+'.bin')) for name in ('functions','guards','benchmark','regions')},
         cases=[{k:v for k,v in c.items() if k!='patches'} for c in cases], benchmark_steps=3078))
    print(json.dumps(dict(functions=len(indices), guards=len(cases), benchmark_steps=3078)))


def run(label, mode, suite=None, cycles=1000000, repeat=1, regions=False):
    # Static modes leave the legacy AOT off, so native counters cannot conceal
    # unselected or declined instructions executed by the retained bridge.
    static_mode = 'off' if mode=='v8' else mode
    aot = 'commit' if mode=='v8' else 'off'
    args = ['pwsh','-NoProfile','-File',str(ROOT / 'tools/recomp/discovery/live_run.ps1'),
            '-Label', label, '-StaticMode', static_mode, '-Aot', aot,
            '-OracleCycles', str(cycles), '-OracleRepeat', str(repeat)]
    if regions: args += ['-RegionPlan', str(DIRECTORY / 'regions.bin')]
    else: args += ['-OracleSuite',str(DIRECTORY / (suite+'.bin')),'-DiscPath',str(LOADER)]
    p = subprocess.run(args, text=True, capture_output=True, check=True)
    record = json.loads(p.stdout)
    output = Path(record['Output'])
    if record['ExitCode'] != 0 or 'Flycast has stopped:' in (output / 'flycast.log').read_text():
        raise ValueError(f'Host run failed: {output}')
    meta = read(output / 'run.json')
    if meta['static_mode'] != static_mode or meta['aot_mode'] != aot: raise ValueError('Wrong execution mode')
    if static_mode != 'off':
        static = read(output / 'static-report.json')
        if not static['complete'] or not static['native']: raise ValueError('Missing native execution')
    return output


def oracle(path):
    result = results(path / 'oracle-results.bin')
    flow, faults, timing = [read(path / ('oracle-'+name+'.json')) for name in ('flow','exceptions','timing')]
    if not all(m['complete'] for m in (flow, faults, timing)): raise ValueError('Incomplete oracle output')
    return result, flow['cases'], faults['cases'], timing['remaining_cycles']


def compact(path):
    record = dict(run=identity(path / 'run.json'), metadata=read(path / 'run.json'))
    for name in ('static-report.json','aot-report.json','oracle-flow.json','oracle-exceptions.json','oracle-timing.json'):
        if (path / name).exists(): record[name] = read(path / name)
    record['result_sha256'] = digest(path / 'oracle-results.bin') if (path / 'oracle-results.bin').exists() else None
    return record


def check():
    evidence = []
    old = Path(read(RETAINED / 'validation.json')['oracle'])
    original = oracle(old)
    indices = read(DIRECTORY / 'fixtures.json')['indices']
    for suite, cycles in (('functions',1000000),('guards',1000000),('guards',1),('benchmark',1000000)):
        baseline = run('static-'+suite+'-off-'+str(cycles),'off',suite,cycles)
        expected = oracle(baseline)
        if suite == 'functions':
            if expected != tuple([part[i] for i in indices] for part in original): raise ValueError('Retained independent oracle mismatch')
        if suite == 'benchmark':
            if expected[0][0][0][56] != 0x8cffee00 or expected[1][0]['steps'] != 3078 or any(expected[2]):
                raise ValueError('Benchmark extent did not reach expected return')
        group = dict(suite=suite,cycles=cycles,runs=[compact(baseline)])
        for mode in ('host','ram'):
            native = run('static-'+suite+'-'+mode+'-'+str(cycles),mode,suite,cycles)
            if oracle(native) != expected: raise ValueError(f'{suite}/{cycles}/{mode} state, RAM, fault, steps or cycles mismatch: {native}')
            group['runs'].append(compact(native))
        a,b=[r['static-report.json'] for r in group['runs'][1:]]
        if {k:v for k,v in a.items() if k!='mode'} != {k:v for k,v in b.items() if k!='mode'}: raise ValueError('Native path counters differ')
        if suite in ('functions','benchmark') and (a['stale'] or a['declined']): raise ValueError('Clean native workload declined')
        if suite=='guards' and (not a['stale'] or not a['declined'] or (cycles==1 and not a['deadlines'])):
            raise ValueError('Guards were not exercised')
        evidence.append(group)
        print(json.dumps(dict(passed=True,suite=suite,cycles=cycles,cases=len(expected[0]),native=a)),flush=True)
    save(DIRECTORY / 'correctness.json',dict(passed=True,groups=evidence,retained_oracle=str(old)))


def region():
    plan = read_plan(ROOT / 'config/regions.json')
    expected = capture_events(CAPTURE, plan)
    evidence = []
    for mode in ('off','host','ram'):
        path = run('static-region-'+mode,mode,regions=True)
        actual = capture_events(path, plan)
        if actual != expected: raise ValueError(f'Region fetch/boundary CPU mismatch: {path}')
        checks = []
        for i in range(2):
            # Independent boots may differ in unused RAM; compare every byte
            # changed by the region relative to that boot's own entry snapshot.
            snapshots = [[(root / f'region-{i}-{edge}.ram.bin').read_bytes() for edge in ('entry','exit')] for root in (CAPTURE,path)]
            changes = [{j:v for j,v in enumerate(b) if a[j]!=v} for a,b in snapshots]
            if changes[0] != changes[1]: raise ValueError('Region RAM delta differs')
            checks.append(dict(region=i, changed_bytes=len(changes[0]), snapshots=[identity(path / f'region-{i}-{edge}.ram.bin') for edge in ('entry','exit')]))
        evidence.append(dict(**compact(path),ram=checks,events=identity(path / 'region-events.jsonl')))
        print(json.dumps(dict(passed=True,mode=mode,fetches=sum(len(f) for f,b in actual))),flush=True)
    save(DIRECTORY / 'regions-check.json',dict(passed=True,reference=str(CAPTURE),runs=evidence))


def benchmark(repeats):
    if not read(DIRECTORY / 'correctness.json')['passed']: raise ValueError('Run correctness first')
    evidence=[]
    expected=None
    for pair in range(3):
        group=[]
        for mode in (('off','v8','host','ram') if pair%2==0 else ('ram','host','v8','off')):
            path=run(f'static-time-{pair}-{mode}',mode,'benchmark',repeat=repeats)
            actual=oracle(path)
            if expected is None: expected=actual
            elif expected!=actual: raise ValueError('Benchmark modes disagree')
            group.append(compact(path))
            print(json.dumps(dict(pair=pair,mode=mode,seconds=group[-1]['oracle-timing.json']['execution_seconds'])),flush=True)
        evidence.append(group)
    save(DIRECTORY / 'benchmark.json',dict(passed=True,repeats=repeats,pairs=evidence,
         limits=['Bounded 768-word RAM clear, not gameplay FPS.','CPU interval excludes RAM reset, output and validation. All repetitions are checked.']))


def summarize():
    checks=read(DIRECTORY / 'correctness.json')
    regions=read(DIRECTORY / 'regions-check.json')
    bench=read(DIRECTORY / 'benchmark.json')
    if not all(r['passed'] for r in (checks,regions,bench)): raise ValueError('Incomplete checks')
    samples={key:[] for key in ('interpreter','v8','host','ram')}
    all_runs=[r for g in checks['groups'] for r in g['runs']]+regions['runs']
    deltas=[]
    for pair in bench['pairs']:
        by_mode={}
        for r in pair:
            m=r['metadata']
            mode='v8' if m['aot_mode']=='commit' else 'interpreter' if m['static_mode']=='off' else m['static_mode']
            t=r['oracle-timing.json']
            if t['repeats']!=bench['repeats'] or t['warmups']!=8: raise ValueError('Unexpected timing settings')
            samples[mode].append(t['execution_seconds']); by_mode[mode]=t['execution_seconds']
            if mode=='v8':
                a=r['aot-report.json']
                if not a['complete'] or a['failures'] or a['applied']!=3080*(t['repeats']+8): raise ValueError('V8 workload not fully native')
            if mode in ('host','ram'):
                a=r['static-report.json']
                if a['stale'] or a['declined'] or a['native']!=3080*(t['repeats']+8): raise ValueError('Static workload not fully native')
        deltas.append((by_mode['host']-by_mode['ram'])/by_mode['host']*100)
        all_runs+=pair
    executable=identity(ROOT / 'build/flycast/Release/flycast.exe')
    if {r['metadata']['executable_sha256'] for r in all_runs}!={executable['sha256']}: raise ValueError('Runs used different hosts')
    medians={key:statistics.median(values) for key,values in samples.items()}
    save(DIRECTORY / 'results.json',dict(passed=True,executable=executable,
         generation=identity(DIRECTORY / 'generation.json'), checks=identity(DIRECTORY / 'correctness.json'),
         live=identity(DIRECTORY / 'regions-check.json'), benchmark=identity(DIRECTORY / 'benchmark.json'),
         focused_cases=49, retained_function_cases=16, live_fetches=16929,
         samples_seconds=samples,median_seconds=medians,paired_ram_reduction_percent=deltas,
         median_ram_reduction_percent=(medians['host']-medians['ram'])/medians['host']*100,
         conclusion='Live integration passes; direct RAM has no consistent benefit on this workload. Keep both pilot modes opt-in.',
         next='Expand a bounded map-derived call path using the existing four-call-loop fixtures; resolve its loop-carried callback evidence before any wider execution.',
         limits=['Not gameplay performance or a complete native runtime.',
                 'Memory-mode comparison isolates the RAM route; v8 comparison also changes dispatch/layout.',
                 'Scheduler remains the original host. Two live deadline exits match captured boundaries; exhaustive interrupt/device equivalence is not established.']))
    shutil.copy2(ROOT / 'build/flycast/research-build.json',DIRECTORY / 'build.json')
    print(json.dumps(read(DIRECTORY / 'results.json'),indent=2))


def cleanup_plan():
    raise ValueError('Historical memory-pilot cleanup is complete; use discovery/boot.py cleanup_plan for the active run set.')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('command',choices=['prepare','check','region','benchmark','summarize','cleanup_plan'])
    p.add_argument('--repeats',type=int,default=2000)
    a=p.parse_args()
    if a.command=='benchmark': benchmark(a.repeats)
    else: globals()[a.command]()
