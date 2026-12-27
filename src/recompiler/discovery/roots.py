"""Export byte-checked F355 analysis roots from retained, independent evidence."""
import argparse
from collections import Counter
import hashlib
import gzip
import json
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'src/recompiler'))
sys.path.insert(0, str(ROOT / 'src/recompiler/dream_probe'))
from connected import capture_events, read_plan
from dream_probe.functions import ROOTS, CALLEES, IMAGE_HASH

BASE = 0x0c010000
CAPTURE = ROOT / 'private/traces/20261002T144258548Z-baseline-live-regions'


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for part in iter(lambda: f.read(1024 * 1024), b''): h.update(part)
    return h.hexdigest()


def read(path): return json.loads(path.read_text(encoding='utf-8-sig'))
def relative(path): return path.resolve().relative_to(ROOT).as_posix()
def identity(path): return dict(path=relative(path), sha256=digest(path))
def verify_build(record, executable):
    meta = read(record)
    if Path(meta['executable']).resolve() != executable.resolve() or digest(executable) != meta['executable_sha256']:
        raise ValueError('Native build identity mismatch')
    for item in meta['sources']:
        if digest(Path(item['path'])) != item['sha256']: raise ValueError('Native build has stale source')
    return meta
def encode(value): return json.dumps(value, sort_keys=True, separators=(',', ':')) + '\n'
def jsonl(path):
    opener = gzip.open if path.suffix == '.gz' else open
    with opener(path, 'rt', encoding='utf-8') as stream: return [json.loads(line) for line in stream]


def physical(pc):
    # This exporter admits only canonical main RAM, with MMU off checked separately.
    if not 0 <= pc <= 0xffffffff or pc >> 29 not in (0, 4, 5): return None
    p = pc & 0x1fffffff
    return p if 0x0c000000 <= p < 0x0d000000 and not p & 1 else None


def mapping(p, source, image, regions):
    if p is None: return None, 'unsupported_address'
    if not source: return None, 'missing_bytes'
    if len(source) & 1: return None, 'odd_span'
    for r in regions:
        if r['physical'] <= p < r['physical'] + r['size']:
            offset = r['file_offset'] + p - r['physical']
            if p + len(source) > r['physical'] + r['size']: return None, 'span_out_of_region'
            if image[offset:offset + len(source)] != source: return None, 'byte_mismatch'
            return r, None
    return None, 'unmapped_region'


def startup_copy(image):
    """Read the audited low-RAM copy bounds from the USA startup loop."""
    source, dest, end = struct.unpack_from('<III', image, 0xd0)
    if (dest, end) != (0x8c004000, 0x8c006060): raise ValueError('Startup copy bounds changed')
    offset, size = (source & 0x1fffffff) - BASE, end - dest
    if not 0 <= offset <= len(image) - size: raise ValueError('Copy source outside original image')
    return dict(id='startup_copy', physical=dest & 0x1fffffff, size=size, file_offset=offset)


def copied_region(image, capture):
    plan = read_plan(ROOT / 'config/regions.json')
    observed = capture_events(capture, plan)
    run = read(capture / 'run.json')
    # This retained capture predates the AOT hook and its aot_mode manifest field.
    legacy_reference = (run.get('aot_mode') is None and run.get('executable_sha256') ==
                        'a66019814994cd7dbbd015612693b5cc1434bde821b0343718decaa2bc68d86f')
    if (run.get('mode') != 'Baseline' or not (run.get('aot_mode') == 'off' or legacy_reference)
            or read(capture / 'process-exit.json')['exit_code']):
        raise ValueError('Copied-code evidence must be a successful independent interpreter capture')
    entry = (capture / 'region-0-entry.ram.bin').read_bytes()
    after = (capture / 'region-0-exit.ram.bin').read_bytes()
    call = (capture / 'region-1-entry.ram.bin').read_bytes()
    if any(len(ram) != 16 * 1024 * 1024 for ram in (entry, after, call)):
        raise ValueError('Truncated copy snapshots')
    region = startup_copy(image)
    offset, size = region['file_offset'], region['size']
    source = (BASE + offset) & 0xffffff
    dest = region['physical'] & 0xffffff
    expected = image[offset:offset + size]
    if entry[source:source + size] != expected:
        raise ValueError('Pre-copy source does not match executable')
    if any(ram[dest:dest + size] != expected for ram in (after, call)):
        raise ValueError('Post-copy / low-RAM call snapshot mismatch')
    # Confirm that the actual copy stores were fetched exactly once for every word.
    fetches = observed[0][0]
    if sum(e['pc'] == 0xac01007a for e in fetches) != size // 4:
        raise ValueError('Copy-store count disagrees with copied extent')
    files = ['run.json', 'process-exit.json', 'region-events.jsonl',
             'region-0-entry.ram.bin', 'region-0-exit.ram.bin', 'region-1-entry.ram.bin']
    return dict(**region, sha256=hashlib.sha256(expected).hexdigest(),
                evidence=[identity(capture / f) for f in files],
                limit='Mapping of the captured copy version; later writes must match bytes again.')


