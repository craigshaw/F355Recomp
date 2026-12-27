"""Reproduce root/map outputs and check retained real startup and function evidence."""
import argparse
import json
from pathlib import Path
import subprocess
import sys

from roots import ROOT, CAPTURE, digest, export, identity, jsonl, physical, publish, read
from map import build, publish as publish_map
from pilot import function_graph
from connected import capture_events, read_plan


def check(directory, helper):
    tests = subprocess.run([sys.executable, '-B', str(ROOT / 'tools/test.py'), 'discovery', '--pattern', 'test_discovery.py'],
                           capture_output=True, text=True, check=True)
    result = export(ROOT / 'private/recomp/inventory-v1', ROOT / 'private/files/1ST_READ.BIN', CAPTURE)
    publish(directory, result, check=True)
    w, literals, summary = build(directory, helper)
    publish_map(directory, w, literals, summary, check=True)
    image = (ROOT / 'private/files/1ST_READ.BIN').read_bytes()
    roots = jsonl(directory / 'roots.jsonl')
    for r in roots:
        if image[r['file_offset']:r['file_offset']+2].hex() != r['expected_hex']:
            raise ValueError('Root byte round trip failed')
        if any(physical(a) != r['physical'] for a in r['aliases']): raise ValueError('Alias round trip failed')
    # The byte-checked startup JMP is at +0x0a; its slot is +0x0c. The earlier
    # prose said +0x0c for the jump; the original executable and decoder agree here.
    boot = w.nodes[0x0c01000a]
    if not any(e[1] == 0x0c010018 and e[0] in ('observed_indirect', 'constant_target') for e in boot['edges']):
        raise ValueError('Missing first startup transfer')
    p = read_plan(ROOT / 'config/regions.json'); captured = capture_events(CAPTURE, p)
    counts = []
    for r, (fetches, boundaries) in zip(p['regions'], captured):
        for index, f in enumerate(fetches):
            pc = physical(f['pc']); n = w.nodes.get(pc)
            if n is None or n['opcode'] != f['op']: raise ValueError('Captured fetch absent/different in map')
            target = physical(fetches[index+1]['pc']) if index+1 < len(fetches) else physical(boundaries[-1]['state'][56])
            source = n
            if f['delay']:
                if not index or physical(fetches[index-1]['pc']) not in n['slots']:
                    raise ValueError('Captured delay slot absent in map')
                source = w.nodes[physical(fetches[index-1]['pc'])]
            if not any(e[1] == target for e in source['edges']):
                raise ValueError(f'Missing captured edge {pc:#x} -> {target:#x}')
        counts.append(dict(name=r['name'], fetches=len(fetches), transitions=len(fetches)))
    old = read(ROOT / 'private/recomp/dream-functions-v1/suite.json')
    selected = []
    for f in old['selected']:
        entry, end = int(f['entry'], 16) & 0x1fffffff, int(f['end'], 16) & 0x1fffffff
        found = function_graph(w.nodes, entry)
        if found['end'] != end: raise ValueError('Map differs from tested function extent: ' + f['entry'])
        selected.append(dict(entry=f['entry'], end=f['end'], locations=len(found['locations'])))
    report = dict(passed=True, root_determinism=True, map_determinism=True,
                  round_tripped_roots=len(roots), startup_jump=dict(source='0xac01000a', slot='0xac01000c', target='0xac010018'),
                  captured_map_checks=counts, tested_function_extents=selected,
                  structural_tests=tests.stderr.strip(), root_manifest=identity(directory / 'manifest.json'),
                  map_summary=identity(directory / 'map-summary.json'), checker=identity(Path(__file__)),
                  limits=['Recorded fetch/edge agreement establishes mapping and traversal consistency, not new native execution.',
                          'Extents match the twelve retained tested functions; global function recovery is not claimed.'])
    (directory / 'checks.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__); p.add_argument('directory', type=Path)
    p.add_argument('--helper', type=Path, default=ROOT / 'build/recomp/static-analysis/Release/f355_analysis.exe')
    a = p.parse_args(); check(a.directory, a.helper)
