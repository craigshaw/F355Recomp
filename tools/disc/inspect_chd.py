#!/usr/bin/env python3
"""Read a CHD v5 header/metadata without decompressing or modifying the image."""
import argparse
import hashlib
import json
from pathlib import Path
import struct


def inspect(path: Path, hash_file: bool = False) -> dict:
    size = path.stat().st_size
    with path.open('rb') as stream:
        header = stream.read(124)
        if len(header) != 124 or header[:8] != b'MComprHD':
            raise ValueError('Not a complete CHD v5 header')
        length, version = struct.unpack_from('>II', header, 8)
        if (length, version) != (124, 5):
            raise ValueError(f'Only CHD v5 is supported (length={length}, version={version})')
        logical, map_offset, metadata_offset, hunk, unit = struct.unpack_from('>QQQII', header, 32)
        if not hunk or not unit or not (124 <= map_offset < size):
            raise ValueError('Invalid CHD geometry or map offset')
        result = {
            'file': path.name, 'file_bytes': size, 'version': version,
            'compressors': [header[o:o+4].decode('ascii') for o in (16, 20, 24, 28)
                            if header[o:o+4] != bytes(4)],
            'logical_bytes': logical, 'hunk_bytes': hunk, 'unit_bytes': unit,
            'map_offset': map_offset,
            'raw_sha1_recorded': header[64:84].hex(),
            'combined_sha1_recorded': header[84:104].hex(),
            'parent_sha1_recorded': header[104:124].hex(),
            'metadata': [],
            'note': 'Recorded CHD hashes are not verification; use chdman verify.',
        }
        seen = set()
        while metadata_offset:
            if metadata_offset in seen or not (124 <= metadata_offset <= size - 16):
                raise ValueError('Invalid/cyclic CHD metadata chain')
            seen.add(metadata_offset)
            stream.seek(metadata_offset)
            tag, flags_length, next_offset = struct.unpack('>4sIQ', stream.read(16))
            count = flags_length & 0xffffff
            if count > 1024 * 1024 or metadata_offset + 16 + count > size:
                raise ValueError('Invalid or unsupported metadata length')
            value = stream.read(count)
            result['metadata'].append({
                'tag': tag.decode('ascii'), 'flags': flags_length >> 24,
                'value': value.rstrip(b'\0').decode('ascii', errors='backslashreplace'),
            })
            metadata_offset = next_offset
        if hash_file:
            stream.seek(0)
            result['file_sha256'] = hashlib.file_digest(stream, 'sha256').hexdigest()
        return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('chd', type=Path)
    parser.add_argument('--sha256', action='store_true', help='Also hash the compressed file')
    parser.add_argument('--output', type=Path, help='Save JSON instead of printing it')
    args = parser.parse_args()
    if args.output and args.output.resolve() == args.chd.resolve():
        parser.error('Output must not overwrite the input CHD')
    result = json.dumps(inspect(args.chd, args.sha256), indent=2) + '\n'
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(result, encoding='utf-8')
    else:
        print(result, end='')


if __name__ == '__main__':
    main()