def export(inventory, binary, capture):
    # Only a fresh inventory export needs the Flycast coverage analyser.
    from inventory import describe, opcode_table
    image = binary.read_bytes()
    if hashlib.sha256(image).hexdigest() != IMAGE_HASH: raise ValueError('Wrong audited executable')
    meta = read(inventory / 'inventory.json')
    if meta['main_image_sha256'] != IMAGE_HASH: raise ValueError('Inventory executable mismatch')
    captures = []
    for c in meta['captures']:
        p = Path(c['directory']) / 'coverage-events.jsonl'
        if digest(p) != c['sha256']: raise ValueError('Inventory capture changed')
        captures.append(identity(p))
    rows = jsonl(inventory / 'blocks.jsonl'); transitions = jsonl(inventory / 'transitions.jsonl')
    if [r['id'] for r in rows] != list(range(len(rows))): raise ValueError('Invalid inventory IDs')
    if len(rows) != meta['block_variants'] or len(transitions) != meta['transitions']:
        raise ValueError('Inventory count disagreement')
    regions = [dict(id='main', physical=BASE, file_offset=0, size=len(image), sha256=IMAGE_HASH),
               copied_region(image, capture)]
    roots, admitted, rejected = {}, {}, []
    table_path = ROOT / 'third_party/flycast/core/hw/sh4/sh4_opcode_list.cpp'
    table = opcode_table(table_path)

    def add(p, category, evidence, aliases=()):
        region = next((r for r in regions if r['physical'] <= p < r['physical'] + r['size'] - 1), None)
        if region is None or p & 1: return False
        offset = region['file_offset'] + p - region['physical']
        root = roots.setdefault(p, dict(physical=p, region=region['id'], file_offset=offset,
                                       expected_hex=image[offset:offset + 2].hex(), aliases=set(),
                                       categories=set(), evidence=[]))
        root['aliases'].update(aliases); root['categories'].add(category)
        if evidence not in root['evidence']: root['evidence'].append(evidence)
        return True

    for row in rows:
        source = bytes.fromhex(row['source_hex']); p = physical(row['pc'])
        region, reason = mapping(p, source, image, regions)
        if row['mmu']: reason = 'mmu_enabled'
        if p != row['physical']: reason = 'physical_address_disagreement'
        aliases = set(row['first_entry_aliases']) | {row['pc']}
        if any(physical(a) != p for a in aliases): reason = 'alias_disagreement'
        if source and len(source) != row['size']: reason = 'source_length_disagreement'
        if not source: reason = 'missing_bytes'
        if reason:
            rejected.append(dict(variant=row['id'], pc=row['pc'], physical=row['physical'],
                                 size=row['size'], source_sha256=hashlib.sha256(source).hexdigest(),
                                 reason=reason, origin=row['origin'], observations=row['observations']))
            continue
        admitted[row['id']] = region['id']
        add(p, 'observed_block', dict(variant=row['id'], fpscr=row['fpscr'], mmu=False,
                                    size=len(source), span_sha256=hashlib.sha256(source).hexdigest(),
                                    observations=row['observations']), aliases)

    add(BASE, 'audited_boot_entry', dict(source=relative(ROOT / 'docs/flycast-research.md')), [0xac010000])
    for pc in sorted(set(ROOTS) | set(CALLEES.values())):
        add(physical(pc), 'audited_function', dict(source='src/recompiler/dream_probe/functions.py',
             description=ROOTS.get(pc, 'tested callee'), validation='private/recomp/dream-functions-v1/validation.json'), [pc])
    # Inspect final transfer instructions; an inventory edge itself is not a call.
    exits = {}
    for row in rows:
        if row['id'] not in admitted: continue
        source = bytes.fromhex(row['source_hex'])
        ins = [describe(row['pc'] + off, int.from_bytes(source[off:off + 2], 'little'), table)
               for off in range(0, len(source), 2)]
        controls = [(j, i) for j, i in enumerate(ins) if i['flow'] != 'linear']
        if not controls: continue
        j, i = controls[-1]
        if j != len(ins) - (2 if i['delayed'] else 1): continue
        if i['flow'] not in ('branch', 'call', 'conditional', 'indirect', 'indirect_call', 'return'): continue
        exits[row['id']] = i
        if i.get('target') is not None and i['flow'] in ('branch', 'call', 'conditional'):
            target = physical(i['target'])
            if target is not None:
                add(target, 'static_direct_target', dict(variant=row['id'], instruction=i['pc'],
                    opcode=i['op'], flow=i['flow']), [i['target']])
    edges, excluded = [], Counter()
    for index, e in enumerate(transitions):
        if not 0 <= e['from_id'] < len(rows) or not 0 <= e['to_id'] < len(rows):
            raise ValueError('Invalid transition IDs')
        if e['kind'] != 0: excluded['interrupt_or_exception'] += 1; continue
        i = exits.get(e['from_id'])
        if i is None or e['to_id'] not in admitted: excluded['unmapped_or_no_final_transfer'] += 1; continue
        src, dst = rows[e['from_id']], rows[e['to_id']]
        if physical(e['from_pc']) != src['physical'] or physical(e['to_pc']) != dst['physical']:
            raise ValueError('Transition alias disagrees with variant')
        actual_pc = e['from_pc'] + i['pc'] - src['pc']
        edge = dict(source=physical(actual_pc), target=dst['physical'], flow=i['flow'],
                    source_virtual=actual_pc, target_virtual=e['to_pc'], opcode=i['op'],
                    transition=index, from_variant=src['id'], to_variant=dst['id'])
        edges.append(edge)
        add(dst['physical'], 'observed_transfer_target', dict(transition=index, flow=i['flow']), [e['to_pc']])
    for p in sorted(roots):
        r = roots[p]
        r['aliases'] = sorted(r['aliases']); r['categories'] = sorted(r['categories'])
        r['evidence'] = sorted(r['evidence'], key=encode)
        r['confidence'] = ('byte_checked_observed_entry' if 'observed_block' in r['categories'] else
                           'audited_function_entry' if 'audited_function' in r['categories'] else
                           'static_target_candidate')
    counts = dict(block_variants=len(rows), transitions=len(transitions),
                  physical_block_starts=len({r['physical'] for r in rows}),
                  inventory_origins=dict(Counter(r['origin'] for r in rows)),
                  admitted_variants=dict(Counter(admitted.values())),
                  admitted_physical_starts=len({rows[i]['physical'] for i in admitted}),
                  main_mmu_off_physical_starts=len({rows[i]['physical'] for i in admitted if admitted[i] == 'main'}),
                  unresolved_variants=len(rejected), unresolved_reasons=dict(Counter(r['reason'] for r in rejected)),
                  roots=len(roots), observed_edges=len(edges), excluded_transitions=dict(excluded))
    return dict(schema=1, image=identity(binary), inventory=[identity(inventory / f) for f in
                ('inventory.json', 'blocks.jsonl', 'transitions.jsonl')], captures=captures,
                regions=regions, counts=counts,
                tools=[identity(Path(__file__)), identity(ROOT / 'src/recompiler/inventory.py'), identity(table_path),
                       identity(ROOT / 'src/recompiler/dream_probe/functions.py'), identity(ROOT / 'src/recompiler/connected.py')],
                limits=['Observed block entries do not establish function boundaries or full-span retirement.',
                        'Static targets are candidates. Snapshot mappings apply only to the checked byte version.',
                        'No root in this manifest establishes newly validated native execution.']), list(roots.values()), rejected, edges


