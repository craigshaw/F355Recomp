#!/usr/bin/env python3
"""Inventory AFS extents and the offset-based .TBL sidecars observed on F355."""
import argparse
import hashlib
import json
from pathlib import Path
import struct


def inventory(path, hash_members=False):
    size = path.stat().st_size
    with path.open('rb') as stream:
        header = stream.read(8)
        if len(header) != 8 or header[:4] != b'AFS\0':
            raise ValueError(f'Not an AFS archive: {path}')
        count = struct.unpack_from('<I', header, 4)[0]
        if count > 100000 or 8 + count * 8 > size:
            raise ValueError('Invalid AFS entry count')
        extents = list(struct.iter_unpack('<II', stream.read(count * 8)))
        names = [None] * count
        sidecar = path.with_suffix('.TBL')
        if sidecar.exists():
            table = sidecar.read_bytes()
            if len(table) < count * 4:
                raise ValueError('TBL offset table is truncated')
            for index, (offset,) in enumerate(struct.iter_unpack('<I', table[:count * 4])):
                end = table.find(b'\0', offset)
                if offset < count * 4 or offset >= len(table) or end < 0:
                    raise ValueError('Invalid TBL string offset/terminator')
                names[index] = table[offset:end].decode('ascii')
        members = []
        for index, (offset, length) in enumerate(extents):
            if offset + length > size or (length and offset < 8 + count * 8):
                raise ValueError('AFS member outside data bounds')
            item = dict(index=index, name=names[index], offset=offset, bytes=length)
            if hash_members:
                stream.seek(offset)
                digest = hashlib.sha256()
                remaining = length
                while remaining:
                    chunk = stream.read(min(remaining, 1024 * 1024))
                    if not chunk:
                        raise ValueError('Truncated AFS member')
                    digest.update(chunk)
                    remaining -= len(chunk)
                item['sha256'] = digest.hexdigest()
            members.append(item)
        occupied = sorted((o, o + n) for o, n in extents if n)
        if any(left[1] > right[0] for left, right in zip(occupied, occupied[1:])):
            raise ValueError('Overlapping AFS extents are outside this tool scope')
    return dict(archive=path.name, bytes=size, member_count=count,
                names_from=sidecar.name if sidecar.exists() else None, members=members)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archives', nargs='+', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--sha256', action='store_true', help='Hash every member')
    parser.add_argument('--extract-member', help='Exact sidecar filename; must match once across all inputs')
    parser.add_argument('--destination', type=Path, help='Explicit new output file for the selected member')
    args = parser.parse_args()
    protected = {p.resolve() for p in args.archives}
    protected.update(p.with_suffix('.TBL').resolve() for p in args.archives)
    if args.output.resolve() in protected:
        parser.error('Output must not overwrite an archive or sidecar')
    if args.destination and args.output.resolve() == args.destination.resolve():
        parser.error('Report and extraction destination must be different files')
    if bool(args.extract_member) != bool(args.destination):
        parser.error('--extract-member and --destination must be supplied together')
    results = [inventory(path, args.sha256) for path in args.archives]
    if args.extract_member:
        matches = [(path, member) for path, archive in zip(args.archives, results)
                   for member in archive['members'] if member['name'] == args.extract_member]
        if len(matches) != 1:
            raise ValueError(f'Expected exactly one matching member, found {len(matches)}')
        path, member = matches[0]
        args.destination.parent.mkdir(parents=True, exist_ok=True)
        with path.open('rb') as source, args.destination.open('xb') as destination:
            source.seek(member['offset'])
            remaining = member['bytes']
            while remaining:
                chunk = source.read(min(remaining, 1024 * 1024))
                if not chunk:
                    raise ValueError('Truncated member during extraction')
                destination.write(chunk)
                remaining -= len(chunk)
    report = dict(archives=results, limitations='AFS extent table and F355-style offset-based TBL sidecars only. '
                  'No decompression or code/data classification. No embedded AFS filename-table decoding.')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    for result in results:
        print(f"{result['archive']}: {result['member_count']} members; names={result['names_from']}")


if __name__ == '__main__':
    main()
