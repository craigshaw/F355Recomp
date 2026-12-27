"""Build a bounded instruction/edge map using the pinned upstream SH-4 decoder.

The upstream function discoverer remains a separately labelled heuristic reference.
Its function extents cannot represent recorded block roots or instruction provenance.
This worklist adapter reuses its decoder/constant pass without inventing functions.
"""
import argparse
from collections import Counter, defaultdict, deque
import hashlib
import gzip
import json
from pathlib import Path
import subprocess

from roots import ROOT, BASE, digest, encode, identity, jsonl, physical, read, verify_build

FLOW = ('linear', 'conditional', 'branch', 'call', 'indirect', 'indirect_call', 'return', 'system', 'invalid')
PIN = '51a148c7bf9191fa8593e707c4996cf887076b33'


def decoder(helper):
    result = subprocess.run([str(helper), 'table'], capture_output=True, text=True, check=True)
    table = [json.loads(line) for line in result.stdout.splitlines()]
    if len(table) != 65536: raise ValueError('Incomplete upstream decoder table')
    return table


class Walker:
    def __init__(self, image, regions, table, roots, observed=(), limit=400000, constant_regions=('main',)):
        self.image, self.regions, self.table, self.limit = image, regions, table, limit
        self.constant_regions = frozenset(constant_regions)
        self.roots = {r['physical']: r for r in roots}
        self.nodes, self.literals, self.gaps = {}, defaultdict(set), {}
        self.pending = deque((p, ['root', p]) for p in sorted(self.roots))
        self.hints = defaultdict(list)
        for e in observed: self.hints[e['source']].append(e)
        self.constants = {}

    def region(self, pc, size=2):
        return next((r for r in self.regions if r['physical'] <= pc and
                     pc + size <= r['physical'] + r['size']), None)

    def decode(self, pc):
        if pc & 1: return None
        r = self.region(pc)
        if r is None: return None
        offset = r['file_offset'] + pc - r['physical']
        op = int.from_bytes(self.image[offset:offset + 2], 'little')
        flow, delayed, name, kind, imm, register, sh4a = self.table[op]
        target = None
        if kind in (1, 2): target = pc + 4 + imm * 2
        elif kind in (3, 4): target = ((pc + 4) & ~3) + imm * 4
        return dict(pc=pc, opcode=op, flow=FLOW[flow], delayed=bool(delayed), name=name,
                    target=target, target_kind=kind, register=register, sh4a=bool(sh4a),
                    region=r['id'], file_offset=offset)

    def node(self, pc, via):
        if pc not in self.nodes:
            i = self.decode(pc)
            if i is None: return None
            if len(self.nodes) >= self.limit: raise ValueError('Instruction analysis limit reached')
            self.nodes[pc] = dict(pc=pc, opcode=i['opcode'], flow=i['flow'], region=i['region'],
                                  file_offset=i['file_offset'], via=via, normal_entry=False,
                                  slots=[], edges=[])
        return self.nodes[pc]

    def edge(self, pc, kind, target, evidence):
        record = [kind, target, evidence]
        if record not in self.nodes[pc]['edges']: self.nodes[pc]['edges'].append(record)
        if target is None: return
        if self.decode(target) is None:
            self.gaps[(pc, kind, target)] = dict(pc=pc, kind=kind, target=target, reason='outside_mapped_regions')
        else: self.pending.append((target, [kind, pc]))

    def walk(self):
        while self.pending:
            pc, via = self.pending.popleft()
            n = self.node(pc, via)
            if n is None: raise ValueError('Invalid root/queued target')
            if n['normal_entry']: continue
            n['normal_entry'] = True
            i = self.decode(pc)
            if i['flow'] == 'invalid' or i['sh4a']:
                self.gaps[(pc, 'decode', None)] = dict(pc=pc, reason='invalid_or_sh4a_opcode')
                continue
            if i['target_kind'] in (2, 3):
                width = 2 if i['target_kind'] == 2 else 4
                if self.region(i['target'], width):
                    self.literals[(i['target'], width)].add(pc)
                else:
                    self.gaps[(pc, 'literal', i['target'])] = dict(pc=pc, reason='literal_outside_region', target=i['target'])
            if i['delayed']:
                s = self.node(pc + 2, ['delay_slot', pc])
                if s is None or self.decode(pc + 2)['flow'] != 'linear' or self.decode(pc + 2)['sh4a']:
                    self.gaps[(pc, 'slot', None)] = dict(pc=pc, reason='unsupported_or_missing_delay_slot')
                    continue
                if pc not in s['slots']: s['slots'].append(pc)
                self.nodes[pc]['edges'].append(['delay_slot', pc + 2, 'decoder'])
                if self.decode(pc + 2)['target_kind']:
                    self.gaps[(pc, 'slot_literal', None)] = dict(pc=pc, reason='context_dependent_delay_slot_literal')
            following = pc + (4 if i['delayed'] else 2)
            flow = i['flow']
            if flow == 'linear': self.edge(pc, 'fallthrough', following, 'decoder')
            elif flow in ('conditional', 'branch', 'call'):
                self.edge(pc, flow, i['target'], 'decoder')
                if flow in ('conditional', 'call'):
                    self.edge(pc, 'fallthrough' if flow == 'conditional' else 'call_continuation', following, 'decoder')
            elif flow in ('indirect', 'indirect_call', 'return'):
                for e in self.hints.get(pc, []):
                    if e['opcode'] != i['opcode']: raise ValueError('Observed edge byte version mismatch')
                    self.edge(pc, 'observed_' + flow, e['target'], e['transition'])
                if flow == 'indirect_call': self.edge(pc, 'call_continuation', following, 'decoder')
                if pc in self.constants:
                    r = self.constants[pc]
                    self.edge(pc, 'constant_target', r['target'], dict(start=r['start'], virtual=r['target_virtual']))
                    if r['target'] is None:
                        self.gaps[(pc, 'constant_external', None)] = dict(pc=pc,
                            reason='constant_outside_canonical_ram', target=r['target_virtual'])
                # Recorded targets never establish that the target set is exhaustive.
                self.gaps[(pc, 'dynamic', None)] = dict(pc=pc, reason='dynamic_return' if flow == 'return' else
                    'indirect_target_set_not_proven', observed_targets=sorted({e['target'] for e in self.hints.get(pc, [])}))
            else:
                self.gaps[(pc, 'system', None)] = dict(pc=pc, reason='system_execution_boundary', operation=i['name'])
        return self

    def queries(self):
        # Every known ingress, including recorded interior block starts, stops a backwards scan.
        leaders = set(self.roots)
        for n in self.nodes.values():
            for kind, target, _ in n['edges']:
                if target is not None and kind != 'fallthrough': leaders.add(target)
            if n['flow'] == 'conditional': leaders.add(n['pc'] + (4 if self.decode(n['pc'])['delayed'] else 2))
        result = []
        for pc, n in sorted(self.nodes.items()):
            if n['flow'] not in ('indirect', 'indirect_call') or not n['normal_entry']: continue
            # The caller must byte-check additional regions against the flat
            # constant-pass image. Copied code is excluded by default.
            if n['region'] not in self.constant_regions: continue
            start = pc
            while start not in leaders and pc - start < 256:
                prev = self.nodes.get(start - 2)
                if prev is None or prev['region'] != n['region'] or not prev['normal_entry'] or prev['slots'] or prev['flow'] != 'linear': break
                start -= 2
            result.append((start, pc))
        return result


