"""Translate one explicitly selected SH-4 block to a C++ function using runtime.h.

Input JSON: {"pc": integer, "source_hex": "..."}; output must be a new file.
Additional inventory fields may be present. MMU-enabled contexts are rejected.
"""
import argparse
import json
from pathlib import Path

from sh4 import emit_function


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("block_json",type=Path); p.add_argument("output_cpp",type=Path)
    a=p.parse_args()
    row=json.loads(a.block_json.read_text())
    if row.get("mmu",False): raise ValueError("MMU-enabled translation is unsupported")
    source=emit_function("translated_block",row["pc"],bytes.fromhex(row["source_hex"]))
    with a.output_cpp.open("x",encoding="utf-8") as out:
        out.write('// Generated guest code; retain privately when derived from a game.\n#include "runtime.h"\n\n'+source+'\n')
    print(a.output_cpp)


if __name__=="__main__": main()
