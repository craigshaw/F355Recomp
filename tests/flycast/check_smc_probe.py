"""Check real interpreter/JIT executions of the original self-modifying-code probe."""
import argparse
import json
from pathlib import Path
import struct


def check(trace, coverage):
    for directory in (trace, coverage):
        ram = (directory / 'exit.ram.bin').read_bytes()
        if len(ram) != 16 * 1024 * 1024:
            raise ValueError('Unexpected RAM snapshot size')
        values = struct.unpack_from('<II', ram, 0x12100)
        if values != (3, 7):
            raise ValueError(f'{directory}: expected (3, 7), found {values}')
    records = [json.loads(line) for line in (coverage / 'coverage-events.jsonl').read_text().splitlines()]
    versions = {e['id']: e['source_hex'] for e in records if e['type'] == 'compiled' and e['pc'] == 0x8c012000}
    entered = {e['id'] for e in records if e['type'] == 'entered'}
    discarded = {e['id'] for e in records if e['type'] == 'discarded'}
    old = [id for id, source in versions.items() if source.startswith('03e0')]
    new = [id for id, source in versions.items() if source.startswith('07e0')]
    if not old or not new or not set(old + new) <= entered or not set(old) <= discarded:
        raise ValueError('Expected two entered code versions and retirement of the old version')
    if records[-1]['type'] != 'end' or records[-1]['edge_drops'] or records[-1]['compile_drops']:
        raise ValueError('Incomplete/capped recording')
    result = dict(interpreter_results=[3, 7], coverage_results=[3, 7], old_version_ids=old, new_version_ids=new,
                  old_version_discarded=True, distinct_versions_executed=True)
    (coverage / 'smc-test-result.json').write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trace', type=Path)
    parser.add_argument('coverage', type=Path)
    args = parser.parse_args()
    check(args.trace, args.coverage)
