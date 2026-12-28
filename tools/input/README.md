# Windows wheel input probe

## First playable DD1 profile

The [trial profile](wheel.ini) and [first drive instructions](First-drive.txt)
belong next to the standalone game executable on the rig PC. They use
the [measured DD1 mapping](../../docs/wheel-support.md#dd1-input-test).
The diagnostic ZIP below is independent of the playable build.

## Record a virtual force trace

Copy the current standalone build to the game folder as
`F355-Virtual.exe` alongside the existing executable and enabled wheel
profile. Put [F355-Record-Force.cmd](F355-Record-Force.cmd) beside it.
Double-click the command file to enable the [virtual force recorder](../../docs/wheel-support.md#force-feedback)
for that launch only. No motor commands are sent. Exit normally and
collect `cache/last/virtual-force.csv` before starting the game again.

## Test on a separate PC

Copy `build/input/F355-Wheel-Test.zip` to the rig PC. Extract it and
double-click `F355-Wheel-Test.exe`. The [instructions](Readme.txt) travel
with the program. The 84-second test labels each step in a timestamped
`F355-wheel-*.txt` report beside the executable. Return the report with
the rim and wheel rotation setting. Only 64-bit Windows and the usual
controller drivers are needed. Keep other controllers still during the test.

## Developer build

From PowerShell 7 with the [Windows build tools](../../README.md#build-from-source),
run `./tools/input/probe.ps1 -Package` to build the portable ZIP. It includes
only the guided test and its instructions. No game files or local reports
are copied. The console version also supports unattended sampling.

From the project root in PowerShell 7, list attached game controllers,
then sample for a bounded interval. The second example selects Fanatec.
Omit `-Vendor` to include independent USB pedals and other controllers.

```powershell
./tools/input/probe.ps1
./tools/input/probe.ps1 -Seconds 60 -Vendor 0x0eb7
```

The wrapper builds under `build/input/`. For another pass without
rebuilding, run `./build/input/Release/rig_probe.exe 60`. The duration
is 0–120 seconds and defaults to inventory only. An optional second
argument to the executable is the decimal vendor ID. Capture results
under `build/input/` or `private/` if needed.

1. Start with the wheel centred and the pedals released. Turn left,
   then right, then back to centre.
2. Press and release throttle, then brake, then both together. Pause
   between movements so each appears in a separate one-second interval.
3. Pull the left paddle once and the right twice. Check the D-pad.

Device numbers are local to one invocation. Axis values use the ranges
reported by DirectInput. Each active interval shows start, minimum,
maximum, end and the count of changes observed by polling. Totals
include stationary axes. Buttons and hats are numbered from one. Hat
values are hundredths of a degree clockwise from up, with −1 at rest.
Times are elapsed milliseconds at retrieval. Check event overflows and
whether buffering worked before drawing conclusions about short taps.

The probe shares access in the background and only reads game controllers.
It requests a local DirectInput event buffer and sends no forces or
calibration changes. Restart it after connecting or switching devices.
These readings do not establish in-game response or end-to-end latency.
