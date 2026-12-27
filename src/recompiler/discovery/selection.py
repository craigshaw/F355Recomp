"""Select the USA standalone instruction set from two extracted disc files."""
import argparse
import hashlib
from pathlib import Path
import tomllib

from map import Walker, decoder, exact_constants
from roots import BASE, IMAGE_HASH, ROOT, encode, physical, startup_copy
from sh4 import decode

HELPER = ROOT / 'build/recomp/static-analysis/Release/f355_analysis.exe'
HINTS = ROOT / 'config/usa-selection.toml'
FILES = ROOT / 'private/native-files/usa-v1'
OUTPUT = ROOT / 'build/recomp/usa/selection.json'
IP_HASH = '2ae71b61f4bff15afcef7861fa8c6b2b3342f72f49339fd8f236901992c4e101'
IP_BASE = 0x0c008000
IP_ENTRY = 0x0c008300
# Service instructions installed by src/runtime/boot/boot.h, never read from disc.
SERVICES = (0x0c001000, 0x0c001004, 0x0c001006, 0x0c001008)
TRAP = 0x085b
HANDLERS = (0x0c00f500, 0x0c00fa00)


def checked(path, expected):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError(f'Expected the unmodified USA MK-0100 {path.name}')
    return data


def boot_image(program, ip):
    """Map the boot and installed versions without mutating the original files."""
    bootstrap = bytearray(ip)
    # Nine instructions from the same executable sequence at each handler.
    # Later words (including literal pools) retain their own bootstrap mapping.
    for pc in HANDLERS:
        offset = pc - IP_BASE
        bootstrap[offset:offset + 18] = program[0x1a5c:0x1a5c + 18]
    regions = [
        dict(id='main', physical=BASE, size=len(program), file_offset=0),
        startup_copy(program),
        dict(id='disc_bootstrap', physical=IP_BASE, size=len(ip), file_offset=len(program)),
    ]
    return program + bootstrap, regions


def hints(path):
    with path.open('rb') as f:
        data = tomllib.load(f)
    entries = [IP_ENTRY, BASE]
    for group in data['entry'].values():
        entries.extend(group)
    stops = set(data['stop'])
    if (len(set(entries)) != len(entries) or len(stops) != len(data['stop'])
            or stops.intersection(entries) or any(physical(p) != p for p in entries + data['stop'])):
        raise ValueError('Invalid or conflicting selection addresses')
    return entries, stops


class SelectionWalker(Walker):
    """Leave the same strict dispatch gaps as the maintained translation."""

    def __init__(self, image, regions, table, entries, stops):
        super().__init__(image, regions, table, [dict(physical=p) for p in entries])
        self.stops = stops

    def decode(self, pc):
        if pc in self.stops:
            return None
        return super().decode(pc)


def discover(walker, resolve):
    """Grow the graph in place. Reject any inference invalidated by a new entry."""
    previous = {}
    for _ in range(16):
        walker.walk()
        # Re-scan block boundaries after every round. Only main-image queries
        # are valid against 1ST_READ.BIN. Copied code uses explicit entries.
        resolved = resolve(walker.queries())
        targets = {pc: row['target_virtual'] for pc, row in resolved.items()}
        if not previous.items() <= targets.items():
            raise ValueError('New block boundary invalidated a constant target')
        if targets == previous:
            return
        for pc in sorted(resolved.keys() - previous.keys()):
            walker.edge(pc, 'constant_target', resolved[pc]['target'], 'constant')
        previous = targets
    raise ValueError('Selection did not converge')


def validate_gaps(walker):
    stopped = set()
    for (pc, kind, target), gap in walker.gaps.items():
        if kind in ('dynamic', 'system'):
            continue
        if target in walker.stops and gap['reason'] == 'outside_mapped_regions':
            stopped.add(target)
        else:
            raise ValueError(f"Unexpected gap at {pc:#x}: {gap['reason']}")
    if stopped != walker.stops:
        raise ValueError('Unused selection stop')


def validate_literals(walker):
    # The two installed handlers overlap data from a different boot phase.
    overlaps = {p for start, size in walker.literals for p in range(start, start + size, 2)
                if p in walker.nodes}
    expected = {pc + i for pc in HANDLERS for i in (20, 22)}
    expected.update(range(0x0c00fa00, 0x0c00fa0c, 2))
    if overlaps != expected:
        raise ValueError('Changed bootstrap literal/code overlaps')


def selection(locations, ip):
    # Before handler installation, the first six words at FA00 are data.
    # Only the following three original words are also executable. Emit both
    # versions at those PCs so dispatch can check the live instruction.
    variants = {}
    for pc in range(0x0c00fa0c, 0x0c00fa12, 2):
        offset = pc - IP_BASE
        op = int.from_bytes(ip[offset:offset + 2], 'little')
        if pc not in locations or locations[pc] == op or decode(pc, op, host=True).flow != 'linear':
            raise ValueError(f'Invalid bootstrap variant at {pc:#x}')
        variants[pc] = op
    external = []
    for op in sorted(set(locations.values()) | set(variants.values())):
        kind = decode(0, op, host=True).kind
        if kind == 'unsupported':
            raise ValueError(f'Unsupported SH-4 operation {op:#06x}')
        if kind == 'external_fp':
            external.append(op)
    return dict(schema=1, locations=sorted(locations.items()), variants=sorted(variants.items()),
                external_fp=external)


def generate(files):
    binary = files / '1ST_READ.BIN'
    program = checked(binary, IMAGE_HASH)
    ip = checked(files / 'IP.BIN', IP_HASH)
    if not HELPER.is_file():
        raise ValueError('Run ./tools/build.ps1 -Target Analysis first')
    image, regions = boot_image(program, ip)
    entries, stops = hints(HINTS)
    walker = SelectionWalker(image, regions, decoder(HELPER), entries, stops)
    discover(walker, lambda queries: exact_constants(HELPER, binary, queries))
    validate_gaps(walker)
    validate_literals(walker)
    locations = {pc: node['opcode'] for pc, node in walker.nodes.items()}
    locations.update(dict.fromkeys(SERVICES, TRAP))
    return selection(locations, ip)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--files', type=Path, default=FILES, help='Directory with IP.BIN and 1ST_READ.BIN')
    args = parser.parse_args()
    try:
        result = generate(args.files)
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    OUTPUT.write_bytes(encode(result).encode())
    print(f"{len(result['locations']):,} addresses, {len(result['variants'])} variants, "
          f"{len(result['external_fp']):,} external FP operations -> {OUTPUT}")


if __name__ == '__main__':
    main()
