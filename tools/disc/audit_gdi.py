#!/usr/bin/env python3
"""Inventory/hash a Dreamcast GDI's high-density ISO9660 filesystem and IP header."""
import argparse
import hashlib
import json
from pathlib import Path
import shlex


def text_field(data, offset, length):
    return data[offset:offset + length].decode('ascii', errors='backslashreplace').rstrip(' \0')


def parse_gdi(path):
    lines = [line.strip() for line in path.read_text(encoding='utf-8-sig').splitlines() if line.strip()]
    if not lines or int(lines[0]) != len(lines) - 1:
        raise ValueError('Invalid GDI track count')
    tracks = []
    for line in lines[1:]:
        fields = shlex.split(line)
        if len(fields) != 6:
            raise ValueError(f'Invalid GDI track: {line}')
        number, lba, kind, sector_bytes = map(int, fields[:4])
        offset = int(fields[5])
        track_path = (path.parent / fields[4]).resolve()
        if not track_path.is_relative_to(path.parent.resolve()):
            raise ValueError('Track path escapes the GDI directory')
        size = track_path.stat().st_size
        if sector_bytes <= 0 or offset < 0 or offset > size or (size - offset) % sector_bytes:
            raise ValueError('Invalid track file geometry')
        tracks.append(dict(number=number, lba=lba, kind=kind, sector_bytes=sector_bytes,
                           file=fields[4], offset=offset, file_bytes=size,
                           sectors=(size - offset) // sector_bytes))
    return tracks


class DataTrack:
    def __init__(self, gdi, track):
        self.track = track
        if track['sector_bytes'] not in (2048, 2352):
            raise ValueError('Only 2048-byte data and 2352-byte MODE1 tracks are supported')
        self.stream = (gdi.parent / track['file']).open('rb')

    def chunks(self, relative_sector, byte_count):
        track = self.track
        sectors = (byte_count + 2047) // 2048
        if byte_count < 0 or relative_sector < 0 or relative_sector + sectors > track['sectors']:
            raise ValueError('Extent outside selected data track')
        stride = track['sector_bytes']
        self.stream.seek(track['offset'] + relative_sector * stride)
        while sectors:
            count = min(sectors, 256)
            raw = self.stream.read(count * stride)
            if len(raw) != count * stride:
                raise ValueError('Truncated data track')
            if stride == 2352:
                if any(raw[pos + 15] != 1 for pos in range(0, len(raw), stride)):
                    raise ValueError('Expected MODE1 raw sectors')
                data = b''.join(raw[pos + 16:pos + 2064] for pos in range(0, len(raw), stride))
            else:
                data = raw
            data = data[:byte_count]
            yield data
            byte_count -= len(data)
            sectors -= count

    def read(self, relative_sector, byte_count):
        return b''.join(self.chunks(relative_sector, byte_count))


def both_endian(data, offset, width):
    little = int.from_bytes(data[offset:offset + width], 'little')
    big = int.from_bytes(data[offset + width:offset + 2 * width], 'big')
    if little != big:
        raise ValueError('ISO9660 little/big-endian values disagree')
    return little


def directory_record(record):
    if len(record) < 34 or record[0] != len(record):
        raise ValueError('Malformed ISO9660 directory record')
    if record[1] or record[26] or record[27] or record[25] & 0x80:
        raise ValueError('Extended attributes, interleaving, and multi-extent files are not supported')
    name_length = record[32]
    if 33 + name_length > len(record):
        raise ValueError('Truncated directory name')
    return {
        'extent_lba': both_endian(record, 2, 4), 'bytes': both_endian(record, 10, 4),
        'directory': bool(record[25] & 2), 'name_bytes': record[33:33 + name_length],
        'recorded_date': list(record[18:25]),
    }


def audit(gdi, extraction_directory=None):
    tracks = parse_gdi(gdi)
    candidates = [t for t in tracks if t['kind'] == 4 and t['lba'] >= 45000]
    if not candidates:
        raise ValueError('No high-density data track found; CD/self-boot images are outside this tool scope')
    track = min(candidates, key=lambda t: t['lba'])
    reader = DataTrack(gdi, track)
    try:
        ip = reader.read(0, 32768)
        if ip[:16].rstrip(b' ') != b'SEGA SEGAKATANA':
            raise ValueError('Expected a Dreamcast IP header at high-density track start')
        header = {key: text_field(ip, start, size) for key, start, size in (
            ('hardware_id', 0, 16), ('maker_id', 16, 16), ('device_info', 32, 16),
            ('area_symbols', 48, 8), ('peripheral_flags', 56, 8),
            ('product_number', 64, 10), ('product_version', 74, 6),
            ('release_date', 80, 8), ('boot_filename', 96, 16),
            ('software_company', 112, 16), ('title', 128, 128),
        )}
        header['windows_ce_flag'] = chr(ip[62])
        header['vga_flag'] = chr(ip[61])
        pvd = reader.read(16, 2048)
        if pvd[:7] != b'\x01CD001\x01':
            raise ValueError('Expected ISO9660 primary volume descriptor at sector 16')
        if both_endian(pvd, 128, 2) != 2048:
            raise ValueError('Only 2048-byte ISO logical blocks are supported')
        root = directory_record(pvd[156:156 + pvd[156]])
        lba_origin = track['lba'] if root['extent_lba'] >= track['lba'] else 0
        files, directories, seen = [], [], set()

        def walk(entry, parent, depth=0):
            if depth > 32 or entry['bytes'] > 16 * 1024 * 1024:
                raise ValueError('Directory exceeds supported bounds')
            identity = (entry['extent_lba'], entry['bytes'])
            if identity in seen:
                raise ValueError('Cyclic/aliased directory extent')
            seen.add(identity)
            data = reader.read(entry['extent_lba'] - lba_origin, entry['bytes'])
            pos = 0
            while pos < len(data):
                length = data[pos]
                if not length:
                    pos = (pos // 2048 + 1) * 2048
                    continue
                if pos % 2048 + length > 2048 or pos + length > len(data):
                    raise ValueError('Directory record crosses a sector/end boundary')
                item = directory_record(data[pos:pos + length])
                pos += length
                name_bytes = item.pop('name_bytes')
                if name_bytes in (b'\0', b'\1'):
                    continue
                name = name_bytes.decode('ascii').split(';', 1)[0]
                if not name or name in ('.', '..') or any(c in name for c in '/\\:'):
                    raise ValueError('Unsafe ISO path component')
                item['path'] = f'{parent}/{name}' if parent else name
                if item.pop('directory'):
                    directories.append(item)
                    walk(item, item['path'], depth + 1)
                else:
                    files.append(item)

        walk(root, '')
        if len({f['path'].casefold() for f in files}) != len(files):
            raise ValueError('Duplicate/case-colliding file paths')
        if extraction_directory:
            extraction_directory.mkdir(parents=True, exist_ok=False)
            (extraction_directory / 'IP.BIN').write_bytes(ip)
        for item in files:
            sha1, sha256 = hashlib.sha1(), hashlib.sha256()
            destination = None
            if extraction_directory:
                output_path = extraction_directory / item['path']
                output_path.parent.mkdir(parents=True, exist_ok=True)
                destination = output_path.open('xb')
            try:
                for chunk in reader.chunks(item['extent_lba'] - lba_origin, item['bytes']):
                    sha1.update(chunk)
                    sha256.update(chunk)
                    if destination:
                        destination.write(chunk)
            finally:
                if destination:
                    destination.close()
            item['sha1'], item['sha256'] = sha1.hexdigest(), sha256.hexdigest()
        return {
            'gdi': gdi.name, 'tracks': tracks, 'ip_header': header,
            'ip_bin_sha256': hashlib.sha256(ip).hexdigest(),
            'iso': {
                'volume_id': text_field(pvd, 40, 32), 'system_id': text_field(pvd, 8, 32),
                'volume_blocks': both_endian(pvd, 80, 4), 'extent_lba_origin': lba_origin,
                'creation_date_raw': text_field(pvd, 813, 17),
            },
            'file_count': len(files), 'total_file_bytes': sum(f['bytes'] for f in files),
            'directories': directories, 'files': files,
            'limitations': 'One high-density MODE1 data track; ISO9660 primary names only. '
                           'No descrambling, disassembly, or execution. Unsupported extents fail explicitly.',
        }
    finally:
        reader.stream.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('gdi', type=Path)
    parser.add_argument('--output', type=Path, required=True, help='JSON inventory path')
    parser.add_argument('--extract', type=Path, help='New directory for private extracted files and IP.BIN')
    args = parser.parse_args()
    protected = {args.gdi.resolve()}
    protected.update((args.gdi.parent / track['file']).resolve() for track in parse_gdi(args.gdi))
    if args.output.resolve() in protected:
        parser.error('Output must not overwrite the GDI or a track file')
    if args.extract and args.output.resolve().is_relative_to(args.extract.resolve()):
        parser.error('Keep the report outside the extracted filesystem directory')
    result = audit(args.gdi, args.extract)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({key: result[key] for key in ('ip_header', 'iso', 'file_count', 'total_file_bytes')}, indent=2))
    print(f'Inventory: {args.output}')


if __name__ == '__main__':
    main()
