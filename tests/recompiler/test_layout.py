"""Focused build-layout checks: relocation, determinism, and safe updates."""
import json
from pathlib import Path
import tempfile
import unittest
from layout import digest, publish, split_source, verify_equivalence

SOURCE = '''// Generated fixture
#include "debug/f355_aot.h"
namespace f355aot {
static Result op_0009(State& s, Memory& mem, bool delay) {
  return Result::Applied;
}
static Control control_a000(const State& s) { return {s.pc+2u,true,true,false,false}; }
Result fp_f200(State&,Memory&,bool);
static void block_0(BlockExecution& b) {
  if (!b.step<op_0009>(0u,0x0009u)) return;
  b.branch<control_a000>(1u,0xa000u);
}
static void block_1(BlockExecution& b) {
  if (!b.step<fp_f200,true,true>(2u,0xf200u)) return;
}
const Entry entries[]={
  {0x0ce00000u,0x0009u,op_0009,block_0,0,nullptr,false},
  {0x0ce00100u,0xf200u,fp_f200,block_1,0,nullptr,true},
};
const size_t entryCount=sizeof(entries)/sizeof(entries[0]);
const char* identity="fixture";
}
'''


class LayoutTests(unittest.TestCase):
    def test_relocation_and_determinism(self):
        files = split_source(SOURCE, [0x0ce00000, 0x0ce00002], 8)
        self.assertEqual(files, split_source(SOURCE, [0x0ce00000, 0x0ce00002], 8))
        self.assertEqual(verify_equivalence(SOURCE, files)['units'], 2)
        changed = split_source(SOURCE.replace('return Result::Applied;', 'return Result::Memory;'),
                               [0x0ce00000, 0x0ce00002], 8)
        self.assertEqual(sum(files[name] != changed[name] for name in files), 2)
        with self.assertRaisesRegex(ValueError, 'bodies differ'):
            verify_equivalence(SOURCE, changed)
        shard = next(name for name, text in files.items() if 'void block_1(BlockExecution& b) {' in text)
        self.assertIn('Result fp_f200(State&,Memory&,bool);', files[shard])
        self.assertNotIn('static Result op_0009', files[shard])

    def test_publish_unchanged_and_modified(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary); staging = root/'stage'; output = root/'output'
            staging.mkdir()
            (staging/'live.cpp').write_bytes(b'original')
            (staging/'live.json').write_text(json.dumps({'generated_files':{'live.cpp':digest(b'original')}}))
            self.assertEqual(len(publish(staging, output)), 2)
            before = {p.name:p.stat().st_mtime_ns for p in output.iterdir()}
            self.assertEqual(publish(staging, output, update=True), [])
            self.assertEqual(before, {p.name:p.stat().st_mtime_ns for p in output.iterdir()})
            with self.assertRaises(FileExistsError):
                publish(staging, output)
            (output/'live.cpp').write_bytes(b'local edit')
            with self.assertRaisesRegex(ValueError, 'outside generator'):
                publish(staging, output, update=True)

    def test_unmanaged_collision_and_path(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary); staging = root/'stage'; output = root/'output'
            staging.mkdir(); output.mkdir()
            (output/'live.cpp').write_bytes(b'managed')
            (output/'live.json').write_text(json.dumps({'generated_files':{'live.cpp':digest(b'managed')}}))
            (output/'live-unit-000.cpp').write_bytes(b'user file')
            (staging/'live-unit-000.cpp').write_bytes(b'new')
            with self.assertRaisesRegex(ValueError, 'unmanaged'):
                publish(staging, output, update=True)
            (output/'live.json').write_text(json.dumps({'generated_files':{'../escape':digest(b'')}}))
            with self.assertRaisesRegex(ValueError, 'Unsafe'):
                publish(staging, output, update=True)


if __name__ == '__main__':
    unittest.main()
