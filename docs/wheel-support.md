# Steering wheels, pedals and force feedback

**Standalone USA game · 28 December 2026**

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

## First playable build

For the DD1 trial, place [wheel.ini](../tools/input/wheel.ini) beside
`F355.exe` in an installed game folder. [First drive instructions](../tools/input/First-drive.txt)
include the controls and comparison procedure. Restart after changing
the file. With no file or `Mode=Off` the standard pad path stays active.

* **Precision** uses the full signed steering sample. **Original** uses
  the unmodified 8-bit Racing Controller response for comparison. Both
  modes retain the two virtual cards, the game's pedal response, assists,
  steering limits and the original intro skip. Use the keyboard to enter
  the game, confirm and back out of menus. F10 edits pad and keyboard
  settings. Session recording and quick slots are disabled in wheel mode
  until their formats carry device identity and pending inputs.
* The [Windows reader](../src/runtime/input/wheel_windows.cpp) matches
  a single combined device by decimal VID, PID and button count. It uses
  shared foreground access and does not send effects. The probe's D1
  number is deliberately absent from the profile. Release controls and
  centre the wheel after focus returns. A fresh neutral interval guards
  against the DD1's initial midpoint readings. Buffered button edges keep
  short pulls, with a release between successive shifts. The on-screen
  notice reports readiness and failures. After exiting, examine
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

**Paddles and menus.** Bind right paddle to Up and left paddle to Down
for default wheel Type A while driving. Check alternatives when the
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
exclusive access for forces. When armed, use one foreground session for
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

### Settings → Controls → Wheel

1. Select a rig or choose **Bind by moving**. Turn left, return to centre
   and turn right. Capture the two spans separately. Reject noisy or
   incomplete travel. Show the measured centre and direction.
2. Press and release throttle and brake separately. Detect inverted axes,
   show simultaneous input, and confirm a repeatable full-brake pressure.
   Offer combined-axis splitting only for legacy sets and explain that
   such a device cannot report both pedals together.
3. Bind paddles, Start, confirm, back, navigation and assists. Verify the
   actual in-game actions with the selected device layout. Provide a test
   mode that consumes button presses without navigating away.
4. Show raw readings, calibrated steering in degrees and pedal percentages,
   plus what reaches the game in a developer view. Start linear with no
   added smoothing, acceleration, speed curve or dead zone. Allow small
   per-axis dead zones and saturation trims only where the meters show a
   need. Save named rig profiles separately from driver saves. Allow
   shared pedal calibration and separate button layouts for different rims.

Follow the existing [F10 save and cancel behaviour](playing.md#driving).
Apply calibration edits while paused. A change to the controller presented
at boot takes effect next launch. If the base cannot identify the rim
reliably, provide an explicit layout selector. Leave clutch, H-pattern
selection and pedal vibration for later evidence of suitable game signals.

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
It labels signed motor torque as a test-menu command. The Dreamcast
build's retention of any of this logic is **unverified**.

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
* The four candidate records are at
  `W = 0x0c2bc46c + 0x110 + 0xf8 × i`, for i from 0 to 3.
  In 160 retained observations across eight cars and five snapshots,
  the vector at `W+0x94` matched the unit vector at `W+0x64` times
  the signed value at `W+0xb4` to within 0.0001 per component.
  In the wheel sweep this last value for wheel 0 went from about −459
  to +699 as the input reversed from +32 to −32 at frames 4522/4532.
  These are candidates for tyre forces. Direction, units, contact and
  the relationship to steering effort still need validation.

### Investigate without moving the wheel

1. Trace from steering, contact and player update routines to possible
   outputs. Look for changing spring strength, damping and impact events
   as well as a signed aligning moment. Check for callers and live updates
   during driving. A matching constant or inactive routine is insufficient.
2. Extend the Jump Pack comparison to clean laps, kerbs, both sides
   of the track and car-to-car contact. Separate impact and sustained
   effects from steering load.
3. Prefer a verified aligning moment. If only arcade effect parameters
   survive, reproduce their measured behaviour as a separate option.
   Otherwise test a derived model using verified front tyre load, lateral
   force and slip. Compare both turn directions, steady cornering, front
   grip loss, recovery and impacts.
   If only centring and damping are defensible, label them as such.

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
  Require deliberate re-arming after a fault or reconnect.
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