def exact_constants(helper, binary, queries, base=BASE):
    """Use the pinned block-local constant pass, preserving its byte bounds."""
    query_text = ''.join(f'{s | 0x80000000} {p | 0x80000000}\n' for s, p in queries)
    response = subprocess.run([str(helper), 'constants', str(binary), hex(base | 0x80000000)],
                              input=query_text, capture_output=True, text=True, check=True)
    values = [json.loads(line) for line in response.stdout.splitlines()]
    if len(values) != len(queries): raise ValueError('Incomplete constant response')
    resolved = {}
    for (start, pc), (returned, target) in zip(queries, values):
        if returned != pc | 0x80000000: raise ValueError('Wrong constant query result')
        if target is not None:
            resolved[pc] = dict(start=start, target_virtual=target, target=physical(target))
    return resolved


def constant_walk(factory, resolve, retained=()):
    """Recompute constants when discovered ingress changes a block boundary."""
    walker = factory().walk()
    seen = set()
    for iteration in range(16):
        queries = [(s, p) for s, p in walker.queries() if p not in retained]
        resolved = resolve(queries)
        signature = tuple((p, r['start'], r['target_virtual']) for p, r in sorted(resolved.items()))
        if resolved == walker.constants: return walker
        if signature in seen: raise ValueError('Constant/ingress analysis did not converge')
        seen.add(signature)
        walker = factory()
        walker.constants = resolved
        walker.walk()
    raise ValueError('Constant-pass iteration limit')


