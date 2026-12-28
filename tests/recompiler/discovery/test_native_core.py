"""Guard the split between private kernels, hot dispatch and the comparison host."""
import unittest

import native_core as core


def driving_source():
    pages = ["nullptr"] * 4096
    pages[16] = "page_c010"
    return '''#include "debug/f355_fast_impl.h"
namespace f355fast {
u32 chain_c010000(Sh4Context&,Sh4Cycles&,u32,u64);
namespace driving {
u32 region_c010000(Sh4Context&,Sh4Cycles&,u32,u64);
static const u16 page_c010[2048]={2,0,1};
static const u16* const pages[4096]={PAGES};
u16 lookup(u32 pc) { const auto page=pages[(pc-0x0c000000u)>>12]; return page?page[(pc&4095)>>1]:0; }
}
using Handler=u32(*)(Sh4Context&,Sh4Cycles&,u32,u64);
static const Handler handlers[]={nullptr,block_c010004,chain_c010000};
u32 drivingGenerated() { remaining-=n+slots; }'''.replace("PAGES", ",".join(pages))


class NativeCore(unittest.TestCase):
    def test_pinned_kernel_tail_is_removed_only_with_matching_bindings(self):
        kernel = "void f355_fp_f010(Ctx&, Memory&) {}\n"
        tail = '#include "debug/f355_fp.h"\nResult fp_f010(State&) {}\n'
        self.assertEqual(core.kernels(kernel + tail), kernel)
        for source in [kernel, tail, kernel + tail.replace("f010", "f011")]:
            with self.assertRaises(ValueError):
                core.kernels(source)

    def test_trace_and_ordinary_entry_must_agree(self):
        source = '''#include "debug/f355_fast_impl.h"
namespace f355fast {
u32 trace_c010000(Sh4Context& ctx,Sh4Cycles& cycles,u32 budget,u64 remaining) {}
}
namespace f355fast {
return n?n:driving::region_c010000(ctx,cycles,budget,remaining);
}'''
        body, pc = core.retained(source)
        self.assertEqual(pc, "c010000")
        self.assertIn("trace(Context& ctx,Totals& totals", body)
        self.assertNotIn("Sh4", body)
        with self.assertRaises(ValueError):
            core.retained(source.replace("region_c010000", "region_c010002"))

    def test_dispatch_preserves_trace_priority_and_slot_limit(self):
        source = driving_source()
        result = core.dispatch(source, "c010000")
        self.assertIn("nullptr,retained::block_c010004,region_c010000", result)
        self.assertLess(result.index("retained::trace(ctx"), result.index("n=handler(ctx"))
        self.assertIn("remaining-=n+(totals.slots-slots)", result)
        with self.assertRaises(ValueError):
            core.dispatch(source.replace("chain_c010000};", "region_c010000};"), "c010000")

    def test_direct_table_keeps_holes_and_stops_after_last_page(self):
        result = core.dispatch(driving_source(), "c010000")
        self.assertIn("Handler entries[17 * 2048]{}", result)
        self.assertIn("if (!pages[p]) continue", result)
        self.assertIn("entries[p*2048+i]=handlers[pages[p][i]]", result)
        loop = result.split("u32 dispatch(", 1)[1]
        self.assertNotIn("lookup(", loop)
        self.assertLess(loop.index("!inMainRam(ctx.pc) || (ctx.pc&1)"), loop.index("const auto index"))
        self.assertLess(loop.index("index>=std::size(direct.entries)"), loop.index("direct.entries[index]"))
        self.assertIn("if (!handler) break", loop)

    def test_changed_page_directory_is_rejected(self):
        source = driving_source()
        for bad in (source.replace("page_c010", "page_c011"), source.replace("nullptr,", "", 1),
                    source.replace("u16 lookup", "u32 lookup"), source.replace("page_c010", "nullptr")):
            with self.assertRaises(ValueError):
                core.dispatch(bad, "c010000")

    def test_reentries_only_fill_unoccupied_halfwords(self):
        text = core.dispatch(driving_source(), "c010000", [0xc010002])
        self.assertIn("entries[32769]=region_c010002;", text)
        for pc in (0xc010000, 0xc010004, 0xc010001, 0xc011000, 0x8c010002):
            with self.assertRaises(ValueError):
                core.dispatch(driving_source(), "c010000", [pc])
