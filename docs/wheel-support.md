# Steering wheels, pedals and force feedback

**Standalone USA game · 1 January 2027**

[First playable build](#first-playable-build) · [Phase 1 findings](#phase-1-findings) · [Windows probe](../tools/input/README.md) · [First drive](#first-drive-on-the-dd1) · [Force feedback](#force-feedback)

The target is precise, immediate steering on a modern wheel, independent
throttle and brake, and one shift per paddle pull. Keep F355's handling
and the player's chosen assists. Use the Dreamcast Race Controller to
measure how the game treats a wheel. Choose the path that gives the driver
the best control of the car.

| Order | Deliverable | Decision before moving on |
| --- | --- | --- |
| 1 | Compare the game's pad and wheel responses. In parallel, build a read-only Windows input test. | Where does F355 lose precision or delay a correction? Can the test see every control? |
| 2 | Drive Motegi with calibrated pedals and paddles. Send no motor commands. | Can the driver hold a line, trail brake and catch a slide? Compare higher precision before settling on steering defaults. |
| 3 | Add the setup screen, saved bindings, reconnect and replay tests. | Can another driver set up a different wheel without editing files? |
| 4 | Validate live car data. Try RevLEDs on both rims and log proposed forces with motor output disabled. | Are the readings reliable through shifts, menus and pauses? Which effects have evidence? |
| 5 | Run supervised, low-force tests and repeat the driving comparison. | Release force feedback separately when the driver can feel grip changes and every stop test passes. |

Start the force investigation in step 1. Keep motor output and vendor
SDKs optional. The first input build can settle precision, pedal
range and timing. Revisit the steering ratio under load before calling
the feel finished.

## Launcher device selection

Use the ordinary `F355.exe`. Open **Settings → Steering wheel**
and choose **Use steering wheel** on the desired base. **Save changes**
sets the driving source for the next boot. The launcher scans when
Settings opens and again after Windows reports a device change. It
checks axis ranges and, where applicable, inspects force capabilities
without acquiring the base or creating effects. F10 suspends the game
reader before opening Settings. It keeps the active profile selected.

* The [device selection rules](../src/runtime/input/wheel_devices.h)
  recognise DirectInput driving devices, the tested DD1 interface and
  devices matching the existing `wheel.ini`. A gamepad alone leaves the
  section disabled. The DD1 preset uses X, inverted Y and inverted Rz
  plus buttons 6 and 5 for down and up. It needs no extra files.
* Other driving devices can try an input-only layout with steering X,
  inverted throttle Y and inverted brake Z. A wheel with only a steering
  axis can take pedals from another controller. The launcher supports
  [independent input assignments](#independent-input-assignments).
  Generic layouts assume no paddle numbers or motor polarity. Custom
  profiles can supply other presets. Each selected base has its own
  assignments, calibration and named button layouts.
* Each selection is bound to the DirectInput instance GUID, VID, PID and
  button count. When the usable 108-button DD1 is present, the launcher
  hides its unusable 63-button companion unless explicitly mapped.
  Other duplicate names show an ID prefix for identification.
  A unique legacy match can supply the initial settings. An explicit save
  pins that instance. Missing or ambiguous matches leave the pad and
  keyboard active at boot. Reconnecting in a race cannot take over from
  a different device. Release the controls and centre the same wheel to
  resume input. A driver fault or in-play read failure disables feedback
  until the game restarts.
* **Force feedback** is a separate opt-in for a new base. The verified
  DD1 preset uses reverse polarity, a 5% default gain, full command range
  and the existing playback checks. An explicit manual profile retains
  its direction and limit. Unsupported profiles remain input-only.
  The [feedback switch](#in-game-driving-stage-3b) applies automatically
  while driving. F10 pauses output for editing.

### Live input monitors

**Steering**, **Pedals** and **Buttons** read the displayed device even
before it is selected for driving. These tabs and the input assignment
page use nonexclusive foreground readers. Each matches the exact device
ID and uses the same axis ranges and inversion as the driving reader.
Settings never creates a force effect or sends input to the game. Closing Settings releases the
monitor before the game reader resumes. Focus loss and stale data clear
the live display.

The steering graphic uses the cockpit's 240° range. DirectInput reports
axis movement, so the game cannot infer the actual base rotation setting.
The independent pedal bars show the mapped values. Raw readings retain
the device's original range and direction. Button numbers start at one.
The monitor shows held buttons, the most recent press and up to four
directional hats. Gamepad navigation pauses on the Buttons page and
during calibration so an XInput wheel cannot activate a setting.

### Steering and pedal calibration

The [launcher and F10 guide](playing.md#steering-wheel) samples the
selected profile before any user adjustments. Repeating the guide
replaces the previous range without compounding it. A steady reading
for 150 ms establishes centre or rest. Each excursion needs at least
10% of the reported axis span and two readings reaching the measured
position. Return within 2% of the starting point and settle before
advancing. Steering needs travel on opposite sides of centre. A stale
monitor, disconnect or focus loss drops unfinished measurements.

The [calibration code](../src/runtime/input/wheel_calibration.h) maps
each half of steering independently and each pedal from rest to full.
Both dead zones run from 0 to 20% of the relevant span. The remainder
stays linear. Direction is relative to the hardware profile. Reversing
steering also transforms the outgoing force into device coordinates.
The profile still controls output permission, gain limits and playback
checks. Calibration never changes the base's rotation or brake pressure.

Each wheel section in `settings.ini` stores `SteeringCalibration`,
`ThrottleCalibration` and `BrakeCalibration`. Each entry holds low,
centre, high, inner percent, outer percent and reversal (0 or 1).
Positions use the profile's 0–65535 scale. Pedals ignore centre.
Invalid or absent entries fall back per axis to untrimmed profile
values. Raw monitors show device counts. Live previews use the draft,
and gameplay uses the saved mapping after the normal F10 handoff.
Each acquisition logs the applied ranges, trims and direction relative
to the profile in `wheel-input.txt`, including on return from F10.

### Named rim profiles

The [Buttons page](playing.md#button-mapping-and-rim-profiles) edits
up to 16 layouts per selected device, each with a unique name of up to
24 printable ASCII characters excluding comma, vertical bar and double
quote. The active index and layouts share one `RimProfiles` value in
the base's settings section. A malformed list falls back to the device
preset. Calibration, gain and feedback permission stay with the base.
Pick the rim manually. The DirectInput identity identifies the base
interface and does not reliably distinguish attached rims.

The [button mapper](../src/runtime/input/wheel_rims.h) uses 1–128 for
numbered buttons and 129–144 for the four cardinal directions of up to
four hats, clockwise from up. Zero clears a binding. The `v5:` format
stores two equivalent slots for each of twelve actions. Imported `v4:`
profiles retain all ten actions, including **Look behind**. Imported
`v3:` profiles retain all nine previous actions. New camera actions
start unassigned on each rim. Each physical
control can appear in only one slot. D-pad Up and Down share Dreamcast
bits with Shift up and Shift down, but use independent bindings.

The first 4B.3 layouts import their menu controls and dedicated shifts.
Distinct driving bindings for A, B and Start become alternates. Menu
bindings take priority in a conflict. In paired `v2:` layouts a hat
direction goes to navigation and a numbered button goes to shifting.
For two controls of the same kind, primary goes to navigation and
secondary to shifting. Conversion is written only on save.

| Control | Menus | Driving (Type A) |
| --- | --- | --- |
| A | Confirm | Toggle selected assist |
| B | Back | Select next assist |
| Start | Start | Pause |
| D-pad Up / Down | Navigate vertically | Inactive |
| D-pad Left / Right | Navigate horizontally | Original horizontal inputs |
| Shift up / down | Inactive | Shift via Dreamcast Up / Down |
| Look left / right | Inactive | Hold to turn towards the side window and release to centre |
| Look behind | Inactive | Hold for the full-screen rear view |

A context change drops queued edges and suppresses held controls until
release. D-pad Up and Down repeat normally in menus. Both shift slots
use the paddle queue to retain short taps and prevent repeated shifts.
Settings suspends the game reader and never forwards capture presses
into the race. The Windows shortcuts remain keyboard-only.

The game still controls which assists and shifts are available. In the
retained `shift-wheel-fine` Intermediate run, A at frames 4650 and 4780
turned SC off then on. B at 4900 moved the red selection line to TC.
The game's own Type B changes the layout. The mapper does not change
the game's device setting. Each acquisition writes the applied layout
to `wheel-input.txt` and each release reports primary/secondary press counts.
Those counts measure reader events, not successful in-game shifts.

## First playable build

For the original DD1 trial, place [wheel.ini](../tools/input/wheel.ini) beside
`F355.exe` in an installed game folder. [First drive instructions](../tools/input/First-drive.txt)
include the controls and comparison procedure. Restart after changing
the file. Without a saved launcher selection, no file or `Mode=Off`
keeps the standard pad path active.

* **Precision** uses the full signed steering sample. **Original** uses
  the unmodified 8-bit Racing Controller response for comparison. Both
  modes retain the two virtual cards, the game's pedal response, assists,
  steering limits and the original intro movie skip. After the driver loads,
  press **Enter** during the logos to go straight to the main menu. Use the
  keyboard to navigate, confirm and back out. F10 edits pad, keyboard and
  wheel settings. Session recording and quick slots are disabled in wheel mode
  until their formats carry device identity and pending inputs.
* The [Windows reader](../src/runtime/input/wheel_windows.cpp) matches
  a single combined device by decimal VID, PID and button count. By
  default it uses shared foreground access and sends no effects. The
  [experimental force backend](#directinput-force-feedback) requires
  separate opt-in through Settings. The probe's D1
  number is deliberately absent from the profile. Release controls and
  centre the wheel after focus returns. A fresh neutral interval guards
  against the DD1's initial midpoint readings. Buffered button edges keep
  short pulls, with a release between successive shifts. Routine connection
  changes are silent. After exiting, examine
  `cache/last/wheel-input.txt` before the next session replaces it.
* A split pedal set, binding UI, other rims, LEDs, forces, wheel quick
  saves and replay remain outside this first test. Never treat a scripted
  result as a physical driving pass. Record those in the
  [test plan](test-plan.md#wheel-and-pedals).

### First Motegi drive

**28 December 2026 · build `19282127` · DD1 · Precision · SEN 540°**.
The driver confirmed the rotation and found the response spot on, with
very light steering. The game sent no forces. Keep this input profile as
the baseline when evaluating feedback. The run used the Porsche/Endurance
and base-connected V3 profile. The log cannot identify the fitted rim
or the chosen assists.

The private capture `motegi-20261228-144516` covers the whole session.
The reader acquired the wheel once and logged no stale samples or buffer
overflows. Of 14,065 game polls, 95.8% used a sample at most 2 ms old.
Only one exceeded 3 ms (7 ms). This measures time since the Windows
reader sampled the device. Wheel-to-screen latency remains unmeasured.

* Steering ranged from −20,877 to +7,875, about 172° left to 65° right
  at 540° assuming linear calibration. Neither extreme reached full
  input. Check both locks separately before changing the scale.
* Throttle and brake each reached 65,535. Both exceeded 1% together on
  107 polls. The reader counted 15 paddle presses. Confirm actual gear
  changes separately.

The driver reported slowdown at the start. The session averaged 59.70
emulated frames/s without per-frame timings. DX11 saved 31 shaders on
exit and logged no cache load at startup. Repeat the same start at
5120×1440 with VSync on and the cache intact before attributing a cause.

### Second DD1 drive

**28 December 2026 · build `19282127` · DD1 · Precision**. The driver
recalls Long Beach. The original archive name `suzuka-short-20261228-145522`
reflects the initial report. The logs do not identify the circuit.
The separate development PC replays used Suzuka Short.

Steering reached −32,342 and +32,767 (98.7% left and 100% right)
during normal driving. Assuming SEN remained at 540°, that is about 266° left and
270° right. The summary cannot distinguish touching the endpoint once
from holding it through a corner. Keep the baseline and measure time at
full input before adjusting range or sensitivity.

The reader acquired the device once and logged 79,235 reads. Of 9,535
game samples, 96.5% were at most 2 ms old and all were at most 3 ms old.
There were no stale samples or buffer overflows. Both pedals reached
full input, with 190 polls above 1% on both. The reader logged 17 paddle
presses. The game completed under strict native execution with no
game-instruction interpreter fallback.

The driver saw 52–53 FPS during the grid animation and launch with
VSync on at 5120 × 1440. The renderer loaded 31 cached shaders and
saved 31 on exit. Input ages only describe samples when polled. They
do not measure the gaps between frames. A separate 32:9 replay on the
development PC also slowed down with scripted pad input.

### Timed DD1 drives

**28 December 2026 · Long Beach comparison · DD1 · Precision**. Two
live runs with a private timing build kept 5120 × 1440 output and VSync
at 120 Hz. Both showed slowdown. Between 5 and 10 seconds after the
first grid view, the game averaged 57.68 scanouts/s at 1440p and 57.62
at 960p, with matching vertex counts on all 300 frames.

In both sessions the wheel reader acquired the device once, logged no
stale samples or event overflows and delivered samples at most 3 ms old
when polled. Throttle and brake each reached full range. The reader
counted 24 and 25 paddle presses. The longest continuous full-right
input lasted 24 and 30 game samples respectively, about 0.40 and 0.50
seconds. Both occurred around 80 seconds into the driving view.
Check the driver's intent there before changing steering ratio.

### Long Beach CPU retest

The standalone CPU now stores smaller timing tables, handles wide
floating-point moves in one transfer and can resume at 2,565 additional
points in compiled code. Wheel calibration, steering and shift handling
are unchanged.

On the development PC the recorded Long Beach start ran at 51.62 and
53.95 scanouts/s in the two original tests. The updated diagnostic
averaged 59.99, with a slowest 60 intervals of 59.37, from about 5 to
25 seconds after the first grid view. The test used a 5120 × 1440 render
target in a small window and scripted pad input. Some individual frames
still exceeded the CPU budget.

On the DD1 rig, both Long Beach drives below used 5120 × 1440 for
rendering and fullscreen output, with VSync on at 120 Hz. The first
600 frames matched on vertex counts. Later driving differed.

| From the first grid view | Original | Optimised |
| --- | ---: | ---: |
| Average scanouts/s at 5–25 s | 55.92 | 59.98 |
| Slowest 60 intervals at 5–25 s, scanouts/s | 51.70 | 59.37 |
| Estimated game-thread time at 5–25 s | 17.88 ms | 15.21 ms |
| Intervals above the CPU budget at 5–25 s | 1,180 / 1,200 | 16 / 1,200 |
| Average scanouts/s at 80–85 s | 57.24 | 60.05 |

The optimised drive averaged 59.943 scanouts/s over 182 seconds against
a game clock of 59.945. The slowest second averaged 58.13 at about
152 seconds. The wheel reader logged 43 paddle pulls, no stale samples
and no overflows. Both pedals reached full range.

The local replay matched all 5,500 game clocks and all four checkpoints
for CPU state, RAM and rendered images. All game instructions ran natively.

### Cockpit wheel rotation

The USA Dreamcast cockpit wheel turns **119.53° left and 118.60° right**,
or **238.13° lock to lock**. Use **SEN 240°** as the DD1 visual reference
with linear Precision input. The driver also liked 300° at Long Beach. That
setting gives more physical travel for the same command. At 300°, a 90°
turn sends 60% input and the model turns about 72° left or 71° right.
The model angle alone cannot establish the arcade cabinet's travel or
the best steering ratio for driving.

The USA draw routine at `0x0c054940` reads the signed command from
`B+0xea` at `0x0c054974–0x0c054976`. It shifts right arithmetically by
eight, negates and multiplies by `0xaa` (170). The call at `0x0c054984`
passes this angle to the Z rotation at `0x0c0d2900`, which uses
[FSCA](../src/runtime/cpu/fast_angles.cpp) with 65,536 units per turn.
The next call draws the model. With right positive on screen, the angle
in degrees is `(command >> 8) × 170 × 360 / 65536`. The limits ±32,766
shift to −128 and +127. That accounts for the one-step difference
between locks. Only the animation loses these low bits at this point.

**Geometry check, 28 December 2026.** A local diagnostic build
(`293f4a00`) replayed a scripted Precision sweep at Motegi, stationary
and moving. Both 4:3 and 32:9 completed 4,650 frames under strict native
execution with no game-instruction interpreter fallback. In each view,
all 492 sampled frames across 21 distinct commands agreed with the
formula within 0.06°. No physical wheel or force output was involved.

To measure the model independently, start at the four opaque
[cockpit draws](../src/runtime/presentation/cockpit.h#L13-L17).
The following draw has 570 wheel and hand vertices. Undo projection,
centre each point set and fit the transform from neutral frame 3966.
Remove camera motion using the first 81 bonnet vertices as a reference.
The relative transform's trace gives the rotation magnitude through
`acos((trace − 1) / 2)`. The private `wheel-rig/angle` and
`wheel-rig/angle32` results retain the input plan and per-frame fits.

### Long Beach at 240° on the DD1

On 28 December the driver confirmed a close match between the physical
rim and cockpit animation. Steering felt sensitive and very light with
game forces off. Keep Precision linear and repeat the drive at 240° with
feedback off and on once the supervised force checks pass. Compare small
corrections and recovery before changing the steering curve.

The driver also noticed a possible slight delay. In the private capture
`diagnostic-20261228-191901`, sample age at the game poll was 1 ms median
and 2 ms at the 95th percentile across 7,635 polls. No stale samples or
overflows were reported. To measure end-to-end delay, film the rim and
display together at high frame rate through several direction changes.
Compare that with timestamps for input polling, command delivery and
frame presentation to locate any delay.

### How the precision mode works

The [steering conversion](../src/runtime/input/wheel_command.h) queues
the sample behind its Maple condition reply. DMA completion marks it
delivered. At scanout the guest locks in the last delivered sample for
the coming update. A newer reply can arrive while that update runs.
Using it too early caused 15 incorrect commands in the first fine test.
Keep this order under both guarded and fast native execution.

At the verified move at `0x0c04088e`, the port refines the result only
for the player address and an original command matching the expected
wheel byte. It scales each half of the signed Windows range linearly to
±32,766. Downstream physics sees the normal store at `0x0c040894`.
The original byte remains available to the menus. At a simulated 540°
the fine checks now distinguish ±0.5°, ±1° and ±2° at rest and in motion,
producing commands ±61, ±121 and ±243. A single count still need not
produce a measurable tyre angle.

Run the [scripted comparison](../tests/flycast/run_wheel.py) from the
project root after building the standalone game. Checks never open the
physical wheel. The manual comparison should use the same SEN, assists,
conditions and view for both modes.

```powershell
python -B tests/flycast/run_wheel.py fine wheel-fine wheel --wide
python -B tests/flycast/run_wheel.py sweep wheel-fine --wide
python -B tests/flycast/run_wheel.py shift wheel-fine --wide
```

## Why the first experiment matters

The [Dreamcast manual](https://manuals.plus/m/9a3563866a85a6395767d24bf9f9cfc1632a977528c41df0525bf6358421e2a4)
shows a Race Controller layout, steering sensitivity, analogue calibration
and a Jump Pack. The [Windows port](../src/runtime/maple/transport.h) defaults to
a standard pad with two memory cards. Connecting a PC wheel alone
would leave that identity unchanged.

The [sample](../src/runtime/input/controller.h) and [recorder](../src/runtime/input/replay.h) retain 16-bit
axis ranges. The Dreamcast controller report carries **eight bits per axis**.
At 540° lock to lock, one steering step spans about 2.1° of rim travel.
At 900° it spans about 3.5°. Small corrections can disappear before the
game even applies its own steering rules.

The [retained Motegi run](../tools/recomp/hybrid_check.py) gives a
baseline. For `menu-events.jsonl` in `20261011T181513482Z-baseline-driving-native`,
take consecutive `input` rows with `4460 <= frame < 14500`. Of 3,156 changes
in steering, **404 (12.8%)** produce the same byte as the preceding value
using `(steering + 32768) >> 8`. This is an offline calculation on a pad
recording. It cannot predict the percentage on a wheel or measure latency.

## Phase 1 findings

**Use the game's Racing Controller path for the first drive.** Keep both
virtual cards. Start with its original steering as a comparison, then
test higher precision at the game's steering command. Preserve the
physics after that point. The [read-only input test](../tools/input/README.md#test-on-a-separate-pc)
found every driving control needed for the first pass. The
[first Motegi drive](#first-motegi-drive) tested that profile on track.

### DD1 input test

The driver used the DD1, Porsche rim with Podium Button Module
Endurance and base-connected ClubSport V3 pedals. SEN was Auto. The
left and right sweeps were comfortable turns short of the stops, so the
observed extrema cannot calibrate lock. The 84-second test completed
with 5,390 reads per device (about 64/s) and no event buffer overflows.
Hardware report rate and game latency remain unmeasured. The private
report is `F355-wheel-20261227-170250.txt` (SHA-256 prefix `bd30ac2b`).

Windows listed two DD1 entries with identical name and VID/PID
`0eb7:0006`. Only D1 (8 axes, 108 buttons, 1 hat) responded to the
test. D2 (12 axes, 63 buttons, 4 hats) stayed unchanged. Both advertised
force feedback. Treat those numbers as clues for binding. D1 is local
to this run. Identify the active device by movement and keep a stable
device and control identity. Output routing remains untested.

| Physical input | Active DirectInput control | What the probe saw |
| --- | --- | --- |
| Steering | X, usage `0001/0030` | Decreased left, increased right. Observed 17,143–43,485 and finished at 32,788. |
| Throttle | Y, usage `0001/0032` | 65,535 released, 0 fully pressed. |
| Brake | Rz, usage `0001/0035` | Same polarity. Both pedals reached 0 together and returned to 65,535. |
| Left / right shift | Buttons 6 / 5, one-based | One left and two right pulls, with matching releases. Use Down / Up for Type A. |
| D-pad | Hat 1 | Down, Up, Down, Left, Right. Each returned to neutral. |

**Small corrections matter.** Step 4 recorded 337 changes within
32,629–33,023. Mapping the full reported span linearly about 32,768
would turn this entire range into just two Maple bytes, 127 and 128
(`X >> 8`). Those mean one step left and centre. The default stick
dead zone would suppress the entire interval. Keep the wheel independent
of stick processing and compare full precision against type 2. Do not
scale each side to the observed extrema without confirming both locks.

**Check neutral before driving.** Both pedals initially read 32,767
and changed to 65,535 in the fourth second with feet off. A naïve
inversion would apply roughly half throttle and half brake at start.
After connecting or reacquiring, keep controls neutral until fresh
readings agree with the calibrated release values. Test this on
reconnect without relying on a fixed delay.

### What changed on track

The standalone USA game detected a pad as type 1 and a wheel as type 2.
The wheel opened its own analogue calibration and Type A/B settings.
The [Maple implementation](../src/runtime/maple/transport.h) follows the
[pinned Racing Controller](https://github.com/craigshaw/flycast/blob/791b2bc3904f899d9753afcd1c8e709f1df358c1/core/hw/maple/maple_devs.cpp#L1596-L1642)
with two cards for a like-for-like comparison. Both pad and wheel read A1
53 times and A2 once, with no writes. A separate wheel run with just A1
gave the same 1,240 driving samples. A full save and reload remains a
separate test.

| Scripted input | Standard pad | Racing Controller |
| --- | --- | --- |
| Step from centre to +32 near 90 km/h | First command +1,290. Reached +8,256 four ticks later. | +8,256 on the first changed tick. |
| Full right to full left near 100 km/h | +17,043 to +18,858. First negative command seven ticks after the wheel. | +32,766 to −32,766 on consecutive ticks. |
| Return to centre ten ticks later | Still turning left at −6,450. | Exactly zero. |
| Steering setting −3 / default / +3 | Reached +8,256 after five / four / three extra ticks. | All 1,240 commands identical across settings. |
| Intermediate, default Type A | A increased gear twice. Y decreased it once. | Up shifted 1 → 2 and Down 2 → 1. Each eight-frame hold gave one change. |

These are signed **driver commands**. The speeds after the two paths
diverged differ slightly. The wheel still has speed-dependent behaviour
downstream. A candidate front-to-rear heading difference at full command
was about 28.55° at rest and at 20 km/h, 5.89° near 100 km/h and 5.85°
near 147 km/h. This is a derived angle, pending confirmation of the
wheel vectors. Avoid adding another steering limit based on speed.

**Precision.** At a simulated 540° range the signed samples for 0.5°,
1° and 2° are approximately 61, 121 and 243. All three positive inputs
gave a zero command. Their negatives all gave −258. The results repeated
at rest and at 78–110 km/h. The first positive step came at +256.
A physical wheel can therefore feel uneven around centre even when the
driver has no dead zone set. The loss occurs when the
[controller packet](../src/runtime/input/controller.h) discards the low
eight bits. The game also maps both bytes 0 and 1 to −127, leaving 255
possible commands.

**Pedals.** The game accepted full throttle and half brake together
(255 and 127). A single simultaneous release produced throttle values
127, 63, 31, 15, 7, 3, 1, 0 and brake values 63, 31, 15, 7, 3, 1, 0, 0
on both paths. This decay was already visible at the input record before
the car's pedal copies. Compare it with a faster release in a separate
trial. Avoid extra filtering in the Windows input layer.

**Paddles and menus.** Bind the right paddle to Shift up and the left
paddle to Shift down for default wheel Type A. Check alternatives when the
player changes the layout. The reference masks X and Y. Bytes 63 and 191
asserted Left and Right respectively, while 64 and 190 did neither.
Check accidental menu movement and duplicate direction events before
enabling a physical wheel.

### Trace and reproduce

Use a standalone build and installed USA data. The
[scripted checks](../tests/flycast/run_wheel.py) copy the game and seed
cards to a disposable home, keep the intro skip, and use original aspect.
No physical input or output is involved. Run only the comparisons needed.

```powershell
python -B tests/flycast/run_wheel.py sweep pad wheel wheel-a1 pad-vib
python -B tests/flycast/run_wheel.py fine wheel pad
python -B tests/flycast/run_wheel.py left wheel pad
python -B tests/flycast/run_wheel.py right wheel pad
python -B tests/flycast/run_wheel.py shift wheel pad
python -B tests/flycast/run_wheel.py devices wheel
python -B tests/flycast/run_wheel.py straight pad-vib
python -B tests/flycast/run_wheel.py wall pad-vib
```

The main sweeps used build `35908c1c`. The menu and shift checks used
`e73c2c0f`, before adjusting the end-of-run check for an absent A2.
The probe is restricted to scripted checks without a player profile.
The nonstandard devices reject quick saves and restores. The console
prints the private results directory and a summary. Use `run.json` for
build and script hashes. Inspect the device menu captures manually.

* During the sweep, join `input-events.csv` rows P and C by list number.
  Poll F follows scanout F. The first scanout recording completion of its
  list is F+1. The first corresponding steering response is visible at
  F+2 in `wheel-events.csv`. The check follows every tick from 3951 to
  5190, with an offset of 1800 for the two Steering options. These are
  observation points. Physical latency and the exact consumption time
  require separate measurements.
* The USA code at `0x0c021740` tests the device type through the port A
  pointer at `0x0c1977a0`. With `P = 0x0c2a9358`, `0x0c021b80` converts
  the byte at `P+0x28` into signed steering at `P+0x34`. Throttle and
  brake go to `P+0x3c` and `P+0x48`. At `0x0c040720` the game scales
  signed steering by 258. The type 2 branch at `0x0c04075c` bypasses
  the pad's rate limit. With `B = 0x0c2a40e0` the store at `0x0c040894`
  sets `B+0xea`. This matched every wheel command in the sweeps.
  `0x0c0408b0` and `0x0c0408be` copy brake and throttle to `B+0x54`
  and `B+0x50`. Later assist and shift logic can still change them.
* For the candidate heading difference, decode `x0,z0,x2,z2` as float32
  from the logged word bits. Subtract `atan2(x2, -z2)` from
  `atan2(x0, -z0)`, wrap to ±π and convert to degrees. Use sweep frames
  4074/4090, 4552/4562 and 5072/5082, and fine frames 4192/4202.

### Choose the direct steering path

Compare against type 2. Trial a wheel-only conversion of the signed
return value from `0x0c040720` before the store at `0x0c040894`,
using the full sample associated with the **delivered** packet. Keep
menus and buttons on Maple. Preserve the game's update order, lock limits,
tyre physics and assists. Isolate any proven stick smoothing from physical
limits before changing it.

At the original input points, match the reference with the same filtering.
For the 540° trial, test ±0.5°, ±1° and ±2° from centre. Aim for distinct,
monotonic commands even inside one step, zero at rest and no jump when
crossing centre. Check for bias when the original conversion rounds a
tiny negative input down to 127 but a tiny positive one stays at 128.
Test turn-in and release at speed. Avoid writing a guessed car field each
frame, adding a second speed curve or alternating adjacent bytes to fake
precision. If no suitable point is verified, keep the original path
available for testing and report the measured limit.

## Windows input and setup

Start with **DirectInput 8** for the Windows wheel backend. It can
[enumerate individual controls](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416594%28v%3Dvs.85%29)
and lets us own [foreground acquisition](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416848%28v%3Dvs.85%29)
and later [force effects](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416813%28v%3Dvs.85%29).
Use nonexclusive foreground access for input alone. DirectInput requires
exclusive access for forces. Use one foreground session for
both input and effects on that base. If acquisition fails, fall back to
input alone and explain why. Check coexistence with the Fanatec App.
Leave XInput and keyboard defaults intact. If a device loses axes or
resolution, compare its HID reports before adding another backend.

* **Read devices independently.** Under [runtime input](../src/runtime/input/),
  enumerate axes, buttons and hats, ranges and effect capabilities. Test
  the DD1 in PC mode with the Fanatec App running. Allow steering, pedals
  and paddles to come from different devices. Bind each control by device
  and object identity. Prefer serial or stable device path when available.
  Never guess between identical units or bind by enumeration order.
* **Keep one driving source.** Selecting Wheel gives it control of the
  driving axes, even with an Xbox pad attached. Keep keyboard menu and
  pause controls available. Deduplicate devices exposed through two APIs.
  A missing required device neutralises the rig and offers a deliberate
  switch back to other controls. Reconnect only the expected devices.
* **Keep timing predictable.** Start with a dedicated device worker and
  timestamp successful reads. Keep discovery and blocking calls off the
  game thread. Consume
  the latest complete sample at the existing [first live poll](../src/runtime/flycast/debug/f355_controller.cpp)
  per scanout. Buffer paddle presses and releases so a tap between polls
  arrives once, with a release. Discard pending events on focus loss, disconnect,
  settings entry or restore. Require fresh samples and released pedals
  and buttons before reactivation. A stationary wheel is valid if reads
  still succeed.
* **Keep the mapping portable.** Share one pure mapping function between
  the launcher, live game and synthetic tests. Map directly to
  `input::State`. Keep physical samples out of the gamepad dead zone and
  trigger conversion. No Flycast core includes or vendor runtime required.

### Independent input assignments

The [launcher](playing.md#steering-wheel) stores `SteeringSource`,
`ThrottleSource`, `BrakeSource` and `ButtonSource` with the selected
base. Each axis uses a DirectInput position index (0–7), a direction
(`+` or `-`) and an optional 44-character auxiliary identity. An empty
identity means the selected base. A missing key inherits its existing
preset. All rim layouts share one button source. Only the original
steering axis and direction qualify for the base's feedback backend.

[Source resolution](../src/runtime/input/wheel_sources.h) requires a
unique device match for each explicit assignment, groups shared devices
and checks axis availability before play. It rejects steering on another
device. Legacy combined pedals share opposite halves of one axis around
its reported midpoint. Independent pedals preserve overlap. Assignment
changes reset the affected calibration. A swap or a change between
combined and independent pedals resets both affected ranges.

The movement guide waits 250 ms for acquisition, then looks for a single
axis moving through at least 10% of its normalised span. The axis must
return within 2% of its starting value for 150 ms. Multiple moving axes
require a retry or manual selection. Only confirmation changes the draft.

The base reader polls as before. Each auxiliary controller has its own
nonexclusive reader. The base takes the most recent available readings
without waiting for the next USB report, preserving buffered rim events.
The [shared mapper](../src/runtime/input/wheel_sources.h) timestamps
the assembled input with the oldest required reading. Missing or stale
readings invalidate the entire sample. The existing neutral gate applies
after reconnect. A read fault on track disables feedback until restart.
`wheel-input.txt` identifies device slots, axes, directions and button
source, then reports sample counts and maximum observed age on release.

## First drive on the DD1

Use the Porsche rim with Podium Button Module Endurance, the ClubSport V3
pedals connected through the base, and paddles. Keep the wiring as it is.
Use a dedicated Fanatec App profile. Record the base mode, [SEN and FF](https://www.fanatec.com/us/en/explorer/products/racing-wheels-wheel-bases/podium-wheel-base-dd1-qr1/)
and [brake force](https://www.fanatec.com/eu/en/explorer/products/pedals/csp-v3/).
Leave hardware calibration, damping and brake pressure under the driver's
control. Check that the app and F355 agree at rest, half and full travel.

Choose a fixed **SEN 540°** for the first comparison. The probe and
first input build leave the base's range alone. [Fanatec lists 2,520°
as the DD1 Auto fallback](https://help.fanatec.com/hc/en-us/articles/30312091294481-What-are-the-maximum-degrees-of-rotation-when-sensitivity-is-set-to-AUTO)
when the game does not set it. The report cannot tell us the active
angle. For 540°, verify ±90° gives ±1/3 command and ±270° gives full
command. Use the full reported axis span once.

Treat 540° as a tuning trial. [Car and Driver measured 3.2 turns
lock-to-lock on the road F355](https://s3.amazonaws.com/amv-prod-cad-assets/files/ferrari-f355-archived-test-review-car-and-driverferrari-f355-full-story.pdf#page=5).
A [355 Challenge driver describes a quicker rack](https://petrolicious.com/blogs/articles/taking-a-355-challenge-car-to-chuckwalla-is-the-best-way-to-celebrate-a-restoration).
Neither establishes the correct range for this game's steering model.
Judge the ratio by the correction needed on track and how much rim
movement a tight turn requires.

Use the same car, conditions, assists, display settings and
Intermediate paddle mode throughout. Keep automatic braking off for the
pedal comparison. Use a disposable driver.

| Test | What to look for | Change first if it fails |
| --- | --- | --- |
| Motegi straight | Hold a lane, make a tiny left then right correction and unwind. The car should respond both ways without a jump or lingering turn. | Compare raw angle, controller byte and consumed command for steps or lag. |
| Motegi long bend | Hold a constant line, breathe off the throttle and correct the rear. Check if the wheel runs out of steering at speed. | Compare game limiting and input timing before changing lock. |
| Suzuka Short | Brake hard, bleed off pressure into the corner, overlap throttle and shift both ways. Reverse direction through the bends. | Check pressure scaling, overlap and missed or repeated shifts separately. |
| Pause and resume | Open F10, cancel, then save and resume. Test focus loss and reconnect while stationary, with game forces disabled. | Check stale inputs, accidental confirmations and device identity. |

Compare 540° with 720° if corrections feel too sharp, or 360° if the
driver needs too much arm movement. Repeat the first setting to check
consistency. Score centre precision, turn-in, recovery and brake release
separately. Change one variable per run. Repeat the winning setup with
the Formula v2.5 and check both paddles and every binding again.

For each pass keep a short log of sample age at the poll (median and 95th
percentile), ticks to first response and to settle, clipping and shift
counts. Require no added queued frame, stable neutral, full travel, and
one command per valid pull. Separate software timing from motion-to-screen
latency, which needs a physical measurement.

## RevLEDs and displays

The [Dreamcast manual's Driving Data section](https://manuals.plus/m/9a3563866a85a6395767d24bf9f9cfc1632a977528c41df0525bf6358421e2a4)
describes separate engine speed, gear changes and road speed. Trace the
tachometer reader and the lap recorder back to the player update. The
five paired HUD and RAM captures from the Motegi baseline give useful
32-bit candidates, in frame order 4460, 12000, 14500, 24600, 25300.

| Player offset | Observed values | Interpretation to test |
| --- | --- | --- |
| `B+0x1d4`, `B+0x1d8` | 1, 6, 6, 3, 1 for both | Match the highlighted gear. Distinguish requested and engaged gear during shifts. |
| `B+0x1dc` | 2675, 7568, 6654, 6671, 3555 | Follows the tachometer approximately. |
| `B+0x1e4` | 2641, 7692, 6653, 6744, 3584 | Also plausible. Check which one leads the needle. |
| `B+0x60` | 2916, 6695, 6664, 6156, 3292 | Matches `trunc(float_at(B+0x1fc) × 30/π)`. Identify the rotating component. |

At frames 12000 and 14500 the car is in sixth at almost the same speed,
yet the tachometer differs substantially. Deriving RPM from speed and
gear would miss that. Check idle, run-up, upshift, downshift, lift and
limiter. Establish the shift indication and limit from the game.

Publish a small, timestamped, read-only snapshot from the game thread.
Include validity, sequence, RPM, gear, speed and verified driving state.
First drive an on-screen LED strip and compare it to the cockpit through
several shifts. Then expose a versioned, opt-in local feed for dashboards
and an optional Fanatec adapter. No device I/O or guest RAM reads on the
render thread. Drop stale samples and blank owned LEDs on loss of play.

[Fanatec describes game integration for the LEDs](https://help.fanatec.com/hc/en-us/articles/30312122625553-How-do-I-activate-the-RevLEDs-or-flag-LEDs-on-my-wheel)
and [offers SDK access subject to conditions](https://help.fanatec.com/hc/en-us/articles/44194638149777-I-want-to-request-access-to-Fanatec-s-SDK).
Confirm access, supported functions and distribution terms before choosing
how to ship the adapter. Keep the game usable with no SDK. Test one LED
writer at a time alongside the Fanatec App on each rim. Start with shift
lights, then gear and speed where supported. Do not assume automatic App
recognition or identical LED layouts.

## Force feedback

The [Sega Twin service manual](https://wwyss.ch/Arcades_Manuals/Manuals/Arcades/F355%20Challenge%20Twin%20Manual.pdf#page=57)
has a motor test and adjustable steering resistance. The pinned
[F355 arcade drive-board model](https://github.com/craigshaw/flycast/blob/791b2bc3904f899d9753afcd1c8e709f1df358c1/core/hw/maple/maple_jvs.cpp#L732-L904)
models a variable spring, vibration and possible friction or damping.
It labels signed motor torque as a test-menu command. The USA Dreamcast
game has a live [tyre force calculation](#front-tyre-forces) and an
independent Jump Pack task. Neither establishes that Sega retained the
cabinet's motor controller.

### Arcade output search

**28 December 2026 · USA `1ST_READ.BIN` · SHA-256 starts `bf4d89d5`.**
The image contains NAOMI library identification at `0x0c174dc4` and
`0x0c174de4`. I checked the steering command consumers, the vibration
task, nearby pairs of drive-board command values and candidate nibble
packing in the main image. The apparent `f0/f1` pair at `0x0c063c2e`
and `0x0c063cca` passes IDs and coordinates to a graphics routine.
No verified path from steering physics to a cabinet motor emerged.
Indirect calls, other modes and dormant code remain open. There was
no comparison with an arcade executable.

A second check recorded Maple request headers before delivery, including
empty sockets. From boot through the scripted Motegi tests, the Racing
Controller sweep sent 20,552 requests across 5,123 lists. The pad and
Jump Pack wall test sent 18,679 across 4,653. Neither sent the arcade
[JVS bridge command](https://github.com/craigshaw/flycast/blob/791b2bc3904f899d9753afcd1c8e709f1df358c1/core/hw/maple/maple_devs.h#L51)
`0x86`. From frame 3951 the wheel run only polled the controller and
probed empty ports. The wall run also sent nine Jump Pack writes.
The tenth vibration write was in the menus. This bounds the negative
result to these devices, routes and game version.

### What the game actually sends

A simulated Jump Pack on A2 received real `SetCondition` messages
(command `0x0e`, function `0x00010000`). The straight and wall scripts
matched through frame 4451. The straight run had zero messages during
the drive. Turning into the wall dropped speed from 91 to 68 km/h at
4508. The game selected effect 1 and sent `000f7010`, `000f0710`,
`000f0010` on polls at frames 4509, 4511 and 4513. Two later bursts
followed effect 0 at much lower speeds. Both scripts also sent a menu
effect, so gate output by driving state.

In the steering sweep, effect 7 produced 21 pairs of `000f5010` and
`000f0010`. The game made effect selections even with both memory
cards attached. The last ID persists between events. Look for the
cooldown to reload and check the outgoing packets when available.
These are useful event cues. No signed steering torque or surviving
arcade motor command has been verified.

* In the USA binary the task at `0x0c079120` calls the selector at
  `0x0c079180`. The call at `0x0c07915c` passes player and effect to
  `0x0c078d00`. Look at `0x0c1eac08/0c` and the cooldown byte at
  `0x0c1bf0c1`. Follow the script pointers at `0x0c18b3ac` through
  `0x0c0eec80` and `0x0c0ee9d4`. Join `vibration-events.csv` to the
  input trace by poll number. Scripted tests never send device output.
* The table has 18 script pointers. The selector at `0x0c079180` checks
  the impact counter `B+0x49` for 30, written at `0x0c051a5c`. For
  `B+0x30c & 0x60`, it chooses effect 1 above 19 km/h and 0 otherwise.
  All six observed wall impacts matched, including the 19 km/h boundary.
  The signed angle difference at `B+0xee` was positive for the right
  test and negative for the left. Both first impacts selected effect 1.
  Check more contact geometries before using the angle for direction.
* With the cooldown clear, the branch at `0x0c07930a` tests bit 3 of
  `F+0x4fc`. It selects effect 6 at 6–19 km/h or 7 above 19 km/h.
  The Precision sweep selected 7 on 22 reloads, including at zero
  steering. This is a repeating event, separate from the tyre force.
  The pad and Jump Pack sweep above used a different input path.

### Front tyre forces

The player update at `0x0c03d420` calls `0x0c041a00`. With
`B = 0x0c2a40e0` and `F = 0x0c2bc46c`, the four wheel pointers at
`F+0x100` through `F+0x10c` resolve to `W = F + 0x110 + 0xf8 × i`.
The front pair (0 and 1) have local Z −1.429 and receive the steering
angle from `B+0x3c`. The rear pair have Z +1.021 and omit that term.

| Per-wheel field | Evidence in the USA game |
| --- | --- |
| `+0x34` | Normal load proxy. `0x0c03f980` projects the nonnegative suspension term onto the contact normal. `0x0c042ba0` uses it to calculate the limit at `+0xc8`, which can be averaged across an axle. |
| `+0xf2` | Signed slip angle. `0x0c0421ec` stores travel direction (`+0xf0`) minus wheel direction (`+0x32`), wrapped to 16 bits. Multiply by 360/65,536 for degrees. Prefer the individual wheels during impacts. |
| `+0xac`, `+0xe8` | `0x0c043780` computes lateral demand from folded slip, speed and tyre parameters. `0x0c043f56–0x0c043fbe` mixes the response factors across axles, scales demand and stores the applied factor. |
| `+0xb4` | Signed lateral force in game units. `0x0c044000` rotates the reduced lateral and longitudinal terms into the travel frame. The store at `0x0c0440f4` includes a half-strength branch when the previous longitudinal slip ratio at `+0xe4` is at least 1. The new ratio is written later at `0x0c0441be`. |
| `+0x94` | Force vector. `0x0c0447ce–0x0c0447da` scales the lateral axis at `+0x64` by `+0xb4`. The car update consumes the vector at `0x0c03e346` and `0x0c03e58e`. The latter path also computes a moment about the car body. |

**Mirrored steering tests.** Each column below gives the mean of the two
front `+0xb4` values. Right and left identify the initial steering direction
in two separate runs. A return to centre can leave a sizeable force.

| Frame | Input in each run | Right first | Left first |
| ---: | --- | ---: | ---: |
| 4452 | 25% at 79 km/h | −448 | +426 |
| 4471 | Still at 25% | −146 | +130 |
| 4472 | Reverse direction | +722 | −741 |
| 4532 | Return to centre after a second reversal | +279 | −292 |
| 4602 | Full steering at 111 km/h | −1,779 | +1,769 |
| 4625 | Still at full steering at 110 km/h | −601 | +600 |

The first impacts came later, at 4645 and 4676. The response factor
fell from about 0.90 to 0.27–0.28 before impact while slip increased.
At frame 3972, 25% steering at zero wheel travel speed yielded zero
lateral force in both tests. Low-speed resistance needs separate study.
These forces support a **derived** steering model. No calibrated steering
axis moment, steering trail or motor polarity has been established.

### Force trace checks

Private results are under `private/recomp/static-v1/wheel-rig/force-20261228/`.
The local physics diagnostic `d6d43d54` sampled the car and wheel records
at scanout. The independent bus diagnostic `4e5548e6` repeated the
[scripted](../tests/flycast/run_wheel.py) `sweep wheel-fine` and
`wall pad-vib` cases. Wheel traces matched the retained references
byte for byte. Both diagnostics used disposable homes and simulated
devices. All six runs completed under strict native execution with no
game-instruction interpreter fallback or physical device output.

For the mirrored tests use the same grid plan, full throttle from 4184,
and signed input steps at 3970, 3990, 4010, 4450, 4470, 4510, 4530,
4600 and 4720. Use 8192, 16384, 0, 8192, −8192, 8192, 0, 32767 and 0
for the right run. Negate each for the left run. End at 4780.

From frame 3951, all 14,680 wheel samples across the four physics runs
matched the wrapped slip subtraction exactly. Recomputing the demand
with the recorded response factor, the force rotation and the vector
projection gave absolute errors below 0.002 game units. This checks how
the game applies its factor. Predicting the factor from surface and
tyre state remains open. See `verification.json`, `maple.json`,
`tyre-traces.csv` and the interactive `front-tyres.html`.

### Stage 1 · Virtual force feedback

The [model](../src/runtime/input/virtual_force.h) produces a signed number
from −1 (left) to +1 (right). In recording mode the only output is a
[CSV trace](../src/runtime/input/force_trace.h). There is no device
effect, torque calibration or change to the steering command. The model
uses the command consumed by the car, so it follows the game's input
timing. These gains are starting points for comparison.

* **Tyres.** Take the front mean of `+0xb4` divided by 2,400. Keep the
  sign even when the steering returns to centre. The game already scales
  lateral force by `+0xe8`. Fade linearly to zero below 6 km/h and below
  80 combined front load units (about a tenth of the stationary reading).
  In the pad wall test both loads read zero at frame 4510 despite a mean
  of −2,878. The load check removes that spike.
* **Slow steering.** Below 12 km/h, blend in centring opposite displacement
  (0.10 at full lock when stopped) and damping opposite the change in
  steering per tick (gain 1.2, capped at 0.10). Both fade out at 12 km/h.
* **Walls.** On the edge to counter 30, require the contact mask, a
  nonzero angle and a drop in speed. Use the opposite sign to the angle
  and 0.005 per km/h lost, capped at 0.15. Apply 100%, 75%, 50% and 25%
  over four ticks. This sign is provisional. Ignore Jump Pack repeats.
* **Limits.** Log each component, the sum (`target`) and the result
  (`output`) after clamping to ±1 and limiting changes to 0.375 per tick.
  This preserves the quarter-lock reversals in the scripts. These limits
  apply only to the virtual trace.

The guest thread samples at scanout. Require the active player callback
on track and all four expected wheel pointers. Invalid data, an inactive
player, a repeated or skipped tick, or a gap over 100 ms cuts output to
zero and clears force history. The first valid sample establishes a
baseline at zero. Scripted checks use a deterministic clock. Live traces
also require fresh foreground wheel input and use a monotonic clock.
The final `end` row is an explicit zero after the last scanout.
An in-process recorder cannot stop a real device if the game stalls.

**Reproduce.** After the standalone build, run
`python -B tests/flycast/run_force.py` with installed USA data. This
uses disposable homes, scripted inputs and no physical devices. For
optional live diagnostics set `F355_VIRTUAL_FORCE=1` in the launch
environment with the wheel profile enabled. Save
`cache/last/virtual-force.csv` before the next launch. Recording is off
by default. The switch also works with the cold scripted wheel probe.
Ordinary pad play and recording playback do not open the trace.

Five original-view Motegi checks with build `fcd4f093` completed in
strict native mode with zero game-instruction fallback. The four
existing wheel traces matched byte for byte. All 7,340 front wheel
samples from frame 3951 matched the earlier capture for force, load,
response and slip. Repeating the right run with the recorder off gave
identical input and wheel traces, execution, input and save reports.
See `private/recomp/static-v1/wheel-rig/virtual-force-v1/virtual-force.html`
for an interactive comparison.

| Test | Peak absolute output | Rate-limited ticks | Wall pulses |
| --- | ---: | ---: | ---: |
| Right first | 0.517 | 2 | 2 |
| Left first | 0.513 | 1 | 1 |
| Precision sweep | 0.594 | 5 | 0 |
| Pad wall with Jump Pack | 0.807 | 4 | 3 |
| Pause at quarter lock | 0.190 | 0 | 0 |

No target clipped. At frame 4472 the virtual force reversed immediately
to +0.301 and −0.309. The release at 4532 left +0.116 and −0.122,
settling within 0.004 of zero by 4552. The full-lock step at 4602 hit
the rate limit. Output peaked one tick later, then softened to −0.250
and +0.250 by 4625. The pause check was silent from 4462 through 4561,
primed at 4562 and resumed at 4563. Check clean laps, kerbs, opposing
cars, in-game replays and a live wheel trace before tuning for hardware.

### Long Beach tuning

The DD1 recording from 28 December contains 10,143 consecutive active
samples. The largest force came three ticks after a slow wall contact.
Removing the pulse alone lowered the peak from 83% to 82%. Two further
events dropped 30 km/h in one tick with no wall flag. The driver reported
contact with other cars. The log cannot identify the other objects.

* A new wall flag with counter 30, or a drop of at least 15 km/h in one
  tick, starts 12 ticks of protection. Above 24% magnitude, compress the
  excess towards a ceiling of 30%. Limit changes to 12 percentage points
  per tick during that window. Drop residual force immediately if it
  would exceed the ceiling or carry the wrong sign through a reversal.
  A speed drop by itself never generates a pulse.
* To make understeer clearer, approximate the loss of steering trail with
  a smooth reduction in resistance from 5° to 12° of mean absolute front
  slip. The reduction reaches 25% at 60 km/h and a quarter lock or more.
  Fade it out towards centre and below 60 km/h, reaching zero at 30 km/h.
  Leave forces that help unwind a slide alone. The existing tyre response
  factor stays in the game's force calculation.
* The CSV keeps the sum in `target`. The extra columns report the
  fraction of resistance removed (`relief`), the protection window
  (`collision`), the softened target (`guarded`) and whether the player
  consumed a fresh Precision command matching the car (`controlled`).
  The latter checks input routing. Scripted Precision checks can set this
  field but have no access to the live output worker.

Replaying the saved samples through the revised C++ model changed 75
outputs by more than 0.000001. Peak virtual forces in the first three
event windows fell from 83.0%, 37.0% and 44.9% to 29.7%, 18.6% and 26.8%.
At the next wall contact the sharpest reversal went from 32.5 to 12
percentage points per tick. From frames 10597 to 10647 resistance went
from 22.9% to 15.5% as front slip rose from 5.85° to 13.50°. See the
private comparison in `private/recomp/static-v1/wheel-rig/virtual-force-v2/long-beach.html`.

### DirectInput force feedback

**Experimental, off by default.** The [recording launcher](../tools/input/F355-Record-Force.cmd)
always disables device output. With the existing Precision profile,
use this launcher first. Check `cache/last/wheel-input.txt` for the
selected axis, actuator flag, finite constant force support, auto-centre
readback and zero signed gain. Check the force CSV for a sustained run
of controlled samples. This inspection does not acquire exclusive access,
change auto-centre or create an effect.

The [Windows backend](../src/runtime/input/direct_force.h) uses the same
device and axis as steering. For supervised development the following
keys live in the existing `[Wheel]` section. This example leaves gain at
zero. Use a normal launch for device work. Restart after editing.

```ini
ForceFeedback=DirectInput
ForceGain=0
ForceDirection=Normal
ForceLimit=2
```

* `ForceFeedback=Off` or an absent key disables the backend. A nonzero
  `ForceGain` requires an explicit `Normal` or `Reverse` polarity. On the
  [tested DD1](test-plan.md#wheel-and-pedals) positive DirectInput magnitude
  moved X left and negative moved X right. The model defines positive
  as right, so this adapter and base need `Reverse`. Verify other devices
  separately. Gain is an integer from 0 to 100. Zero in the profile disables
  output. Manual profiles keep `ForceLimit` (1–100%, default 2% for
  compatibility). Set it to 100 to use the full range. The DD1 driving
  launcher defaults to gain 5 and uses the full ±10,000 range.
  Check the saved gain before driving.
  The game never adjusts base strength.
* The [driving controller](../src/runtime/input/force_drive.h) requests
  `round(model / 0.30 × signed_gain × 100)` before saturation, road
  cues and the rise limit. The fixed reference covers sustained loads
  around 0.28 in Long Beach. A model value of 0.15 at gain 40 requests
  2,000 units before polarity. Peaks above 0.30 can request a higher
  percentage than the gain setting. At each fresh tick magnitude can grow
  by at most `10 × gain` units. At gain 100 a full-scale step takes ten
  updates (about 167 ms). Reductions and stops take effect immediately.
  Command percentages describe software output. Torque is unmeasured.
* Enable **Force feedback** in **Wheel & pedals**. Keep the hardware stop
  accessible. The reader needs 150 ms of neutral input on acquisition.
  After eight consecutive fresh player-controlled frames and physics
  ticks, the worker can create a zero effect. It waits for another fresh
  tick after setup. A held pedal at the lights does not block feedback.
  Commands stay at zero at 0 km/h. The target fades in over the first
  30 moving updates. Sign changes pass through zero.
* Only the input worker opens the actuator. It switches to exclusive
  foreground access, saves and disables auto-centre if necessary, and
  checks the reported [effect duration](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416616%28v%3Dvs.85%29).
  Each new sample can [restart](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417952%28v%3Dvs.85%29)
  a single 40 ms constant force. Polling never extends an old sample.
  At 50 ms without a fresh update the worker stops independently of
  game progress. It unloads and releases the effect and keeps exclusive
  foreground input across menus and race finishes. The next controlled
  sequence creates a fresh zero effect. The reader
  unacquires the wheel and restores the original auto-centre setting when
  it exits, including on focus loss or game exit. Driver faults lock
  output off and retire the reader.
* A missing player or fresh command, pause, loss of focus or input,
  skipped tick, F10, strict stop or exit cancels output. Ordinary pauses
  require a fresh handover and fade on resume. Driver failures lock out
  further output for the session. Checks and recording playback
  bypass wheel configuration. Wheel quick slots remain disabled.

All five scripted Motegi runs matched the earlier wheel and input CSVs
byte for byte with strict native execution and no instruction fallback.
The [fake driver checks](../tests/flycast/force_output_test.cpp) exercise
command limits, missed ticks, expiry requests, stop and recovery paths.
The DD1 has passed isolated polarity and six-second continuous tests.
Physical expiry under stalls and in-game feedback still need validation.

An early Long Beach replay ran 10,143 active ticks through the original
2% controller with a fake device. It assumed 60 Hz,
neutral at setup and valid player control because the original capture
predates the control witness. The replay reproduced the revised model
within 0.000001. At signed gain −5 the median absolute command at
30 km/h or more was 34/10,000, the 95th percentile 104/10,000 and
the peak 175/10,000. No command hit the 200-unit cap. At gain −2 the
peak was 70/10,000. These results describe command scaling only.

### DD1 live test (Stage 3A)

Use the [standalone tester](../tools/input/README.md#live-3a) with the
game closed. This isolates repeated force commands from car telemetry.
The [test signal](../tools/input/dd1_live.h) combines displacement from
centre and velocity from successive X readings. The spring subtracts
128 counts from the absolute displacement with a floor of zero. Damping
saturates at one centre-to-lock distance per second. Each term opposes
its input. Only the DD1 mapping reverses the right-positive target.

The tester sends the synthetic signal through the game's link, output
controller and DirectInput adapter at 60 Hz. Each run needs a new arm
and trigger and lasts at most six seconds. A separate thread draws the
latest snapshot. An unresponsive display, missed tick, lost input or
unexpected effect status stops the run. The [hardware checklist](test-plan.md#wheel-and-pedals)
remains open until the DD1 confirms feel and stop behaviour.

### In-game driving (Stage 3B)

The [DD1 drive launcher](../tools/input/README.md#in-game-dd1-drive-stage-3b)
selects a session-only [driving configuration](../src/runtime/input/force_drive.h)
for the verified DD1 X/Y/Rz mapping. It requires Precision, rejects a
concurrent pulse request, checks device gain and actuator state on open,
then checks reported playback against the preceding command on each new
driving frame. With other profiles, choose
gain, direction and limit explicitly in `wheel.ini` after verifying the
device. The model and rate limits are shared.

When the DD1 reports **stopped** after a nonzero command, the worker
stops and unloads the effect. Successful cleanup keeps the same reader
and live controls. An effect that previously reported playing can
start a fresh handover after a gap of at least two
nominal 60 Hz frames (33 ms on the worker clock). This threshold comes
from the [DD1 incident](test-plan.md#wheel-and-pedals). The effect
duration remains 40 ms. The game discards the interrupted command,
waits for eight fresh driving ticks, creates a new zero effect,
rechecks gain, actuator state and idle playback, then fades in as usual.

The worker allows two recoveries in any rolling 30 seconds of active
driving. Each recovery starts counting when the old effect closes
successfully. Its entry expires exactly 30,000 driving milliseconds
later. The clock advances between fresh, moving, player-controlled
samples with feedback enabled. Zero demand while moving counts.
Standing still, pausing, switching apps, disabling feedback and opening
Settings neither advance the clock nor clear the history. Changing
readers preserves the history for the game session.

The amber **FFB RECOVERING** arrow stays on until the new effect
reports playback and completes the 30-tick fade. Another unexpected
stop before then, a third recovery request inside the window, an early
stop or unconfirmed playback locks feedback while preserving input
after successful cleanup. An unreadable status, playback at zero,
failed setup or cleanup, or a setup timeout during recovery also
retires the reader. A red padlock and **FFB LOCKED** indicate that a
game restart is required. Neither indicator appears with feedback off
or gain at zero. F10 and reconnect cannot clear a lock.

The DD1 feedback events in `wheel-input.txt` include `driving_ms`
and `recoveries_30s`. A `Feedback recovered` line marks verified
playback after fade-in. Look for `effect stopped during recovery` or
`recovery limit` to distinguish a failed retry from three interruptions.

The Force feedback tab adjusts gain, road (50%), kerb (50%), impact (50%)
and damping (20%). All range from 0 to 100%. Zero gain stops output.
Live damping opposes steering motion at all speeds, reaching at
most 0.08 model units at 100%. Impact scales the directional wall cue
and speed-loss unloading. Collision protection stays active at zero.
Scripted and recording-only runs retain the original low-speed damping.

**Settings → Steering wheel** in the launcher and **F10** share the
five adjustments, the feedback switch and the overlay switch. F10 pauses
feedback and loads the live values into the editor. **Cancel** or a second
F10 drops only the edits in the dialog. **Save & resume** applies and
stores the current values, even if nothing changed in the dialog. Exiting
the game does not persist the F5 shortcut.

The installation stores `WheelDevice` and `UseWheel` under `[F355]` in
`settings.ini`. Each `[Wheel.<id>]` section holds `ForceFeedback`,
`WheelGain`, `WheelRoad`, `WheelKerb`, `WheelImpact`, `WheelDamping` and
`ShowWheelOverlay`. Older installations can still read the global tune.
An existing manual Precision DirectInput profile supplies the initial gain
until a launcher value is saved. The hardware profile still determines
output capability, polarity and limit. The feedback switch cannot override
a disabled hardware profile, recording session or driver fault.

The live player task gates both the overlay and **F5**. Precision steering
also requires a newly consumed player command. Loading screens, menus,
pause and replay cannot toggle the overlay. The [wheel session](../src/runtime/input/wheel_session.h)
discards pending button presses when the game changes context, before
another USB poll is required. A button held across the boundary must be
released before it can trigger the new action.

F10 retires the active reader before the dialog takes focus. The reader
generation is checked under the input lock so a delayed read failure
cannot lock out a replacement reader. On return, a previously ready
setup can continue from one fresh sample taken in the first 250 ms
after closing Settings. Time spent editing does not count. Loss of
application focus or a device change in Settings, failed acquisition
or timeout cancels that exception. Startup and reconnects still require
neutral, including the release of held buttons. A genuine in-play
driver fault keeps feedback locked off until restart.

The input reader distinguishes track selection from a paused race using
the track scene independently of the player command. A read failure can
recover without a feedback lockout only after at least 100 ms of fresh
off-track frames, with no pending or active effect. The reader still
discards all inputs and requires the same hardware and a fresh neutral
interval. A previous fault stays locked. Missing hardware at startup
and normal menu disconnects no longer trigger a bottom-screen notice.
Each reader logs the polls that reached the game, the polls waiting for
neutral, the steering range, pedal peaks and button activity.

**F5** toggles the overlay without changing output. The separate red
**BRK** and green **THR** bars read the latest mapped pedal axes before
assists. The amber pointer and **STEER** percentage use the mapped
steering axis, with full left and right both reaching 100%. The force bar
shows the last command in the same coordinates, with positive pointing
right. The DD1 adapter reverses device polarity for display only. The
command log retains the raw DirectInput sign. Input-only profiles keep a
compact steering scale and both pedals. Stale or disconnected inputs hide
the overlay. **CLIP** stays red for
450 ms after an out-of-range request, even if the rise limit further
reduced that command. A manual ceiling below full range shows as **CAP**.

The input worker publishes up to 108,000 rows to a preallocated buffer.
A separate writer flushes `force-commands.csv` every 250 ms and at exit.
Shutdown requests a stop before joining the CPU. The window services
sent Win32 messages while joining the reader. Check the stop row at the
finish even if the game remains open. On exit check `Wheel input released 1`
in `wheel-input.txt` and `window closed` in `wheel-exit.txt`. The latter
records the shutdown stages. Join driving rows
to `virtual-force.csv` by `frame`. `ms` is the worker's steady-clock
sample time, `x` is signed wheel input and `model` is the normalised
right-positive signal. `signed_gain` includes device polarity. `limit`
and `di_command` use DirectInput units. Compare `requested` before
saturation with `target` after saturation, unloading and surface detail, and `di_command`
after rate limiting. `clipped` and `rate_limited` track these separately.
The four `_pct` columns record the effect settings. `written=1` marks a successful
command including a transition to zero. `playing_before=-1` means the
status was unavailable or unchecked. A stop or fault marks the end of
a stream and can share its final frame number. Check `wheel-input.txt`
for the reason, any release failure and the count of dropped rows.

The [surface cues](../src/runtime/input/force_trace.h) replace the
single-tick `road_dip` in older captures. The new `road_di` and `kerb_di`
columns give signed contributions in DirectInput units before the final
rise and reversal checks. Both fade near command saturation and stop at
20 km/h or below, on loss of front support or control, and during impacts.
The mixer gives kerbs first use of the remaining range. Set both controls
to zero to isolate the underlying tyre, damping and impact forces.

* **Road** mixes three synthetic wavelengths sampled by distance travelled.
  Acceleration of the combined front load increases the amplitude. The
  texture builds with speed to 100 km/h. At gain 95 and road 50 the
  maximum contribution is 475 units, even with little steering load.
* **Kerb** looks for abrupt changes in both combined load and left/right
  balance. A change of more than 30 units in both per-tick deltas starts
  two fading cycles over ten ticks. The first pulse eases a loaded wheel.
  At gain 95 and kerb 50 the maximum contribution is 950 units. A teal
  underline appears for 300 ms after a kerb contribution. This identifies
  a suspension event. The game supplies no confirmed kerb ID here.
* **Impact** retains the wall response. A speed loss of at least 10 km/h
  in one tick without a wall counter requests up to 50% unloading at
  maximum impact strength. `impact_dip` records the 0–100 detector level.
  A smaller sudden loss (6 km/h) or a sharp tyre force change can mute
  surface cues for twelve ticks without triggering extra impact force.

### DD1 stationary pulse

The [original in-game checks](test-plan.md#wheel-and-pedals) used a
single 40 ms pulse of −20 or −200 DirectInput units. Those experimental
launchers are retired. The current game rejects `F355_DD1_MINIMUM`
requests. Recording mode always takes precedence and suppresses output.
Use the [standalone tester](../tools/input/README.md#standalone-dd1-test)
for stationary tests. The [DD1 guide](https://assets.fanatec.com/fanatec-pwa/image/upload/downloads-prod/pdfs/P-WB-DD1-QG-EN_Print_02.pdf)
covers the Torque Key and start-up calibration.

Creating a zero effect occupied the reader for three game ticks in
the first DD1 trial. The worker allows 100 ms for setup while enforcing
50 ms signal freshness and consecutive publications. It reads the
controls again and waits for the next fresh tick before driving.
The DD1 can report STOPPED alone at idle. The adapter checks device
gain and [actuator state](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417664%28v%3Dvs.85%29)
and accepts that idle result. It never changes the device gain.

### Before enabling motors

* Keep output off by default. Start with a test backend that records
  direction, magnitude, slew, clipping and stops. Prove the forces oppose
  displacement for centring and motion for damping. Reject invalid values,
  clamp magnitude and rate of change, and let emergency zero bypass ramps.
* Let the device worker alone command the selected steering actuator.
  Use short, finite effects renewed by new simulation samples with an
  independent timeout. Verify actual expiry on the device, including a
  stalled game or writer. A faster output loop cannot create extra physics
  samples. Restore driver auto-centre settings on release.
* Require foreground live driving, advancing game ticks and explicit
  enablement. The [camera's player flag](../src/runtime/presentation/aspect.h)
  deliberately survives pause. Detect pause independently. Stop and
  release on menus, F10, loss of focus, stale data, disconnect, replay,
  restore, strict stop or exit. Never restore motor commands from a save.
  Require a restart after a driver fault or mid-drive input failure.
* For the first supervised test follow the [DD1 manual](https://assets.fanatec.com/fanatec-pwa/image/upload/downloads-prod/pdfs/P-WB-DD1-Manual-EN_web.pdf).
  Use reduced torque mode, a low base-side limit, an accessible hardware
  stop and software gain starting at zero. Check stop behaviour and
  direction at minimum force before driving. Stop on oscillation, spikes
  or unexpected motion. Validate each effect separately, then repeat the
  same corners with and without feedback.

## Regression and release checks

* Extend [controller](../tests/flycast/controller_test.cpp),
  [settings](../tests/flycast/settings_test.cpp) and
  [Maple](../tests/flycast/maple_transport_test.cpp) tests with asymmetric
  ranges, jitter around zero, inverted and combined pedals, split devices,
  duplicate names, quick taps and lost devices. Test all output stops with
  a fake clock. Automated runs must never operate hardware.
* Keep [recordings](../src/runtime/app/recording.h) deterministic. Store
  the guest identity and steering mode with the full mapped inputs. Treat
  legacy recordings as pad input. Verify playback with all devices absent.
  Version quick-state compatibility, including pending Maple replies.
  Reject incompatible restores without overwriting a slot or either card.
* Use `./tools/build.ps1 -Target Checks`, then
  `./tools/flycast/build.ps1 -Standalone -MachineTest` with installed data
  for the changed boundary. Run bounded device and race checks first.
  Follow the [integration checks](../tools/README.md#local-gameplay-checks).
  For shared timing changes, compare both original and wide Motegi runs
  against their references for clocks, input markers, CPU and RAM,
  captures and both cards. Require the intro skip and zero SH-4 fallback.
  On a new strict stop capture the first target and verify the connected
  region. Report any game-instruction interpreter use separately from
  hardware hosting.
* Record physical results in the [test plan](test-plan.md#wheel-and-pedals).
  Test a separate USB pedal set and a second wheel family before claiming
  broad compatibility. Two rims on the same base test button layouts.
  List input, force and LED support separately for each tested combination.
