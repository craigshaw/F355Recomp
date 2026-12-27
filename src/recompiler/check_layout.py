"""Compare a split build's generated bodies and metadata to a retained monolith."""
import argparse
import json
from pathlib import Path
from layout import digest, managed_files, verify_equivalence


def compare(previous, current, output):
    before = json.loads((previous/'live.json').read_text())
    after = json.loads((current/'live.json').read_text())
    managed_files(current)
    if after['layout']['monolithic_sha256'] != digest((previous/'live.cpp').read_bytes()):
        raise ValueError('Monolithic source identity differs')
    for field in ('identity', 'entries', 'blocks', 'units', 'direct_edges', 'sources'):
        if before[field] != after[field]:
            raise ValueError(f'Generation inputs/shape differ: {field}')
    for name in ('unit-plan.json', 'fp-generated.cpp'):
        if (previous/name).read_bytes() != (current/name).read_bytes():
            raise ValueError(f'Changed {name}')
    files = {name:(current/name).read_text() for name in after['translation_units']}
    result = verify_equivalence((previous/'live.cpp').read_text(), files)
    result.update(previous=str(previous.resolve()), current=str(current.resolve()),
                  monolithic_sha256=after['layout']['monolithic_sha256'],
                  translation_units=len(files),
                  source_sizes={name:(current/name).stat().st_size for name in files})
    output.write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps({key:value for key,value in result.items() if key != 'source_sizes'}, indent=2))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('previous', 'current', 'output'):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    compare(args.previous, args.current, args.output)
