# How F355 runs

The [recompiler](../src/recompiler/) translates covered regions of the
Dreamcast executable from SH-4 to C++. MSVC compiles them for x64.
The [runtime](../src/runtime/) keeps the original registers, memory
addresses and cycle timing. If execution reaches an untranslated address,
the game stops and [writes a report](playing.md#reporting-a-problem).
There is no SH-4 interpreter in the standalone game.

## Runtime and dependencies

- [F355](../src/runtime/CMakeLists.txt) handles scheduling, memory, file
  transfers, controllers and saves. The launcher also manages disc import.
- The [Flycast fork](https://github.com/craigshaw/flycast) supplies PowerVR
  graphics and AICA sound, including the ARM7 audio processor and DSP.
  Only the [backends and their shared support code](../src/runtime/av/)
  use Flycast core headers. The build also sources independent libraries
  such as SDL and libchdr from that checkout.
- [dream-recomp](https://github.com/phobos665/dream-recomp) decodes SH-4
  instructions, tracks constant values and emits floating-point functions.
  At runtime F355 uses those [compiled functions](../src/runtime/cpu/kernels.cpp)
  and dream-recomp's [sine and cosine table](../src/runtime/cpu/fast_angles.cpp).

The parent repository pins both dependencies. Their licenses and third-party
notices remain in the respective submodules. The [build check](../tests/flycast/check_boundary.py)
audits compiler inputs and compares the game with builds that replace one
or both backends.

## Checking a translation

The separate [Flycast research host](../tools/flycast/run.ps1) records
instruction traces and block coverage for comparison. A block in a trace
is a candidate for recompilation. Verify its bytes against the disc image,
then test the translated path with the same inputs in the standalone build.

The research host enters the USA executable at `0xac010000`, the uncached alias
of physical address `0x0c010000`. The jump at `0xac01000a` executes its
delay slot at `0xac01000c` before reaching `0xac010018`. The
[discovery pass](../src/recompiler/discovery/roots.py) records that entry
alias when building the code map.

See [Build and test](../tools/README.md) for the standalone checks.
