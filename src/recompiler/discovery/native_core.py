"""Complete the independent CPU source list using only pinned private inputs."""
import json
import re
from pathlib import Path
from native_unit import publish
from roots import ROOT, digest, read

LIVE = ROOT / "private/recomp/live-v8-split"
RETAINED = "fast.cpp"
DISPATCH = "driving-fast-dispatch.cpp"
EXTRA = "fp-extra.cpp"
INCLUDE = '#include "debug/f355_fast_impl.h"'
PREFIX = '#include "dispatch.h"'


def kernels(text):
    # Keep the pinned dream kernels and registrar exactly as emitted. The
    # appended research AOT wrappers are never called by standalone code.
    code, separator, wrappers = text.partition('#include "debug/f355_fp.h"')
    symbols = set(re.findall(r"void f355_fp_([0-9a-f]{4})\(", code))
    if (not separator or not symbols or
            symbols != set(re.findall(r"Result fp_([0-9a-f]{4})\(", wrappers))):
        raise ValueError("Unexpected FP kernel boundary")
    return code.rstrip() + "\n"


def retained(text):
    body, chain = text.rsplit("namespace f355fast {", 1)
    pair = re.search(r"return n\?n:driving::region_([0-9a-f]+)\(", chain)
    if not pair or body.count("u32 trace_") != 1 or "trace_" + pair[1] not in body:
        raise ValueError("Changed retained trace fallback")
    return native_blocks(body, pair[1]), pair[1]


def native_blocks(body, chain):
    body = (body.replace(INCLUDE, PREFIX)
            .replace("namespace f355fast {", "namespace f355::cpu::fast::retained {\nusing Memory = region::Ram;")
            .replace("Sh4Context& ctx,Sh4Cycles& cycles,", "Context& ctx,")
            .replace("u32 trace_" + chain + "(Context& ctx,", "u32 trace(Context& ctx,Totals& totals,")
            .replace("plan(ops)", "plan(ops,ctx.issue)").replace("plan(timingOps)", "plan(timingOps,ctx.issue)")
            .replace("block(ctx,cycles,plan)", "block(ctx,plan)")
            .replace("Memory memory{", "Memory memory{ctx,")
            .replace("if(!block.ready(budget,remaining,ops))", "if(budget<std::size(ops) || remaining<std::size(ops) || "
                     "ctx.cycle_counter<=block.timing.back().cycles*ctx.ratio || !block.matches(ops))")
            .replace("cycles.aotRatio()", "ctx.ratio").replace("cycles.aotPipeline()", "ctx.pipeline")
            .replace("transition.unit", "transition.next.unit").replace("transition.memoryOps", "transition.next.memoryOps")
            .replace("cycles.aotPipeline({initial.unit,int(s64(initial.memoryOps)+s64(repeat)*transition.next.memoryOps)});",
                     "ctx.pipeline.memoryOps += int(repeat*transition.next.memoryOps);")
            .replace("cycles.addCycles(int(repeat*charge));", "ctx.cycle_counter-=int(repeat*charge);")
            .replace("++codeChecks", "++totals.checks").replace("++rejected", "++totals.rejected")
            .replace("accountTrace(", "totals.trace(").replace("&mem_b[", "&ctx.ram["))
    return body


def direct_table(body, extra=()):
    # The retained generation maps 4 KiB pages to halfword indices. Resolve
    # those indices once, keeping the null entries and the exact handler order.
    head, lookup, tail = body.partition(
        "u16 lookup(u32 pc) { const auto page=pages[(pc-0x0c000000u)>>12]; "
        "return page?page[(pc&4095)>>1]:0; }\n")
    pages = re.search(r"static const u16\* const pages\[4096\]=\{([^}]+)\};\n$", head)
    if not lookup or not pages:
        raise ValueError("Unexpected driving lookup")
    slots = pages[1].split(",")
    used = [i for i, page in enumerate(slots) if page != "nullptr"]
    if len(slots) != 4096 or not used or any(slots[i] != f"page_{0xc000+i:x}" for i in used):
        raise ValueError("Unexpected driving pages")
    # Static storage keeps this off the thread stack. The unmapped tail of
    # main RAM needs no table, and the executable only stores sparse inputs.
    if extra:
        existing = {int(s, 16) for s in re.findall(r'(?:block|region)_([0-9a-f]+)\b', body)}
        if existing.intersection(extra):
            raise ValueError("Re-entry shadows an existing handler")
    return head + tail + handler_table(used[-1] + 1, extra)