def build(directory, helper):
    verify_build(directory / 'f355_analysis-build.json', helper)
    meta = read(directory / 'manifest.json')
    for name, sha in meta['outputs'].items():
        if digest(directory / name) != sha: raise ValueError('Root manifest output changed: ' + name)
    binary = ROOT / meta['image']['path']; image = binary.read_bytes()
    if digest(binary) != meta['image']['sha256']: raise ValueError('Image changed')
    upstream = ROOT / 'third_party/dream-recomp'
    git = ['git', '-c', 'safe.directory=' + upstream.as_posix(), '-C', str(upstream)]
    if subprocess.check_output(git + ['rev-parse', 'HEAD'], text=True).strip() != PIN:
        raise ValueError('Wrong upstream revision')
    subprocess.run(git + ['diff', '--quiet', 'HEAD', '--'], check=True)
    table = decoder(helper)
    roots = jsonl(directory / 'roots.jsonl'); hints = jsonl(directory / 'observed-edges.jsonl')
    # Resolve exact block-local constants. Unknown OR alias bits are not assumed harmless.
    # Recompute from scratch after new ingress points so previous scans cannot cross them.
    walker = constant_walk(lambda: Walker(image, meta['regions'], table, roots, hints),
                           lambda queries: exact_constants(helper, binary, queries))
    # Each exact target replaces the open target-set gap for that basic block only.
    for pc, r in walker.constants.items():
        walker.gaps.pop((pc, 'dynamic', None), None)
        observed_targets = {e['target'] for e in hints if e['source'] == pc}
        if observed_targets - {r['target']}:
            walker.gaps[(pc, 'constant_conflict', None)] = dict(pc=pc, reason='static_constant_observation_conflict',
                                                             static=r['target'], observed=sorted(observed_targets))
    rows = jsonl(ROOT / 'private/recomp/inventory-v1/blocks.jsonl')
    entered = {r['physical'] for r in roots if 'observed_block' in r['categories']}
    observed_spans = set()
    for row in rows:
        if row['mmu']: continue
        p = physical(row['pc']); source = bytes.fromhex(row['source_hex'])
        if p is None or not source: continue
        for offset in range(0, len(source), 2):
            i = walker.decode(p + offset)
            if i is not None and i['opcode'] == int.from_bytes(source[offset:offset + 2], 'little'):
                observed_spans.add(p + offset)
    for pc, n in walker.nodes.items():
        n['observed_entry'] = pc in entered; n['in_observed_span'] = pc in observed_spans
        n['edges'].sort(key=encode); n['slots'].sort()
    literals = [dict(pc=p, size=w, readers=sorted(readers), code_overlap=any(a in walker.nodes for a in range(p, p+w, 2)))
                for (p, w), readers in sorted(walker.literals.items())]
    conflicts = {p for item in literals if item['code_overlap'] for p in range(item['pc'], item['pc'] + item['size'], 2)
                 if p in walker.nodes}
    for pc in conflicts:
        walker.nodes[pc]['classification'] = 'literal_conflict'
        walker.gaps[(pc, 'literal_conflict', None)] = dict(pc=pc, reason='code_literal_conflict')
    old = ROOT / 'private/recomp/dream-functions-v1/discovery.json'; candidate = read(old)
    beyond = [pc for pc in sorted(walker.nodes) if pc not in observed_spans]
    # A compact coverage delta records every new location through ranges; nodes retain its witness edge.
    def ranges(pcs):
        out = []
        for pc in sorted(pcs):
            if out and out[-1][1] == pc: out[-1][1] += 2
            else: out.append([pc, pc + 2])
        return out
    summary = dict(schema=1, upstream=PIN, root_manifest=identity(directory / 'manifest.json'),
        helper=identity(helper), tools=[identity(Path(__file__)), identity(ROOT / 'src/recompiler/discovery/analysis.cpp'),
        identity(upstream / 'translator/src/sh4/decoder.cpp'), identity(upstream / 'translator/src/analysis/constprop.cpp')],
        counts=dict(roots=len(roots), instruction_locations=len(walker.nodes),
                    by_region=dict(Counter(n['region'] for n in walker.nodes.values())),
                    edges=sum(len(n['edges']) for n in walker.nodes.values()),
                    observed_entries=len(entered), observed_span_locations=len(observed_spans),
                    beyond_observed_spans=len(beyond), missing_observed_spans=len(observed_spans - walker.nodes.keys()),
                    literal_extents=len(literals), literal_code_overlaps=sum(l['code_overlap'] for l in literals),
                    candidate_code_locations=len(walker.nodes) - len(conflicts), literal_conflict_locations=len(conflicts),
                    exact_constant_targets=len(walker.constants), unresolved=len(walker.gaps),
                    unresolved_reasons=dict(Counter(r['reason'] for r in walker.gaps.values()))),
        limits=dict(max_locations=walker.limit, max_constant_block_bytes=256, max_constant_iterations=16),
        heuristic_reference=dict(**identity(old), candidate_functions=len(candidate['functions']),
            origins=dict(Counter(f['origin'] for f in candidate['functions'])),
            unresolved_indirect=len(candidate['unresolved_indirect']), switch_sites=len(candidate['switch_sites']),
            policy='Function extents, pointer candidates and unbounded switch scans do not admit code to this map.'),
        beyond_observed_spans=ranges(beyond), missing_observed_spans=ranges(observed_spans - walker.nodes.keys()),
        interpretation=['A reproducible candidate reachable-instruction map, not recovered function symbols or native coverage.',
            'Fallthroughs after calls assume a return; dynamic targets from recordings are not exhaustive.',
            'Constants use the cached analysis alias and unchanged image literals; actual runtime PCs are never rewritten.',
            'Copied-code provenance is snapshot-specific. Unmapped low RAM remains a boundary.',
            'Jump-table recovery is deferred: the pinned recognizer scans plausible targets without proving a selector bound.',
            'Literal/code overlaps and invalid/system boundaries remain visible for review.'])
    return walker, literals, summary


