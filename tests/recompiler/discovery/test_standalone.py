"""Disc-free checks for guarded emission, profiling and source identity."""
from pathlib import Path
import tempfile
import tomllib
import unittest
from unittest.mock import patch

import fast_trace
from roots import BASE
import standalone
import standalone_fast as fast
import standalone_graph as guarded


class StandaloneTests(unittest.TestCase):
    def test_region_recovers_delay_slot_from_selected_instruction(self):
        ops = {BASE: 0x0009, BASE + 2: 0x000b, BASE + 4: 0x0009}
        r = fast.region(ops, BASE, 'branch', 1)
        self.assertEqual(r, dict(entry=BASE, linear=[BASE], branch=BASE + 2, slot=BASE + 4))
        del ops[BASE + 4]
        with self.assertRaises(ValueError):
            fast.region(ops, BASE, 'branch', 1)

    def test_resume_and_fetch_guards(self):
        ops = {BASE: 0x0009, BASE + 2: 0x000b, BASE + 4: 0x0009}
        code = '\n'.join(guarded.unit(0, list(ops), ops, {BASE}, BASE))
        self.assertEqual(code.count(':goto L'), 3)
        self.assertEqual(code.count('if(!b.linked)'), 3)
        self.assertIn('b.step<op_0009>', code)
        self.assertIn('b.branch<control_000b>', code)
        self.assertEqual(code.count('if(b.fast())'), 1)
        self.assertIn('b.ctx.backend.fastEnabled()', code)

    def test_wheel_steering_is_site_specific(self):
        pc = 0x0c04088e
        ops = {pc: 0x6203, pc+2: 0x6203}
        body = '\n'.join(guarded.unit(0, list(ops), ops, {pc}, None))
        result = guarded.wheel_transfer(body)
        self.assertIn('takeCommand<op_6203,State,Memory>>(0x6203u)', result)
        self.assertEqual(result.count('b.step<op_6203>'), 1)
        with self.assertRaises(ValueError):
            guarded.wheel_transfer(body.replace('0x6203u', '0x0009u', 1))
        code = fast.emit([fast.region(ops, pc, 'run', 2)], ops, native=True)
        # Both full and budget-limited execution use the same transfer.
        self.assertEqual(code.count('takeCommand<op_6203>'), 2)
        self.assertEqual(code.count('if(op_6203(s,memory,false)'), 2)

    def test_camera_yaw_is_site_specific(self):
        pc = 0x0c02425c
        ops = {pc: 0x04bd, pc+2: 0x04bd}
        body = '\n'.join(guarded.unit(0, list(ops), ops, {pc}, None))
        result = guarded.camera_transfer(body)
        self.assertIn('cameraYaw<op_04bd,State,Memory>>(0x04bdu)', result)
        self.assertEqual(result.count('b.step<op_04bd>'), 1)
        with self.assertRaises(ValueError):
            guarded.camera_transfer(body.replace('0x04bdu', '0x0009u', 1))
        code = fast.emit([fast.region(ops, pc, 'run', 2)], ops, native=True)
        self.assertEqual(code.count('cameraYaw<op_04bd>'), 2)
        self.assertEqual(code.count('if(op_04bd(s,memory,false)'), 2)

    def test_stale_alternative_has_own_guard(self):
        text = guarded.variants([(BASE, 9)])
        self.assertIn('if(opcode!=0x0009u) return false;', text)
        self.assertIn('b.apply<op_0009>(opcode)', text)
        self.assertIn('default: return false;', text)

    def test_return_from_exception_uses_the_runtime_slot_handler(self):
        self.assertNotIn('control_002b', guarded.definitions([0x002b]))
        text = '\n'.join(guarded.unit(0, [BASE], {BASE: 0x002b}, set(), None))
        self.assertIn('if(!b.rte()) return b.done;', text)

    def test_poll_charge_uses_whole_trace(self):
        data = dict(entry=BASE, target=BASE + 64, saved=14, call_register=1,
                    main=[9] * 14, callee=[9] * 5, exit=BASE + 28)
        with patch.object(fast_trace, 'stable_reads', return_value=[(1, 0)]):
            text = '\n'.join(fast_trace.emit_trace(data, batch=True))
        self.assertIn('transition=plan.row(initial)[19]', text)
        self.assertIn('charge=transition.cycles*cycles.aotRatio()', text)

    def test_joined_entry_excludes_standalone_delay_slot(self):
        profile = dict(dispatch={'run_2': [BASE, BASE + 6], 'branch_0': [BASE + 4]},
                       inline={'branch_1': [BASE + 2]}, resume=[], integer={},
                       poll_loop=BASE, poll_leaf=BASE + 8, **{k: [] for k in fast.SPECIAL})
        words = {BASE + 2*i: 9 for i in range(5)}
        words[BASE + 4] = 0x000b
        with patch.object(fast, 'discover', return_value=[{'entry': BASE}]):
            runs, _, _, hooks = fast.schedule(profile, words)
        self.assertEqual(hooks, {BASE, BASE + 2})
        self.assertEqual(runs[1]['connected'], [BASE + 4])
        self.assertNotIn('connected', runs[2])

    def test_scheduling_hints_only(self):
        with fast.PROFILE.open('rb') as f:
            data = tomllib.load(f)
        entries = [p for key in ('inline', 'dispatch', 'reentry') for group in data[key].values() for p in group]
        self.assertEqual(len(entries), len(set(entries)))
        self.assertTrue(set(data['batched_counters']) <= set(data['onchip_entries']))
        self.assertIn(data['poll_loop'], entries)
        self.assertTrue(all(0xc000000 <= pc < 0xd000000 and not pc & 1 for pc in entries))

    def test_reentry_keeps_the_branch_and_slot_together(self):
        words = {BASE: 0xe100, BASE+2: 0x000b, BASE+4: 0x0009}
        runs = fast.reentries({'branch_1': [BASE]}, words)
        self.assertEqual(fast.addresses(runs[0]), list(words))
        for hints in ({'run_2': [BASE]}, {'run_1': [BASE, BASE]}, {'branch_0': [BASE]}):
            with self.assertRaises(ValueError):
                fast.reentries(hints, words)
        for slot in (0x002b, 0x000b, 0x0183, 0xd012):
            with self.assertRaises(ValueError):
                fast.reentries({'branch_1': [BASE]}, {**words, BASE+4: slot})
        pc = guarded.CALL_SITE
        with self.assertRaises(ValueError):
            fast.reentries({'branch_0': [pc]}, {pc: 0x410b, pc+2: 9})

    def test_kernel_identity_and_input_validation(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            first = root / 'first.cpp'
            first.write_bytes(b'one\r\n')
            (root / 'second.cpp').write_bytes(b'two\n')
            names = ['first.cpp', 'second.cpp']
            old = standalone.kernel_hash(root, names)
            first.write_bytes(b'one\n')
            self.assertEqual(standalone.kernel_hash(root, names[::-1]), old)
            first.write_bytes(b'changed\n')
            self.assertNotEqual(standalone.kernel_hash(root, names), old)
            with self.assertRaisesRegex(ValueError, 'Unverified'):
                standalone.generate(first, root / 'generated')
            self.assertFalse((root / 'generated').exists())
