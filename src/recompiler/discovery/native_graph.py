"""Re-emit guarded operations, preserving the retained graph, tables and fast hooks."""
import argparse
from functools import lru_cache
import json
from pathlib import Path
import re
import tomllib
from native_core import complete
from standalone_fast import PROFILE, emit_reentries, reentries

from live_pilot import emit_static
from live import emit_control
from dream_live.fp import descriptor
from native_unit import generate as driving, publish
from roots import digest, read
from sh4 import decode

SHARD = re.compile(r"(units|expansion)-\d+\.cpp")
SPECIAL = {"dispatch.cpp", "expansion-dispatch.cpp", "slots.cpp", "expansion-variants.cpp"}
TEMPLATE = "template<bool Direct,bool Linked> "
OLD = "f355static::detail"
NEW = "f355::cpu::guarded"


@lru_cache(maxsize=None)
def operation(op):
    if decode(0, op, host=True).flow != "linear":
        return emit_control(op)
    code = emit_static(op, native=True, guarded=True)
    # The register expressions are shared with the driving emitter. Guarded
    # accesses must deliver FD exceptions and apply arbitrary FPSCR writes.
    code = (code.removeprefix("template<bool Direct>\n")
            .replace("Memory<Direct>", "Memory")
            .replace("if (s.ctx.sr.FD) throw SH4ThrownException(s.pc-2,Sh4Ex_FpuDisabled);", "s.requireFp();")
            .replace("Sh4Context::UpdateFPSCR(&s.ctx);", "s.ctx.backend.updateFp();")
            .replace("s.ctx.sr.getFull()", "(s.cpu.status() | s.t())")
            .replace("s.ctx.fpscr.full", "s.cpu.fpscr")
            .replace("s.ctx.fpscr.SZ", "s.cpu.wide()"))
    return re.sub(r"s\.ctx\.(?!backend\.|direct\b)", "s.cpu.", code)


@lru_cache(maxsize=None)
def original(op):
    i = decode(0, op, host=True)
    return emit_static(op) if i.flow == "linear" else emit_control(op)


def definitions(source, fp):
    """Check every original helper before replacing it. Keep all graph labels verbatim."""
    header, rest = source.split("namespace " + OLD, 1)
    suffix, body = rest.split(" {\n", 1)
    ops = [int(code, 16) for code in re.findall(r"^static (?:Result op|Control control)_([0-9a-f]{4})\(", body, re.M)]
    if ops != sorted(set(ops)):
        raise ValueError("Duplicate or out of order operation")
    expected = "".join(original(op) + "\n" for op in ops)
    # The original bootstrap predates the fourth BIOS entry in the expansion.
    # Preserve its narrower guard in those shards only.
    extra = " && site!=0x0c001008u"
    base_bios = 0x085b in ops and not suffix and extra not in body
    if base_bios:
        expected = expected.replace(extra, "")
    if not body.startswith(expected):
        raise ValueError("Retained operations differ from the SH-4 emitter")
    kernels = {op for op in ops if decode(0, op, host=True).kind == "external_fp"}
    if kernels != {int(code, 16) for code in re.findall(r"void f355_fp_([0-9a-f]{4})\(", header)}:
        raise ValueError("Changed floating-point kernel declarations")
    fp.update(kernels)
    prefix = ('// Private generated game code. Do not distribute.\n#include "guarded.h"\n'
              f'namespace {NEW}{suffix} {{\n')
    code = "".join(operation(op) + "\n" for op in ops)
    return prefix + (code.replace(extra, "") if base_bios else code), body[len(expected):]


def camera_transfer(text):
    if 'Lc02425c:' not in text:
        return text
    pattern = r'(Lc02425c:[^:]*?b\.step<)op_04bd(>\(0x04bdu\))'
    text, changes = re.subn(pattern, r'\1::f355::presentation::cameraYaw<op_04bd,State,Memory>\2', text)
    if changes != 1:
        raise ValueError('Unexpected USA camera yaw load')
    return '#include "../presentation/look_behind.h"\n' + text


def wheel_transfer(text):
    """Specialise only the steering result move, keeping its fetch and timing guards."""
    if 'Lc04088e:' not in text:
        return text
    pattern = r'(Lc04088e:[^:]*?b\.step<)op_6203(>\(0x6203u\))'
    text, changes = re.subn(pattern, r'\1::f355::wheel::takeCommand<op_6203,State,Memory>\2', text)
    if changes != 1:
        raise ValueError('Unexpected USA steering transfer')
    return '#include "../input/wheel_command.h"\n' + text


def shard(body):
    # One CFG instead of four template instantiations. Both diagnostic
    # switches are immutable within a dispatch. Each operation is still a
    # compile-time target, including those at internal resume labels.
    body, marker, instantiations = body.partition("template u32 unit_")
    units = re.findall(r"^template<bool Direct,bool Linked> u32 unit_(\d+)\(", body, re.M)
    expected = "".join(f"template u32 unit_{u}<{direct},{linked}>(Execution&);\n"
                       for u in units for direct in ("false", "true") for linked in ("false", "true"))
    if not units or marker + instantiations != expected + "}\n":
        raise ValueError("Changed graph instantiations")
    body = (body.replace(TEMPLATE, "")
            .replace("if constexpr(!Direct)", "if(!b.ctx.direct)")
            .replace("if constexpr(!Linked)", "if(!b.linked)")
            .replace("f355fast::enabled", "b.ctx.backend.fastEnabled()")
            .replace("++dispatches", "++counts.dispatches")
            .replace("++directLinks", "++counts.directLinks"))
    body, steps = re.subn(r"b\.step<Direct>\(0x([0-9a-f]{4})u,op_\1<Direct>\)", r"b.step<op_\1>(0x\1u)", body)
    body, branches = re.subn(r"b\.branch\(0x([0-9a-f]{4})u,control_\1\)", r"b.branch<control_\1>(0x\1u)", body)
    labels = re.findall(r"^L([0-9a-f]+):", body, re.M)
    if (len(labels) != steps + branches + body.count("b.rte()") or
            len(labels) != body.count("return b.done;\nif(!b.linked)") or
            labels != re.findall(r"^case 0x([0-9a-f]+):goto L\1;", body, re.M)):
        raise ValueError("Unrecognised instruction guard")
    return body + "}\n", len(units), labels


