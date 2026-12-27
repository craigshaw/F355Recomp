"""Synthetic graph shapes and boundaries. No disc or generated files needed."""
import unittest

import graph
import native_graph as native
from driving_fast import refresh_hooks


def sample():
    pairs = [(0x0c010000, 0x6103), (0x0c010002, 0x8900), (0x0c010004, 0x0009)]
    cfg = graph.build({}, pairs)
    body = graph.emit(cfg, pairs, lookup=False, dispatch=False)
    for index in range(len(cfg["units"])):
        for direct in ("false", "true"):
            for linked in ("false", "true"):
                body.append(f"template u32 unit_{index}<{direct},{linked}>(Execution&);")
    return refresh_hooks("\n".join(body + ["}", ""]), {pairs[0][0]})


class GuardedGraph(unittest.TestCase):
    def test_links_hooks_and_dispatch_entries_survive(self):
        code, _, labels = native.shard(sample())
        self.assertEqual(set(labels), {"c010000", "c010002", "c010004"})
        self.assertIn("b.step<op_6103>(0x6103u)", code)
        self.assertIn("b.branch<control_8900>(0x8900u)", code)
        self.assertIn("if(!b.ctx.direct) { if(b.fast()) goto next; }", code)
        self.assertIn("++counts.directLinks; goto Lc010002;", code)
        self.assertEqual(code.count("if(!b.linked)"), 3)

    def test_shard_rejects_misrouted_dispatch_and_wrong_operation(self):
        body = sample()
        for changed in (body.replace("goto Lc010000;", "goto Lc010002;"),
                        body.replace("op_6103", "op_6102"),
                        body.replace("<true,true>", "<false,true>")):
            with self.assertRaises(ValueError):
                native.shard(changed)

    def test_bios_guards_keep_their_original_scope(self):
        body = native.original(0x085b)
        header = "namespace f355static::detail"
        for suffix, op in [("", body.replace(" && site!=0x0c001008u", "")), ("::expansion", body)]:
            code, _ = native.definitions(header + suffix + " {\n" + op + "\n", set())
            self.assertEqual("site!=0x0c001008u" in code, bool(suffix))
            self.assertIn("s.ctx.backend.bios()", code)
        with self.assertRaisesRegex(ValueError, "Retained operations"):
            native.definitions(header + " {\n" + body.replace("0x0c001004u", "0x0c001002u") + "\n", set())

    def test_fd_checked_before_fp_transfers_and_mode_changes(self):
        for op in (0xf308, 0xf010, 0xf3fd, 0xfbfd, 0x406a, 0x4066):
            code = native.operation(op)
            self.assertIn("s.requireFp();", code)
            self.assertNotIn("Sh4Context", code)
        self.assertIn("s.ctx.backend.updateFp()", native.operation(0x4066))
        self.assertIn("s.ctx.backend.floating<0xf010>()", native.operation(0xf010))
        self.assertIn("s.ctx.backend.setStatus(s.r[0])", native.operation(0x400e))

    def test_missing_kernel_is_rejected(self):
        body = "namespace f355static::detail {\n" + native.original(0xf010) + "\n"
        with self.assertRaisesRegex(ValueError, "kernel declarations"):
            native.definitions(body, set())