def publish(output, result, check=False, update=False):
    meta, roots, rejected, edges = result
    payloads = {'roots.jsonl': ''.join(map(encode, sorted(roots, key=lambda r: r['physical']))),
                'unresolved-roots.jsonl': ''.join(map(encode, rejected)),
                'observed-edges.jsonl': ''.join(map(encode, edges))}
    meta['outputs'] = {name: hashlib.sha256(data.encode()).hexdigest() for name, data in payloads.items()}
    payloads['manifest.json'] = json.dumps(meta, indent=2, sort_keys=True) + '\n'
    if update:
        previous = read(output / 'manifest.json')
        for name, sha in previous['outputs'].items():
            if digest(output / name) != sha: raise ValueError('Previous root output was modified')
    if check:
        if any((output / n).read_bytes() != s.encode() for n, s in payloads.items()):
            raise ValueError('Root export is not identical to retained output')
    else:
        output.mkdir(parents=True, exist_ok=update)
        for name, data in payloads.items(): (output / name).write_text(data, encoding='utf-8', newline='\n')
    return meta


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--check', action='store_true')
    parser.add_argument('--update', action='store_true')
    parser.add_argument('--inventory', type=Path, default=ROOT / 'private/recomp/inventory-v1')
    parser.add_argument('--binary', type=Path, default=ROOT / 'private/files/1ST_READ.BIN')
    parser.add_argument('--capture', type=Path, default=CAPTURE)
    a = parser.parse_args()
    if a.check and a.update: parser.error('--check and --update are mutually exclusive')
    print(json.dumps(publish(a.output, export(a.inventory, a.binary, a.capture), a.check, a.update)['counts'], indent=2))
