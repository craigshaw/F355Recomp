"""Emit a small map-derived native pilot and reuse retained interpreter inputs/results."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import shutil
import tempfile

from roots import ROOT, BASE, digest, encode, identity, jsonl, read, verify_build
sys.path.insert(0, str(ROOT / 'src/recompiler'))
from protocol import results, FIELDS

RETAINED = ROOT / 'private/recomp/dream-functions-v1'
SELECTED = (0x0c02005e, 0x0c021a20, 0x0c027ae0)


def function_graph(nodes, root):
    todo = [root]; body = set(); calls = set(); returns = set(); open_calls = []
    while todo:
        pc = todo.pop()
        if pc in body: continue
        if pc < root or pc - root >= 4096: raise ValueError('Pilot function exceeds bounded extent')
        n = nodes.get(pc)
        if n is None or n['flow'] in ('invalid', 'system') or n.get('classification') == 'literal_conflict':
            raise ValueError('Unsupported or missing pilot instruction')
        body.add(pc)
        for kind, target, _ in n['edges']:
            if kind == 'delay_slot':
                slot = nodes.get(target)
                if slot is None or slot['flow'] != 'linear': raise ValueError('Unsupported pilot delay slot')
                body.add(target)
        if n['flow'] == 'return': returns.add(pc); continue
        if n['flow'] in ('indirect', 'indirect_call'):
            targets = {target for kind, target, _ in n['edges'] if kind == 'constant_target'}
            if not targets and n['flow'] == 'indirect_call':
                targets = {target for kind, target, _ in n['edges'] if kind == 'observed_indirect_call'}
                open_calls.append(dict(pc=pc, admitted_targets=sorted(targets),
                    evidence='Byte-checked recorded call edge; target set not proven exhaustive. Unknown native lookup fails.'))
            if len(targets) != 1 or None in targets:
                raise ValueError(f'Pilot requires a proven static indirect target at {pc:#x}')
            if n['flow'] == 'indirect_call': calls.update(targets)
            else: todo.extend(targets)
        for kind, target, _ in n['edges']:
            if kind == 'call': calls.add(target)
            elif kind in ('branch', 'conditional', 'fallthrough', 'call_continuation'): todo.append(target)
    if not returns: raise ValueError('Pilot function has no native return')
    return dict(entry=root, end=max(body) + 2, locations=sorted(body), calls=sorted(calls),
                returns=sorted(returns), open_calls=open_calls)


def subset_records(path, indices):
    """Copy exact existing fixture records, never synthesize new CPU/RAM inputs."""
    chosen = {}
    with path.open('rb') as f:
        if f.read(8) != b'F355OR02': raise ValueError('Expected return-boundary fixture')
        def word():
            data = f.read(4)
            if len(data) != 4: raise ValueError('Truncated fixture')
            return struct.unpack('<I', data)[0]
        count = word()
        for index in range(count):
            start = f.tell()
            f.seek(8 + 69 * 4, 1)
            patches = word()
            if patches > 4096: raise ValueError('Patch count')
            for _ in range(patches):
                offset, size = word(), word()
                if offset + size > 16 * 1024 * 1024: raise ValueError('Patch bounds')
                f.seek(size, 1)
            end = f.tell()
            if index in indices:
                f.seek(start); chosen[index] = f.read(end - start)
        if f.tell() != path.stat().st_size: raise ValueError('Fixture size disagreement')
    if set(chosen) != set(indices): raise ValueError('Missing selected fixture')
    return chosen


def prepare(directory, translator, update=False):
    map_meta = read(directory / 'map-summary.json')
    for name, sha in map_meta['outputs'].items():
        if digest(directory / name) != sha: raise ValueError('Static map identity mismatch')
    root_meta = read(directory / 'manifest.json')
    if digest(directory / 'manifest.json') != map_meta['root_manifest']['sha256']:
        raise ValueError('Static map is from different roots')
    image_path = ROOT / root_meta['image']['path']
    if digest(image_path) != root_meta['image']['sha256']: raise ValueError('Executable identity mismatch')
    nodes = {n['pc']: n for n in jsonl(directory / 'code-map.jsonl.gz')}
    functions = {}; todo = list(SELECTED)
    while todo:
        pc = todo.pop()
        if pc in functions: continue
        f = function_graph(nodes, pc); functions[pc] = f
        todo.extend(f['calls'])
    original = read(RETAINED / 'suite.json')
    if digest(translator) != original['translator_sha256']: raise ValueError('Unverified translator executable')
    if digest(RETAINED / 'suite.bin') != original['suite_sha256']: raise ValueError('Retained fixture identity mismatch')
    # Four existing inputs per root cover the clear lengths and both rounding settings.
    indices = [i for i, c in enumerate(original['cases']) if c['pc'] & 0x1fffffff in SELECTED
               and int(c['name'].rsplit('-', 1)[1]) < 4]
    if len(indices) != 12: raise ValueError('Expected twelve retained inputs')
    records = subset_records(RETAINED / 'suite.bin', indices)
    output = directory / 'pilot'
    if update:
        previous = read(output / 'pilot.json')
        for name, sha in previous['generated'].items():
            if digest(output / name) != sha: raise ValueError('Previous pilot source changed')
    output.mkdir(exist_ok=update)
    (output / 'suite.bin').write_bytes(b'F355OR02' + struct.pack('<I', len(indices)) + b''.join(records[i] for i in indices))
    args = [str(translator), 'emit', '--image', str(image_path), '--base', '0x8c010000',
            '--out', str(output / 'unit_0.cpp'), '--no-fold', '--trace']
    for pc, f in sorted(functions.items()):
        args += ['--function', f'{hex(pc | 0x80000000)}:{hex(f["end"] | 0x80000000)}:static_{pc:08x}']
    emitted = subprocess.run(args, capture_output=True, text=True, check=True)
    generated = (output / 'unit_0.cpp').read_text()
    if any(s in generated for s in ('unimplemented(', 'sq_flush(', 'sq_write')):
        raise ValueError('Unsupported native pilot body')
    (output / 'mapping.cpp').write_text('\n'.join([
        '#include "dream/runtime/sh4/abi.h"', 'using dream::sh4::Ctx; using dream::Memory;',
        f'uint32_t case_count() {{ return {len(indices)}u; }}',
        'uint32_t case_steps(uint32_t) { return 4096u; }',
        'void run_case(uint32_t,Ctx& c,Memory& m) { dream::sh4::run_guest(c,m,c.pc); }', '']))
    meta = dict(schema=1, map=identity(directory / 'map-summary.json'),
                code_map=identity(directory / 'code-map.jsonl.gz'), translator=identity(translator),
                original_fixture=identity(RETAINED / 'suite.bin'), original_manifest=identity(RETAINED / 'suite.json'),
                oracle=read(RETAINED / 'validation.json')['oracle'],
                functions=[functions[p] for p in sorted(functions)],
                cases=[dict(original_index=i, name=original['cases'][i]['name'], pc=original['cases'][i]['pc'],
                            expected_returns=original['cases'][i]['returns'],
                            record_sha256=hashlib.sha256(records[i]).hexdigest()) for i in indices],
                subset_sha256=digest(output / 'suite.bin'), emit_log=emitted.stderr,
                generated={name:digest(output / name) for name in ('mapping.cpp', 'unit_0.cpp')})
    (output / 'pilot.json').write_text(json.dumps(meta, indent=2) + '\n')
    print(json.dumps(dict(cases=len(indices), functions=[(hex(p), hex(f['end'])) for p, f in sorted(functions.items())]), indent=2))


def validate(output, executable):
    meta = read(output / 'pilot.json')
    verify_build(ROOT / 'private/recomp/static-v1/static_pilot-build.json', executable)
    for name, sha in meta['generated'].items():
        if digest(output / name) != sha: raise ValueError('Changed generated pilot')
    for item in (meta['map'], meta['code_map'], meta['original_fixture'], meta['original_manifest']):
        if digest(ROOT / item['path']) != item['sha256']: raise ValueError('Pilot input identity changed')
    reference = Path(meta['oracle']); run = read(reference / 'run.json')
    if (run['aot_mode'] != 'off' or run['oracle_suite_sha256'] != meta['original_fixture']['sha256']
            or read(reference / 'process-exit.json')['exit_code'] != 0
            or 'Flycast has stopped:' in (reference / 'flycast.log').read_text()):
        raise ValueError('Invalid independent oracle')
    flow = read(reference / 'oracle-flow.json'); faults = read(reference / 'oracle-exceptions.json')
    if not flow['complete'] or not faults['complete']: raise ValueError('Incomplete oracle')
    original = results(reference / 'oracle-results.bin'); native = results(output / 'native-results.bin')
    if len(original) != 160 or len(native) != len(meta['cases']): raise ValueError('Wrong result count')
    trace = [int(line.split()[0], 16) for line in (output / 'native-returns.txt').read_text().splitlines()]
    if len(trace) != sum(c['expected_returns'] for c in meta['cases']): raise ValueError('Native returns missing')
    return_counts = Counter()
    for pc in trace:
        physical_pc = pc & 0x1fffffff
        matches = [f for f in meta['functions'] if physical_pc in f['returns']]
        if len(matches) != 1: raise ValueError('Return did not execute at a map-derived RTS')
        return_counts[matches[0]['entry']] += 1
    expected_returns = Counter(c['pc'] & 0x1fffffff for c in meta['cases'])
    expected_returns[0x0c021ae0] = 16
    if return_counts != expected_returns: raise ValueError('Native callee accounting disagreement')
    for case, (cpu, ram) in zip(meta['cases'], native):
        index = case['original_index']; expected_cpu, expected_ram = original[index]
        if not flow['cases'][index]['reached'] or faults['cases'][index]: raise ValueError('Oracle boundary/fault')
        if cpu != expected_cpu or ram != expected_ram:
            bad = [FIELDS[i] for i in range(69) if cpu[i] != expected_cpu[i]]
            raise ValueError(f"Pilot differs: {case['name']}, CPU {bad}, RAM equal {ram == expected_ram}")
        if cpu[56] != flow['cases'][index]['stop_pc']: raise ValueError('Wrong actual root exit')
    report = dict(passed=True, cases=len(native), functions=len(meta['functions']),
        native_returns=len(trace), returns_by_entry={hex(k):v for k,v in sorted(return_counts.items())},
        compared='All 69 CPU words, every changed main-RAM byte and independently reached root exit.',
        executable=identity(executable), map=meta['map'], subset_sha256=meta['subset_sha256'],
        pilot_tools=[identity(Path(__file__)), identity(ROOT / 'tests/recompiler/dream_probe/runner.cpp')],
        open_calls=[c for f in meta['functions'] for c in f['open_calls']],
        reference_results=identity(reference / 'oracle-results.bin'),
        native_results=identity(output / 'native-results.bin'), native_trace=identity(output / 'native-returns.txt'),
        limits=['Twelve retained controlled inputs; not a live gameplay run.',
                'Map-derived function extents; unchanged upstream emitter and existing bare CPU/RAM adapter.',
                'No SH-4 interpreter is linked; missing targets/traps/budget exhaustion fail.',
                'Root PC is materialized from validated PR at the existing C++ ABI boundary; native RTS traces are checked.',
                'Estimated cycles are only a safety budget. No live timing, hardware or exception integration changed.'])
    return report


def run(output, executable):
    import os
    meta = read(output / 'pilot.json')
    # Recreate only the temporary subset, then remove it after successful comparison.
    subset = output / 'suite.bin'
    if not subset.exists():
        if digest(ROOT / meta['original_fixture']['path']) != meta['original_fixture']['sha256']:
            raise ValueError('Retained fixture changed')
        indices = [c['original_index'] for c in meta['cases']]
        records = subset_records(ROOT / meta['original_fixture']['path'], indices)
        subset.write_bytes(b'F355OR02' + struct.pack('<I', len(indices)) + b''.join(records[i] for i in indices))
    if digest(subset) != meta['subset_sha256']: raise ValueError('Subset identity mismatch')
    env = dict(os.environ, DREAM_TRACE_RETURNS=str((output / 'native-returns.txt').resolve()))
    result = subprocess.run([str(executable), str(subset), str(output / 'native-results.bin')],
                            capture_output=True, text=True, env=env, timeout=30, check=True)
    report = validate(output, executable)
    report['run_stdout'] = result.stdout.strip()
    (output / 'validation.json').write_text(json.dumps(report, indent=2) + '\n')
    subset.unlink()  # Exact named disposable file; retained full fixture is untouched.
    print(json.dumps(report, indent=2))


def check(output, executable):
    import os
    validate(output, executable)
    rejected = []
    for mutation in ('CPU corruption', 'truncated native results', 'missing native return'):
        with tempfile.TemporaryDirectory(prefix='check-', dir=output) as temp:
            copy = Path(temp)
            for name in ('pilot.json', 'mapping.cpp', 'unit_0.cpp', 'native-results.bin', 'native-returns.txt'):
                shutil.copy2(output / name, copy / name)
            if mutation == 'CPU corruption':
                path = copy / 'native-results.bin'; data = bytearray(path.read_bytes()); data[16] ^= 1; path.write_bytes(data)
            elif mutation == 'truncated native results':
                path = copy / 'native-results.bin'; path.write_bytes(path.read_bytes()[:-8])
            else:
                path = copy / 'native-returns.txt'; path.write_text('\n'.join(path.read_text().splitlines()[1:]) + '\n')
            try: validate(copy, executable)
            except ValueError: rejected.append(mutation)
            else: raise ValueError('Comparator accepted ' + mutation)
    # Require the actual executable to reject a missing native entry, with no oracle launch.
    meta = read(output / 'pilot.json'); indices = [c['original_index'] for c in meta['cases']]
    records = subset_records(RETAINED / 'suite.bin', indices)
    data = bytearray(b'F355OR02' + struct.pack('<I', len(indices)) + b''.join(records[i] for i in indices))
    def missing_native(payload, label):
        with tempfile.TemporaryDirectory(prefix='missing-native-', dir=output) as temp:
            folder = Path(temp); suite = folder / 'suite.bin'; suite.write_bytes(payload)
            env = dict(os.environ, DREAM_TRACE_RETURNS=str(folder / 'returns.txt'))
            outcome = subprocess.run([str(executable), str(suite), str(folder / 'result.bin')],
                                     capture_output=True, text=True, env=env, timeout=30)
            if outcome.returncode == 0 or 'untranslated function/resume target' not in outcome.stderr:
                raise ValueError('Missing native target did not fail explicitly: ' + outcome.stderr)
            rejected.append(label)
    wrong_entry = bytearray(data)
    struct.pack_into('<I', wrong_entry, 12 + 8 + 56 * 4, 0x8c010000)
    missing_native(wrong_entry, 'untranslated native entry')
    # Change only the existing callback literal in one loop input. --no-fold must
    # preserve this RAM read and dispatch must reject the unregistered callee.
    caller = next(c for c in meta['cases'] if c['pc'] == 0x8c021a20)
    index = caller['original_index']; record = bytearray(records[index]); cursor = 8 + 69 * 4
    patches = struct.unpack_from('<I', record, cursor)[0]; cursor += 4; changed = False
    for _ in range(patches):
        offset, size = struct.unpack_from('<II', record, cursor); cursor += 8
        if offset <= 0x21a50 < offset + size - 3:
            struct.pack_into('<I', record, cursor + 0x21a50 - offset, 0x8c010000); changed = True
        cursor += size
    if not changed: raise ValueError('Callback literal patch not found')
    records[index] = bytes(record)
    missing_native(b'F355OR02' + struct.pack('<I', len(indices)) + b''.join(records[i] for i in indices),
                   'untranslated indirect callee')
    report = dict(passed=True, rejected=rejected)
    (output / 'negative-checks.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('command', choices=('prepare', 'run', 'check'))
    p.add_argument('directory', type=Path)
    p.add_argument('--translator', type=Path, default=ROOT / 'build/recomp/dream-probe/translator/Release/dream-translate.exe')
    p.add_argument('--executable', type=Path, default=ROOT / 'build/recomp/static-analysis/Release/static_pilot.exe')
    p.add_argument('--update', action='store_true')
    a = p.parse_args()
    if a.command == 'prepare': prepare(a.directory, a.translator, a.update)
    elif a.command == 'run': run(a.directory / 'pilot', a.executable)
    else: check(a.directory / 'pilot', a.executable)
