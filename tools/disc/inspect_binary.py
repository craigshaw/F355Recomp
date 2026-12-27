#!/usr/bin/env python3
"""Hash a binary and collect bounded string/address clues, without executing it."""
import argparse
import collections
import hashlib
import json
from pathlib import Path
import re
import struct


CLUE = re.compile(r'SEGA|KATANA|KAMUI|NINJA|GDFS|GD[-_]?ROM|SHC|SH-4|HITACHI|'
                  r'CRI|ADX|AICA|ARM7|DREAM\s*PASSPORT|DREAMCAST|WINDOWS\s*CE|'
                  r'\.BIN\b|\.DRV\b|\.AFS\b|\.MLT\b|\.DLL\b|\.SFD\b|'
                  r'\.C\b|\.CPP\b|199\d|200\d', re.IGNORECASE)


def inspect(path, base):
    data = path.read_bytes()
    strings = [(match.start(), match.group().decode('ascii'))
               for match in re.finditer(rb'[\x20-\x7e]{5,}', data)]
    clues = [{'offset': f'0x{offset:x}', 'text': value[:240]}
             for offset, value in strings if CLUE.search(value)]
    regions = collections.Counter()
    for offset in range(0, len(data) - 3, 4):
        value = struct.unpack_from('<I', data, offset)[0]
        if 0x8c000000 <= value < 0x8d000000:
            regions['cached_main_ram'] += 1
        elif 0xac000000 <= value < 0xad000000:
            regions['uncached_main_ram'] += 1
        elif 0xa0000000 <= value < 0xa1000000:
            regions['p2_low_physical_memory_or_devices'] += 1
    return {
        'file': path.name, 'bytes': len(data),
        'sha1': hashlib.sha1(data).hexdigest(), 'sha256': hashlib.sha256(data).hexdigest(),
        'assumed_load_base': f'0x{base:08x}',
        'assumed_loaded_end_exclusive': f'0x{base + len(data):08x}',
        'starts_with_elf': data.startswith(b'\x7fELF'), 'starts_with_mz': data.startswith(b'MZ'),
        'first_32_bytes_hex': data[:32].hex(),
        'first_16_u16_le': [f'{value[0]:04x}' for value in struct.iter_unpack('<H', data[:min(32, len(data) // 2 * 2)])],
        'ascii_string_count': len(strings), 'clue_count': len(clues), 'clues': clues[:200],
        'aligned_word_address_clues': dict(regions),
        'limitations': 'Strings/address-like words are clues, not code or function identification. '
                       'The base is supplied/assumed, not recovered. No execution or descrambling.',
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('--base', type=lambda s: int(s, 0), default=0x8c010000)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    if args.output and args.output.resolve() == args.binary.resolve():
        parser.error('Output must not overwrite the input binary')
    result = json.dumps(inspect(args.binary, args.base), indent=2) + '\n'
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(result, encoding='utf-8')
    else:
        print(result, end='')


if __name__ == '__main__':
    main()
