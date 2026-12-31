# Build inputs and tools

## Building the game

Follow [Build from source](../README.md#build-from-source) once.
The [Game target](build.ps1) accepts a USA MK-0100 CHD v5 or GDI with
its tracks. For CHD it fetches [chdman](bootstrap_chdman.ps1) on first use.

Rebuild without the disc from the repository root.

```powershell
./tools/build.ps1 -Target Game
```

The build verifies 467 files in `private/native-files/usa-v1/` and reuses
[generated C++](flycast/prepare_game.py) in `build/DiscGame/generated/` for
runtime-only changes. A different executable gets a new folder under
`private/`. Use `-Name F355-Test` to choose a folder. Existing installations
are checked and never overwritten. Keep quick saves and recordings with
their original build.

To run just [instruction selection](../src/recompiler/discovery/selection.py)
and [code generation](../src/recompiler/discovery/standalone.py) after extraction,
use `python -B tools/flycast/build_game.py --from-files --generate-only`.

### Reference build

For comparison, `./tools/flycast/build.ps1 -Standalone` still
[converts the original translation](../src/recompiler/discovery/native_graph.py)
in `private/recomp/static-v1/intro-v1/generated/` and `private/recomp/live-v8-split/`
into `build/Game/`. The [selection comparison](../tests/recompiler/discovery/verify_selection.py)
also requires retained inputs. With the saved-lap sources, discovery map,
analysis helper and FP emitter in place, run
[`intro_expansion.py`](../src/recompiler/discovery/intro_expansion.py)
to generate the opening sequence. Add `--verify` to compare a fresh
generation with the retained one. After building, run
`python -B tests/flycast/run_quick.py --intro` to test playback and Start.

## Packaging

[Packaging](flycast/package.ps1) copies the Visual C++ runtime and installs
the game with [fresh console flash and two memory cards](../src/runtime/media/defaults.h).
To defer installation until the [launcher](../docs/playing.md#first-run)
imports a disc, run the following after building.

```powershell
./tools/flycast/package.ps1 -BuildDir build/DiscGame -Name F355-Setup -ImportOnFirstRun
```

This first-run package includes [RecompLauncher support](../docs/recomplauncher.md).
Keep `recomplauncher.json` alongside `F355.exe` in the release ZIP.
The [package test](../tests/flycast/run_recomplauncher.py) checks its contents
and runs Easy Setup with a private disc.

## Checks and tests

[CI](../.github/workflows/ci.yml) checks every push and pull request.
Run `python -B tools/check_repository.py` after staging changes to check
tracked files, dependency locations and local documentation links.

After [bootstrap](bootstrap.ps1), run the native and Python tests without a disc.
Tests that need local fixtures skip when they are missing.

```powershell
./tools/build.ps1 -Target Checks
./tools/build.ps1 -Target Analysis
./tools/recomp/dream_live/build_emitter.ps1
python -B tools/test.py all
```

### Local gameplay checks

The Game target checks the [runtime dependencies](../docs/flycast-research.md)
and runs the machine tests. Use the installation folder printed by the build
to check the Championship grid and a save, restart, resume and damaged slot.
These checks use disposable saves. Keep all game data and recordings local.

```powershell
python -B tests/flycast/run_series.py grid --install private/F355-Test
python -B tests/flycast/run_quick.py --install private/F355-Test
```

## Tools

| Directory | Purpose |
| --- | --- |
| [disc](disc/) | Inspect images, extract files and verify archive contents. |
| [input](input/) | Inspect wheel and pedal input, [record virtual forces](input/README.md#record-a-virtual-force-trace), test [live centring and pulses](input/README.md#standalone-dd1-test) or [drive with feedback on the DD1](input/README.md#in-game-dd1-drive-stage-3b). |
| [recomp](recomp/) | Build analysis tools and compare translations with reference execution. |
| [flycast](flycast/) | Build and package the game or run the research host. |
