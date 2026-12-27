"""Compare an already generated selection with the retained standalone inputs."""
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'src/recompiler/discovery'))
from roots import ROOT, digest, read
from native_graph import SHARD, SPECIAL
from selection import OUTPUT

REFERENCE = ROOT / 'private/recomp/static-v1'


def unique(pairs):
    result = dict(pairs)
    if len(result) != len(pairs):
        raise ValueError('Duplicate instruction address')
    return result


def compare(name, expected, actual, *, subset=False):
    missing = expected.keys() - actual.keys()
    extra = set() if subset else actual.keys() - expected.keys()
    changed = {p for p in expected.keys() & actual.keys() if expected[p] != actual[p]}
    print(f'{name} ({len(expected):,})  missing {len(missing)}, extra {len(extra)}, changed {len(changed)}')
    for label, values in [('missing', missing), ('extra', extra), ('changed', changed)]:
        if values:
            print(f'  First {label} address {min(values):#010x}')
    return not (missing or extra or changed)


def declarations(directory):
    """Read the old generated declarations independently of the new decoder."""
    required = set()
    for item in read(directory / 'sources.json')['files']:
        name = Path(item['path']).name
        if SHARD.fullmatch(name) or name in SPECIAL:
            path = directory / name
            if digest(path) != item['sha256']:
                raise ValueError(f'Changed reference file {name}')
            required.update(int(code, 16) for code in re.findall(
                rb'void f355_fp_([0-9a-f]{4})\(', path.read_bytes()))
    return required


def verify():
    result = read(OUTPUT)
    generated = REFERENCE / 'saved-lap-v1/generated'
    original = read(REFERENCE / 'graph/generation.json')
    expansion = read(generated / 'expansion.json')
    driving = read(generated / 'driving-fast.json')
    expected = unique(original['locations'] + expansion['locations'])
    actual = unique(result['locations'])
    checks = [
        compare('Primary', expected, actual),
        compare('Alternate', unique(expansion['variants']), unique(result['variants'])),
        compare('Driving subset', unique(driving['opcodes']), actual, subset=True),
    ]
    required = declarations(generated)
    print(f'External FP operations ({len(required):,})  exact match {sorted(required) == result["external_fp"]}')
    return all(checks) and sorted(required) == result['external_fp']


if __name__ == '__main__':
    raise SystemExit(0 if verify() else 1)
