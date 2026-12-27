"""Generate standalone CPU sources from a verified USA selection, with no research inputs."""
import argparse
import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from roots import ROOT
from dream_live.fp import descriptor, emit_kernels
from native_unit import publish
import selection
import standalone_fast
import standalone_graph

EMITTER = ROOT / 'build/recomp/dream-fp-emitter/Release/f355_fp_emit.exe'
SELECTION_SHA256 = '2e5d0fdc70535b034078db00884606f7e07039e9603372e4addca5e7d7950ac8'


def floating(output, ops):
    # Keep the emitter's temporary input list out of the build manifest.
    with TemporaryDirectory(dir=output) as tmp:
        source, _, _ = emit_kernels(ops, Path(tmp), EMITTER, 'kernels.cpp')
        publish(output / 'cpu-kernels.cpp', source.read_text().rstrip() + '\n')
    declarations = []
    for op in ops:
        kind, n, m = descriptor(op)
        declarations.append(f'F355_KERNEL({op:04x}, {kind}, {n}, {m})\n')
    publish(output / 'guarded_kernels.inc', ''.join(declarations))


def kernel_hash(output, files):
    # Source identity includes scheduling, sparse dispatch, alternate words,
    # the FP implementations and their registration. Ignore line endings.
    h = hashlib.sha256()
    for name in sorted(files):
        h.update(name.encode() + b'\0')
        h.update(hashlib.sha256((output / name).read_text().encode()).digest())
    return h.hexdigest()


def generate(path, output):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != SELECTION_SHA256:
        raise ValueError('Unverified instruction selection. Re-run selection.py.')
    selected = json.loads(data)
    if not EMITTER.is_file():
        raise ValueError('Run ./tools/recomp/dream_live/build_emitter.ps1 first')
    output.mkdir(parents=True, exist_ok=True)
    ops = dict(selected['locations'])
    floating(output, selected['external_fp'])
    driving, hooks, poll = standalone_fast.generate(output, ops)
    guarded, units = standalone_graph.generate(output, ops, selected['variants'],
                                               SELECTION_SHA256, hooks, poll)
    files = driving + guarded + ['cpu-kernels.cpp']
    result = dict(cpu=files, host=[], selection_sha256=SELECTION_SHA256,
                  kernel_sha256=kernel_hash(output, files + ['guarded_kernels.inc']),
                  guarded=dict(units=units, locations=len(ops), sources=len(guarded),
                               kernels=len(selected['external_fp'])))
    publish(output / 'candidate.json', json.dumps(result, indent=2, sort_keys=True) + '\n')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--selection', type=Path, default=selection.OUTPUT)
    parser.add_argument('--output', type=Path, default=ROOT / 'build/DiscGame/generated')
    args = parser.parse_args()
    result = generate(args.selection, args.output)
    print(result['guarded'], result['kernel_sha256'])
