"""Build a tiny original SH-4 ELF that executes, rewrites, then re-executes a function.

No assembler or game data required. The function returns 3, then 7 after rewriting
its MOV immediate. Results are stored at 0x8c012100 and 0x8c012104, then it loops.
"""
from pathlib import Path
import argparse
import struct


def make_probe():
    payload = bytearray(0x2108)
    ops = [
        0xD10F,  # 00: mov.l @(0x40,pc),r1 -> function 0x8c012000
        0x410B,  # 02: jsr @r1
        0x0009,  # 04: nop (delay slot)
        0xD310,  # 06: mov.l @(0x48,pc),r3 -> results 0x8c012100
        0x2302,  # 08: mov.l r0,@r3 -> 3
        0xD20E,  # 0a: mov.l @(0x44,pc),r2 -> replacement opcode 0xe007
        0x2121,  # 0c: mov.w r2,@r1 -> modify the already compiled function
        0x410B,  # 0e: jsr @r1
        0x0009,  # 10: nop (delay slot)
        0x7304,  # 12: add #4,r3
        0x2302,  # 14: mov.l r0,@r3 -> 7
        0xAFFE,  # 16: bra 0x16
        0x0009,  # 18: nop (delay slot)
    ]
    struct.pack_into('<' + 'H' * len(ops), payload, 0, *ops)
    struct.pack_into('<III', payload, 0x40, 0x8c012000, 0xe007, 0x8c012100)
    struct.pack_into('<HHH', payload, 0x2000, 0xe003, 0x000b, 0x0009)
    header = struct.pack('<16sHHIIIIIHHHHHH', b'\x7fELF\x01\x01\x01' + bytes(9),
                         2, 42, 1, 0x8c010000, 52, 84, 0, 52, 32, 1, 40, 1, 0)
    program = struct.pack('<IIIIIIII', 1, 0x100, 0x8c010000, 0x8c010000, len(payload), len(payload), 7, 4)
    return header + program + bytes(0x100 - len(header) - len(program)) + payload


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(make_probe())
    print(args.output)
