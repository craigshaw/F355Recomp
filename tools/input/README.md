# Windows wheel input probe

For normal play use [the built-in wheel selector](../../docs/wheel-support.md#launcher-device-selection)
in `F355.exe`. The scripts below are for hardware trials and diagnostics.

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
for that launch only. This also inspects the selected DirectInput
actuator. The launcher overrides any [motor settings](../../docs/wheel-support.md#directinput-force-feedback)
and sends no motor commands. Exit normally and collect
`cache/last/virtual-force.csv` and `cache/last/wheel-input.txt` before
starting the game again.

## In-game DD1 drive (Stage 3B)

Place the Windows standalone build named `F355-DD1-Drive.exe` and
[F355-DD1-Drive.cmd](F355-DD1-Drive.cmd) alongside the normal executable
and [Precision profile](wheel.ini). The command file sets
`F355_DD1_DRIVE=1` for this launch only. It selects reversed polarity,
5% default gain and the full DirectInput range. Check the saved gain in
**Settings → Steering wheel** before arming.
Gain scales the model. Peaks can exceed the displayed gain percentage.
The game leaves `wheel.ini` and base settings alone. The recording launcher
keeps output disabled.

1. Close the standalone wheel tester. Use the DD1 in PC mode with
   the verified Porsche rim and base-connected pedals. Start with a
   low base force setting and SEN 240°. Keep the physical stop within
   reach. Launch **F355-DD1-Drive.cmd** and select Long Beach.
2. Wait for the live grid at 0 km/h. Centre the wheel and release both
   pedals and paddles. Tap **Ctrl+F7** once and look for **FFB armed**
   with your chosen gain. There is no pulse to trigger. Expect little
   force at rest. Check direction through a gentle corner first.
3. Stop immediately for unexpected motion, oscillation or force pulling
   you further into a turn. **F8** locks feedback off until restart.
   Use the physical stop for unexpected movement. **Ctrl+F7** disarms
   normally. Pause, focus loss, F10, loss of control and stale updates
   also disarm. Return to a stationary grid before arming again.
4. Increase gain gradually on a straight. **[** and **]** adjust the
   highlighted value by five percentage points. Hold **Ctrl** for one.
   **F6** cycles through gain, road, kerb, impact and damping. All five run
   from 0 to 100. Zero gain disarms and requires another stationary
   arm after raising gain. **F5** toggles the overlay. Its bar shows
   signed output. Red **CLIP** marks a request above the command range.
5. Road and Kerb both default to 50%. A teal underline under **KERB**
   marks a burst in the mix. Compare a clean section and the same
   corner with one control at zero, keeping gain and base strength fixed.
   The game infers bumps from front loads, so some kerbs may go unmarked
   and other bumps may register too.
6. To keep a tune, press **F10** before exiting. **Steering wheel** shows
   the live values and overlay choice. **Save & resume** stores them for
   next time. **Cancel** keeps the live tune for this session only.
   Both return with feedback disarmed.
7. Exit normally and collect `cache/last/virtual-force.csv`,
   `cache/last/force-commands.csv`, `cache/last/wheel-input.txt` and
   `cache/last/wheel-exit.txt` before launching again. A separate writer
   flushes command rows every 250 ms and once more on exit.

See the [force output notes](../../docs/wheel-support.md#directinput-force-feedback)
for the gain scale, log format and limits.

## Standalone DD1 test

Run `F355-DD1-Test.exe` directly with the game closed. No game files,
profile edits or launcher are needed. It selects the single verified DD1
interface in PC mode with the V3 pedals connected to the base. It uses
the game's DirectInput adapter. The car model is disconnected.

Version 3 starts **disarmed** in **Live 3A**. Use a low base limit and
keep the physical stop within reach. Centre the rim and release both
pedals and paddles. Press **Ctrl+F7**, release the keys and wait for
**Armed at zero**. Press **F6** within 15 seconds to start. While armed,
**Ctrl+F7** cancels. A clean finish releases the device. Each new attempt
requires fresh arming. **Tab** or the button at the top switches tests
only while disarmed.

**F8** stops and locks output off until exit. **Esc** exits. Loss of
focus during a test, lost input or a driver fault also locks output off.
Use the physical stop immediately for unexpected motion or oscillation.

### Live 3A

For the first run leave centring at **1.00%** and damping at **0.25%**.
Wait for **Live**, then slowly steer about 10–20° either side of centre
at SEN 240°. Guide the wheel back through centre. Expect a gentle pull
toward centre on both sides and slight resistance to motion. End early
with **F6** or let the six seconds expire. Check that the pull ends.
Wait at least one second before re-arming. Leave the pedals and paddles
alone. Using them or exceeding 40% of travel from centre to either lock
ends the session.

* Use **Up/Down** or the centring buttons to set the restoring command
  at a quarter of the travel from centre to one lock (30° at SEN 240°).
  Use **[** and **]** or the damping buttons to set resistance at one
  such centre-to-lock distance per second. Either can be zero for an
  isolated check. Both cannot be zero together.
* Each run starts at zero. Leave the central 2% of travel to engage.
  The game output controller limits changes at 60 Hz and caps each
  40 ms request at 2% of nominal DirectInput magnitude. A missed tick,
  unexpected effect status or stale reading ends testing.
* The graph plots wheel position in teal and the signed command in
  yellow, with right positive for both. The log uses raw DirectInput
  signs for `di_command` (positive pushes left on this DD1). It includes
  elapsed time, X relative to centre, each term, the combined target,
  the accepted command and playback status before each update.
  The percentages describe commands. Shaft torque is unmeasured.

### Single pulse

Keep hands clear for pulses. Defaults are Left, 2% and 40 ms.
Direction labels predict initial movement
from the [first DD1 recording](../../docs/test-plan.md#wheel-and-pedals).
Positive X means right. Confirm both directions before driving.

| While disarmed | Mouse | Keyboard |
| --- | --- | --- |
| Select intended direction | Left or Right | Left or right arrow |
| Adjust DirectInput strength | Strength − or + | Down or up arrow |
| Adjust duration | Duration − or + | `[` or `]` |

Strength ranges from 0.2% to 4% of nominal DirectInput magnitude.
Duration runs from 20 to 80 ms in 10 ms steps. Above 2%, duration is
limited to 40 ms. The tester disables unavailable steps. These controls
do not change the game's limits or the base settings.

Wait for **Ready** and explicitly arm each pulse. There is a one-second
minimum interval from the previous request. No automatic repeats.

The graph compares the latest response in teal with the preceding one
in grey, each relative to its own starting position. The shaded interval
is the requested pulse. First motion uses a four-count threshold. Gaps
over 10 ms break the line. After driver-reported expiry and an explicit
stop, sampling continues to 250 ms from the request before release.

### Logs and build

Each completed attempt is flushed to the session's timestamped
`DD1-test-*.txt` beside the executable, including setup, status and
raw X data. No log is written into the game cache.
The driver can omit both actuator flags on an idle
DD1. The adapter accepts the observed STOPPED-only response while still
rejecting explicit off, pause, lost-device and switch faults.

Build from the repository root without running the test.

```powershell
cmake -S tools/input -B build/input -G 'Visual Studio 18 2026' -A x64
cmake --build build/input --config Release --target F355-DD1-Test
```

## DD1 stationary pulse

After the read-only check, place a copy of the standalone build named
`F355-DD1-Pulse.exe` and [F355-DD1-Minimum.cmd](F355-DD1-Minimum.cmd)
beside the game and the existing DD1 Precision profile. Keep the normal
profile unchanged. This [supervised test](../../docs/wheel-support.md#dd1-stationary-pulse)
can operate the motor. Use reduced torque mode, a low base FF setting
and a physical stop within reach. Launch the command file locally. Exit
after one attempt and preserve `cache/last/wheel-input.txt` and
`cache/last/virtual-force.csv` before launching again.

The separate [2% launcher](F355-DD1-2pct.cmd) expects
`F355-DD1-Step.exe` beside it. This supervised follow-up requests ten
times the original magnitude for the same 40 ms. Verify the base limit
before starting, keep hands clear and wait for the **2%** prompt. If
the check fails, exit and collect the logs. Never raise base strength
to compensate for a missed pulse.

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