def publish(directory, walker, literals, summary, check=False, update=False):
    payloads = {'code-map.jsonl.gz': gzip.compress(''.join(encode(walker.nodes[p]) for p in sorted(walker.nodes)).encode(), mtime=0),
                'literals.jsonl': ''.join(map(encode, literals)).encode(),
                'unresolved-edges.jsonl': ''.join(encode(r) for _, r in sorted(walker.gaps.items(), key=lambda kv: str(kv[0]))).encode()}
    summary['outputs'] = {name: hashlib.sha256(data).hexdigest() for name, data in payloads.items()}
    payloads['map-summary.json'] = (json.dumps(summary, indent=2, sort_keys=True) + '\n').encode()
    if update:
        previous = read(directory / 'map-summary.json')
        for name, sha in previous['outputs'].items():
            if digest(directory / name) != sha: raise ValueError('Previous map output was modified')
    for name, data in payloads.items():
        path = directory / name
        if check:
            if path.read_bytes() != data: raise ValueError('Nondeterministic map: ' + name)
        else:
            if path.exists() and not update: raise ValueError('Use --check or --update for an existing map')
            path.write_bytes(data)
    # Retire only our formerly uncompressed map after checking its saved identity above.
    old = directory / 'code-map.jsonl'
    if update and not check and 'code-map.jsonl' in previous['outputs'] and old.exists(): old.unlink()


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('directory', type=Path)
    p.add_argument('--helper', type=Path, default=ROOT / 'build/recomp/static-analysis/Release/f355_analysis.exe')
    p.add_argument('--check', action='store_true')
    p.add_argument('--update', action='store_true')
    a = p.parse_args()
    w, literals, summary = build(a.directory, a.helper)
    if a.check and a.update: p.error('--check and --update are mutually exclusive')
    publish(a.directory, w, literals, summary, a.check, a.update)
    print(json.dumps(summary['counts'], indent=2))
