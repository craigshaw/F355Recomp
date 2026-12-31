# RecompLauncher support

[Player instructions](playing.md#recomplauncher) cover setup, switching
drivers and moving progress. The [format 1 manifest](../recomplauncher.json)
ships in the [first-run package](../tools/flycast/package.ps1). Test the
ZIP that contains the manifest, the EXE and its DLLs, `setup/F355.files`,
the README, licence and notices. Leave imported game files and player
data out of the archive.

## Storage and startup

[Locations](../src/runtime/app/installation.h) resolves two roots before the
game changes its working directory. The installation supplies the EXE
and packaged index. A nonempty `RECOMPLAUNCHER_DATA` selects the absolute
writable folder for all generated files, including the session lock,
game data, INI files, profiles, screenshots, recordings and cache. An
unusable explicit path fails the launch.

Without the override, a direct start first looks for `recompdata/game/F355.files`
beside the EXE. The index, all 467 files and the initial system images must
pass the same verification as Easy Setup. If they do, both entry points
use the same data and session lock. Otherwise the writable folder is the
installation itself. A direct start never creates `recompdata`, migrates
saves or enables `--prepare`. It respects the shared `SkipLauncher` setting
but keeps F355's standalone default if the setting is absent.

| Command | Behaviour |
| --- | --- |
| `F355.exe --prepare --disc={input:game}` | Run the native USA disc import without a window. Validate the selected image even if a good installation already exists. |
| `F355.exe --prepare` | Verify the retained 467 files and system seeds on update. Ask for the disc again if anything is missing or damaged. |
| `F355.exe` | Play with the selected driver by default under RecompLauncher. Honour Shift, an explicit launcher preference and first-run setup if Easy Setup was skipped. |

[Preparation](../src/runtime/app/application.cpp) and Play take the same
lock. Keep the disc argument in one piece. With `keeps_copy` the launcher
can omit it entirely. The [SDK](https://github.com/elripalda/RecompLauncher/blob/v0.95.0-beta.3/docs/DEVELOPERS.md#prepare-your-own-setup-step)
uses `folders.game` to find retained files and `prepare.done` to detect
a published import. The input label names both `.gdi` and `.cue` so
[descriptor selection](https://github.com/elripalda/RecompLauncher/blob/v0.95.0-beta.3/src-tauri/src/profile.rs#L2930-L2954)
passes the sheet with its relative track names.

The [importer](../src/runtime/media/import.cpp) uses a pinned SHA-256
index. CHD compression can vary, so there is no whole-image CRC requirement.
On repair the new directory is verified before publication. The previous
damaged directory is retained under `cache/game-import-*` in case it
contains other files. Standalone import still refuses an existing game
directory. The GUI executable writes progress to the inherited pipe and
returns nonzero on failure. Only rejected media emits `wrong-input game`.

## Settings and progress

The launcher and F355 both edit `[F355]` in `{data}/settings.ini`.
Keep the defaults in sync with [Settings](../src/runtime/app/settings.h).
The managed default for `SkipLauncher` is 1. Using `config.ensure` and
no launch arguments keeps Shift and the user's choice effective. Forcing
`--play` would bypass both. The controller's View/Back button opens Settings
on a fresh press. This button has no driving action.

Keep the single [save declaration](https://github.com/elripalda/RecompLauncher/blob/v0.95.0-beta.3/docs/DEVELOPERS.md#saves)
at `{data}/saves/player-*.sav`. Each profile includes A1 and A2.
Recovery copies, quick slots and device preferences stay local. The active
driver is a local preference, so a restored driver may need selecting.
Deleting a driver in F355 permanently removes its local card pair,
previous save and quick slots.

## Verification

Run the [manifest tests](../tests/flycast/test_recomplauncher.py) without
a disc. After building the standalone game and both native checks
(`standalone_start` and `profile_test` in the same directory), use the
[package test](../tests/flycast/run_recomplauncher.py) with a private USA
disc. It extracts to a temporary directory and uses the real GUI EXE.

```powershell
python -B tools/test.py flycast --pattern test_recomplauncher.py
python -B tests/flycast/run_recomplauncher.py path/to/release.zip --startup build/checks/tests/flycast/Release/standalone_start.exe
```

For an unlisted build, use **Settings → Bring Your Games → Pick a Folder**
on a clean extraction. Choose **Add Without Updates**. Check Full Support,
Easy Setup, direct play, launcher override, settings in both directions and
Big Picture. Keep disposable profiles isolated from player saves. Cloud
tests can restore test drivers to other installations on the same account.
Compare the restored profiles and both cards, then check that a conflicting
copy prompts for a choice.

On 31 December 2026, Windows development build `c96f27ba` passed those
checks in RecompLauncher. A second extraction on the same PC restored two
test drivers byte for byte. A simulated second-PC conflict offered both
versions. Neither copy was overwritten. Desktop and Big Picture sessions
completed under strict native execution with no stale or declined instructions.
The [native startup test](../tests/flycast/standalone_start.cpp) checked F9,
in-game settings, clean exit and standalone play. Controller input was
tested with synthetic samples. Physical gamepad navigation remains unverified.

Build `18f7b8f2` also passed a [direct launch](test-plan.md#windows-and-launcher)
of the registered EXE with no arguments or launcher variables. The selected
driver's two cards matched the previous launcher session. The package test
checks the same behaviour with a disposable driver and verifies that an
incomplete import leaves ordinary standalone play in place.