def dispatch(body, expansion):
    # Keep the sparse tables and both switch orderings. The caller supplies
    # the execution policy once instead of dispatching to a template pair.
    body, tail = body.split("template<bool Direct> u32 generated(", 1)
    body = body.replace(TEMPLATE, "").replace("<Direct,Linked>", "")
    if expansion:
        return body + """} namespace f355::cpu::guarded {
bool expandedContains(u32 pc) { return expansion::contains(pc); }
u32 expandedDispatch(Execution& b) { return expansion::graphGenerated(b); }
}
"""
    body = body.replace("expandedDispatch(Execution&,bool)", "expandedDispatch(Execution&)")
    return body + """u32 generatedDispatch(Execution& b) {
    if(!b.ctx.direct && b.fast()) return b.done;
    if(!graphUnit(b.ctx.pc&0x1fffffffu)) return expandedDispatch(b);
    return graphGenerated(b);
}
const char* identity=""" + tail.split("const char* identity=", 1)[1]


def slots(body):
    body = body.split("bool generatedSlot(", 1)[0]
    return (body.replace("template<bool Direct> bool slot(Sh4Context&", "bool generatedSlot(Context&")
            .replace("Memory<Direct> memory;", "Memory memory{ctx};")
            .replace("<Direct>", "").replace("++declined", "++counts.declined")
            .replace("++stale", "++counts.stale") + "}\n")


def variants(body):
    body = body.split("static const bool registered=", 1)[0]
    body = body.replace("bool step(Execution& b,u16 opcode,bool direct)", "bool variant(Execution& b,u16 opcode)")
    return re.sub(r"if\(direct\) b.apply<true>\(opcode,op_(\w+)<true>\); else b.apply<false>\(opcode,op_\1<false>\);",
                  r"b.apply<op_\1>(opcode);", body) + "}\n"


def generate(source, output):
    return migrate(source, output, driving(source, output))


def migrate(source, output, plan):
    if source.resolve() == output.resolve() or digest(source / "sources.json") != plan["manifest"]:
        raise ValueError("Expected a separate output and the driving build's AOT manifest")
    files = read(source / "sources.json")["files"]
    fp = set()
    units = 0
    sites = set()
    words = {}
    guarded = []
    for item in files:
        name = Path(item["path"]).name
        if not SHARD.fullmatch(name) and name not in SPECIAL:
            continue
        path = source / name
        if digest(path) != item["sha256"]:
            raise ValueError(f"Changed guarded input {name}")
        try:
            prefix, body = definitions(path.read_text(), fp)
        except ValueError as exc:
            raise ValueError(f"{name}: {exc}") from exc
        if SHARD.fullmatch(name):
            body, count, labels = shard(body)
            units += count
            if len(set(labels)) != len(labels) or sites.intersection(labels):
                raise ValueError(f"Duplicate dispatch address in {name}")
            sites.update(labels)
            # Use the verified step and branch guards as the selection for
            # the retained build. The disc build already has these words.
            words.update((int(pc, 16), int(op, 16)) for pc, op in re.findall(
                r"^L([0-9a-f]+): .*?if\(!b\.(?:step|branch)<[^>]+>\(0x([0-9a-f]{4})u\)", body, re.M))
        elif name == "slots.cpp":
            body = slots(body)
        elif name == "expansion-variants.cpp":
            prefix = prefix.replace(NEW + "::variants", NEW)
            body = variants(body)
        else:
            body = dispatch(body, name.startswith("expansion-"))
        text = camera_transfer(wheel_transfer(prefix + body))
        if re.search(r"Direct|Linked|Sh4Context|f355static|f355fast|dream::|SH4Thrown|f355fp", text):
            raise ValueError(f"Unconverted graph operation in {name}")
        publish(output / ("cpu-" + name), text)
        guarded.append(name)
    if (not SPECIAL.issubset(guarded) or len(guarded) != len(set(guarded)) or
            len(sites) != read(source / "generation.json")["locations"]):
        raise ValueError("Incomplete guarded graph")
    kernels = []
    for op in sorted(fp):
        kind, n, m = descriptor(op)
        kernels.append(f"F355_KERNEL({op:04x}, {kind}, {n}, {m})\n")
    publish(output / "guarded_kernels.inc", "".join(kernels))
    with PROFILE.open("rb") as stream:
        extra = reentries(tomllib.load(stream).get("reentry", {}), words)
    plan = dict(plan, originals=plan["originals"] + guarded,
                cpu=plan["cpu"] + ["cpu-" + name for name in guarded] + emit_reentries(output, extra, words),
                guarded=dict(units=units, locations=len(sites), sources=len(guarded), kernels=len(fp)))
    return complete(source, output, plan, [r["entry"] for r in extra])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    print(generate(args.source, args.output)["guarded"])