def handler_table(page_count, extra=()):
    declarations, bindings = [], []
    for pc in extra:
        if pc & 1 or not 0x0c000000 <= pc < 0x0c000000 + page_count * 4096:
            raise ValueError(f"Re-entry outside dispatch table at {pc:#x}")
        declarations.append(f"u32 region_{pc:x}(Context&,u32,u64);\n")
        bindings.append(f"        entries[{(pc-0x0c000000)//2}]=region_{pc:x};\n")
    return "".join(declarations) + """namespace {
struct DirectHandlers {
    Handler entries[PAGE_COUNT * 2048]{};
    DirectHandlers() {
        for (unsigned p=0; p<PAGE_COUNT; ++p) {
            if (!pages[p]) continue;
            for (unsigned i=0; i<2048; ++i)
                entries[p*2048+i]=handlers[pages[p][i]];
        }
BINDINGS    }
};
const DirectHandlers direct;
}
""".replace("PAGE_COUNT", str(page_count)).replace("BINDINGS", "".join(bindings))


def dispatch(text, chain, extra=()):
    # The trace takes priority at one entry, then falls through to the
    # normal driving implementation.
    body, suffix = text.split("u32 drivingGenerated(", 1)
    if body.count("chain_" + chain) != 2 or "remaining-=n+" not in suffix:
        raise ValueError("Changed driving selection")
    body = (body.replace(INCLUDE, PREFIX)
            .replace("namespace f355fast {", "namespace f355::cpu::fast {\nnamespace retained {")
            .replace("namespace driving {", "u32 trace(Context&,Totals&,u32,u64);\n}\n")
            .replace("Sh4Context&,Sh4Cycles&,", "Context&,")
            .replace("}\nusing Handler=u32(*)(Context&,u32,u64);", "")
            .replace("driving::region_", "region_")
            .replace(f"u32 chain_{chain}(Context&,u32,u64);", "")
            .replace("chain_" + chain, "region_" + chain)
            .replace(",block_", ",retained::block_"))
    return direct_table(body, extra) + dispatch_loop(chain)


def dispatch_loop(chain):
    return """u32 dispatch(Context& ctx,u32 budget,u64 remaining,Totals& totals) {
    u32 done=0;
    while (budget && remaining && ctx.cycle_counter>0) {
        if (!inMainRam(ctx.pc) || (ctx.pc&1)) break;
        totals.lastMemory=ctx.pipeline.memoryOps;
        if (ctx.pipeline.memoryOps>std::numeric_limits<int>::max()-32 || unsigned(ctx.pipeline.unit)>=6) break;
        const auto index=(ctx.pc & (mainRamSize-1)) >> 1;
        if (index>=std::size(direct.entries)) break;
        const auto handler=direct.entries[index];
        if (!handler) break;
        const auto slots=totals.slots;
        u32 n=0;
        if (handler==region_CHAIN) n=retained::trace(ctx,totals,budget,remaining);
        if (!n) {
            ctx.checked=ctx.rejected=false;
            ctx.delayed=0;
            n=handler(ctx,budget,remaining);
            totals.checks+=ctx.checked;
            totals.rejected+=ctx.rejected;
            if (ctx.delayed) totals.trace(ctx.delayed,1);
        }
        if (!n) break;
        remaining-=n+(totals.slots-slots);
        budget-=n;
        done+=n;
    }
    return done;
}
}
""".replace("region_CHAIN", "region_" + chain)


def complete(source, output, plan, extra=()):
    hashes = {Path(f["path"]).name: f["sha256"] for f in read(source / "sources.json")["files"]}
    rest = [RETAINED, DISPATCH, EXTRA]
    if set(hashes) - set(plan["originals"]) != set(rest) or plan["host"]:
        raise ValueError("Unexpected residual game units")
    for name in rest:
        if digest(source / name) != hashes[name]:
            raise ValueError(f"Changed retained input {name}")
    base = LIVE / "fp-generated.cpp"
    if digest(base) != read(LIVE / "fp.json")["generated_sha256"]:
        raise ValueError("Changed original FP source")
    blocks, chain = retained((source / RETAINED).read_text())
    files = {"cpu-fast.cpp": blocks, "cpu-fast-dispatch.cpp": dispatch((source / DISPATCH).read_text(), chain, extra),
             "cpu-extra.cpp": kernels((source / EXTRA).read_text()), "cpu-kernels.cpp": kernels(base.read_text())}
    for name, code in files.items():
        if re.search(r'(#include "debug/|Sh4Context|Sh4Cycles|mem_b|f355fast|f355static|cycles\.)', code):
            raise ValueError(f"Residual host operation in {name}")
        publish(output / name, code)
    plan = dict(plan, originals=plan["originals"] + rest, cpu=plan["cpu"] + list(files),
                base_fp=digest(base))
    publish(output / "candidate.json", json.dumps(plan, indent=2, sort_keys=True) + "\n")
    return plan
