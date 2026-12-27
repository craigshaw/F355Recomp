"""Bounded integer regions using the production CFG and direct-region emitters."""
import graph
from native_unit import emit as emit_unit
from live import emit_control
from live_pilot import emit_static
from sh4 import decode


def emit_regions(fast, guarded, ops):
    """Generate a RAM-only comparison pair. Fail closed outside the supported subset."""
    lines = ['#include "region.h"', 'namespace f355::cpu::region {']
    for name, region in (("guarded", guarded), ("fast", fast)):
        addresses = region["linear"] + [region["branch"]]
        if region["slot"] is not None:
            addresses.append(region["slot"])
        pc = region["entry"]
        if addresses != list(range(pc, pc + len(addresses)*2, 2)):
            raise ValueError("Expected a contiguous region at its entry PC")
        if pc & 1 or pc < 0x0c000000 or addresses[-1] >= 0x0d000000:
            raise ValueError("Region outside aligned main RAM")
        pairs = [(address, ops[address]) for address in addresses]
        instructions = [decode(p, op, host=True) for p, op in pairs]
        if any(i.kind in ("dispload", "postload", "prestore") and i.width != 4 for i in instructions):
            raise ValueError("Only 32-bit RAM transfers are admitted")
        if name == "guarded":
            kinds = [i.kind for i in instructions]
            if (guarded["slot"] is not None or kinds[-1] not in {"bt", "bf"} or
                    set(kinds[:-1]) - {"dispload", "add", "addi", "hi", "mov"}):
                raise ValueError("Unsupported guarded integer region")
            cfg = graph.build({}, pairs)
            if len(cfg["units"]) != 1:
                raise ValueError("Expected a single guarded graph unit")
            lines += ['namespace guarded {', 'template<bool Direct> using Memory = Ram;',
                      'inline bool canonical(u32 pc) { return inMainRam(pc); }']
            emit = emit_static
            body = graph.emit(cfg, pairs, lookup=False, dispatch=False, portable=True)
        else:
            if (region["slot"] is None or instructions[-2].kind != "rts" or
                    any(i.kind not in {"prestore", "postload", "mov"}
                        for i in instructions[:-2] + instructions[-1:])):
                raise ValueError("Expected integer stack transfers and a delayed return")
            lines += ["}", emit_unit([fast], ops, native=True)]
            continue
        for op in sorted(set(code for _, code in pairs)):
            lines.append(emit_control(op) if op == ops[region["branch"]] else emit(op))
        lines += body + ['}']
    return "\n".join(lines + ['#undef F355_DRIVING_COLD', ''])
