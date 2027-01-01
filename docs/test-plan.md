# Gameplay test plan

**✓ means tested. A blank means we still need evidence.** Tick only the
steps you checked in the USA Windows game. In the last column, add the
date, build and what happened. If something fails, leave the tick blank
and note the step, symptoms and any [stop address](playing.md#reporting-a-problem).
Keep saves, recordings and full reports private.

[Arcade](#arcade) · [Single Play](#single-play) · [Championship](#championship) ·
[Unlocks](#course-unlocks) · [Race events](#race-events) · [Menus](#menus-and-options) ·
[Car settings](#car-settings) · [Saves and Driving Data](#saves-and-driving-data) ·
[Windows](#windows-and-launcher) · [Wheel and pedals](#wheel-and-pedals)

**Start** means the chosen course loaded into the correct session.
**End** means you completed the steps listed for that mode. Leave Race
end blank after a preview, timeout or retirement. **Inter.** means
Intermediate. Use the default lap setting for the first pass. Note
changes to level, view, controls or setup alongside the result.

Existing ticks come from standalone runs on several builds. Eight-character
codes identify executable hashes. Script links point to related test code.
Use the [controls guide](playing.md#driving) and a separate test driver
for saves and unlocks.

## Arcade

Choose **course → level → mode**. The tables group by mode so you can work
down the tracks. **Suzuka** means the full circuit throughout.

- **Race** — Finish all laps against the field. Check placing, time and
  the post-race sequence through the driving-data prompt.
- **Driving** — Set a lap time, let the clock expire and let Continue
  count down. Check the end screen. Test accepting Continue separately.
- **Training** — Follow the line and braking instructions, complete the
  required laps and check the end screen.

The [short Training and Driving runs](../tests/flycast/check_modes.py)
used `46370232` unless noted. The [Race plans](../tests/flycast/track_plans.py)
reuse Motegi steering on other tracks and can hit barriers.

| ID | Route | Novice start | Novice end | Inter. start | Inter. end | Evidence |
| --- | --- | --- | --- | --- | --- | --- |
| AR01 | Arcade → Race → Motegi | ✓ | ✓ |  |  | `9c5f5534` · [4:3 and 16:9](../tests/flycast/check_saves.py) · third, 2:49.045, into race two |
| AR02 | Arcade → Race → Suzuka Short | ✓ | ✓ |  |  | `b8923836` · [16:9](../tests/flycast/check_suzuka.py) · second, 2:58.832, credits and prompt |
| AR03 | Arcade → Race → Monza | ✓ |  |  |  | `91f91143` · 16:9 and 32:9 · partial drive |
| AR04 | Arcade → Race → Sugo | ✓ |  |  |  | `91f91143` · 16:9 and 32:9 · partial drive |
| AR05 | Arcade → Race → Suzuka | ✓ |  |  |  | `91f91143` · 16:9 and 32:9 · partial drive |
| AR06 | Arcade → Race → Long Beach | ✓ |  |  |  | `91f91143` · 16:9 and 32:9 · partial drive |
| AD01 | Arcade → Driving → Motegi | ✓ | ✓ |  |  | `driving` · 16:9. 31 Dec 2026 · `75a9631b` · Completed four laps at 32:9. The clock expired on lap five. All five rows stayed aligned through Continue. GAME OVER led to the 4:3 save prompt. |
| AD02 | Arcade → Driving → Suzuka Short |  |  |  |  |  |
| AD03 | Arcade → Driving → Monza |  |  |  |  |  |
| AD04 | Arcade → Driving → Sugo | ✓ |  |  |  | `driving-sugo` · 16:9 |
| AD05 | Arcade → Driving → Suzuka |  |  |  |  |  |
| AD06 | Arcade → Driving → Long Beach | ✓ |  |  |  | 28 Dec 2026 · [mode audit](../tests/flycast/check_modes.py) · `cf99c7c4`, 16:9, lap 1 at 0:49.368 |
| AT01 | Arcade → Training → Motegi | ✓ | ✓ |  |  | `training` · 4:3 matched reference. 31 Dec 2026 · `75a9631b` · Four laps in 2:50.008 at 32:9. The fourth time stayed below the third and the list cleared GOAL. GAME OVER led to the 4:3 save prompt. |
| AT02 | Arcade → Training → Suzuka Short |  |  |  |  |  |
| AT03 | Arcade → Training → Monza |  |  |  |  |  |
| AT04 | Arcade → Training → Sugo |  |  |  |  |  |
| AT05 | Arcade → Training → Suzuka | ✓ |  |  |  | `training-suzuka` · 16:9 |
| AT06 | Arcade → Training → Long Beach |  |  |  |  |  |

## Single Play

Select the course, level and mode, then **Start**. There is no Arcade time limit.

- **Race** — Finish and check the lap breakdown and results menu.
- **Driving** — Set a lap, pause and choose **Quit** to reach results.
- **Training** — Check guidance through the final lap and reach results.

The original [Motegi runs](../tests/flycast/check_series.py) used
`79eea820` at 16:9. Courses 07–11 require [unlocks](#course-unlocks).
Fiorano is a test track. Check that Race is unavailable there in U10.

On 28 December 2026, build `da6034ff` kept the Intermediate Driving
starts in SD01 and SD02 at 32:9 from the exterior shot through the cockpit
countdown. Both strict native runs matched all 5,310 frame clocks and
input events from `b0113ace`. The [camera and HUD checks](../tests/flycast/aspect_test.cpp)
cover the rolling start and the handoff to normal driving.

| ID | Route | Novice start | Novice end | Inter. start | Inter. end | Evidence |
| --- | --- | --- | --- | --- | --- | --- |
| SR01 | Single Play → Race → Motegi | ✓ | ✓ |  |  | `race` · third, 2:49.045, name entry and Retry |
| SR02 | Single Play → Race → Suzuka Short |  |  |  |  |  |
| SR03 | Single Play → Race → Monza |  |  |  |  |  |
| SR04 | Single Play → Race → Sugo |  |  |  |  |  |
| SR05 | Single Play → Race → Suzuka |  |  |  |  |  |
| SR06 | Single Play → Race → Long Beach |  |  |  |  |  |
| SR07 | Single Play → Race → Atlanta |  |  |  |  |  |
| SR08 | Single Play → Race → Nürburgring |  |  |  |  |  |
| SR09 | Single Play → Race → Laguna Seca |  |  |  |  |  |
| SR10 | Single Play → Race → Sepang |  |  |  |  |  |
| SD01 | Single Play → Driving → Motegi | ✓ | ✓ | ✓ |  | 31 Dec 2026 · `75a9631b` · Novice held 32:9 through Pause → Quit on lap ten (W48). Results listed all nine completed laps at 4:3. On `6f99ab32`, quitting on lap two gave the same 50.770 s lap in name entry and Results. Earlier Intermediate rolling start at 32:9. |
| SD02 | Single Play → Driving → Suzuka Short |  |  | ✓ |  | Intermediate rolling start at 16:9 and 32:9. All 11 on-track captures at 5120 × 1440 in the Superwide camera check |
| SD03 | Single Play → Driving → Monza |  |  |  |  |  |
| SD04 | Single Play → Driving → Sugo |  |  |  |  |  |
| SD05 | Single Play → Driving → Suzuka |  |  |  |  |  |
| SD06 | Single Play → Driving → Long Beach |  |  |  |  |  |
| SD07 | Single Play → Driving → Atlanta |  |  |  |  |  |
| SD08 | Single Play → Driving → Nürburgring |  |  |  |  |  |
| SD09 | Single Play → Driving → Laguna Seca |  |  |  |  |  |
| SD10 | Single Play → Driving → Sepang |  |  |  |  |  |
| SD11 | Single Play → Driving → Fiorano |  |  |  |  |  |
| ST01 | Single Play → Training → Motegi | ✓ | ✓ |  |  | 31 Dec 2026 · `75a9631b` · Four laps in 3:23.815 at 32:9. Guidance stayed visible, all four times lined up and the list cleared GOAL. GAME OVER led to 4:3 Results. |
| ST02 | Single Play → Training → Suzuka Short |  |  |  |  |  |
| ST03 | Single Play → Training → Monza |  |  |  |  |  |
| ST04 | Single Play → Training → Sugo |  |  |  |  |  |
| ST05 | Single Play → Training → Suzuka |  |  |  |  |  |
| ST06 | Single Play → Training → Long Beach |  |  |  |  |  |
| ST07 | Single Play → Training → Atlanta |  |  |  |  |  |
| ST08 | Single Play → Training → Nürburgring |  |  |  |  |  |
| ST09 | Single Play → Training → Laguna Seca |  |  |  |  |  |
| ST10 | Single Play → Training → Sepang |  |  |  |  |  |
| ST11 | Single Play → Training → Fiorano |  |  |  |  |  |

## Championship

Select the level once for the series. **Start Race** needs a finish,
correct points and progression to the next round or final standings.
For **Test Run**, complete a timed lap, choose **Quit** and start that
round's race. **Retire** forfeits the round.

The [scoring run](../tests/flycast/check_series.py) drove
into round two on `79eea820`. The [retirement run](../tests/flycast/championship_edges.py)
on `b7bf1380` loaded all six circuits and scored zero. Keep those results separate.

| ID | Route | Novice start | Novice end | Inter. start | Inter. end | Evidence |
| --- | --- | --- | --- | --- | --- | --- |
| CR01 | R1 Motegi → Start Race | ✓ | ✓ | ✓ |  | `championship` · third, 10 points. `intermediate` · retired |
| CR02 | R2 Suzuka Short → Start Race | ✓ |  | ✓ |  | 1:16.744 into round two. `intermediate` · start only |
| CR03 | R3 Monza → Start Race | ✓ |  |  |  | `final` · retired |
| CR04 | R4 Sugo → Start Race | ✓ |  |  |  | `final` · retired |
| CR05 | R5 Suzuka → Start Race | ✓ |  |  |  | `final` · retired |
| CR06 | R6 Long Beach → Start Race | ✓ |  |  |  | `final` · retired |
| CT01 | R1 Motegi → Test Run | ✓ |  |  |  | `testrun` · 4:3 rolling start. Quit checked separately in C04 |
| CT02 | R2 Suzuka Short → Test Run |  |  |  |  |  |
| CT03 | R3 Monza → Test Run |  |  |  |  |  |
| CT04 | R4 Sugo → Test Run |  |  |  |  |  |
| CT05 | R5 Suzuka → Test Run |  |  |  |  |  |
| CT06 | R6 Long Beach → Test Run |  |  |  |  |  |

### Championship branches

| ID | Action and expected result | Tested | Evidence or next check |
| --- | --- | --- | --- |
| C01 | Start a new series and reach the Motegi grid | ✓ | `3b790197` · [`grid`](../tests/flycast/check_series.py) · 3,690 frames |
| C02 | Pick Intermediate and paddle shift, retire and start Suzuka Short | ✓ | `b7bf1380` · [`intermediate`](../tests/flycast/championship_edges.py) · no completed lap |
| C03 | Test Run → Retire → standings → Exit → opening logo | ✓ | `b7bf1380` · [`testretire`](../tests/flycast/championship_edges.py) |
| C04 | Test Run → Quit → Start Race on the same course | ✓ | `b7bf1380` · [`testquit`](../tests/flycast/championship_edges.py) · Motegi |
| C05 | Repeat Test Run after a setup change and keep it for Start Race |  | Compare a visible number or colour |
| C06 | Start Race → Retire → Exit → title → opening logos | ✓ | `b7bf1380` · [`retire`](../tests/flycast/championship_edges.py) · Motegi |
| C07 | Retire all six times, advance, enter name at zero points and reach the demo | ✓ | `b7bf1380` · [`final`](../tests/flycast/championship_edges.py) · 17,430 frames |
| C08 | Finish a race, watch Digest Replay, skip a second viewing and advance |  | Points stay unchanged |
| C09 | Show cumulative standings after a finish and a retirement |  | Check individual scores and totals |
| C10 | Finish all six outside the top three overall |  | Check final replay, ranking and exit |
| C11 | Finish second or third overall |  | Check final ranking, name entry and U07 |
| C12 | Win the series without winning every round |  | Check ending and points record |
| C13 | Win all six rounds |  | Check ending and U08 |
| C14 | Tie on points at the end of the series |  | Record the displayed order and award |
| C15 | Exit a series early, then enter a new one |  | Round one with no carried points |
| C16 | Pause twice during a race, toggle BGM, resume and recheck the clock | ✓ | `7cdc1a7e` · [`pause`](../tests/flycast/check_series.py) · menu and clock only |
| C17 | Check BGM after Next Race and after leaving Championship |  | Listen and compare with the displayed setting |
| C18 | Pause on the countdown, resume through the start |  | Check lights, timer and controls |

### Setup by round

Open **Car Setting** before the race. Save a distinct preset, reload it
and check that the car on the grid matches. Check each step separately.

| ID | Round | Open editor | Save | Load | Grid | Evidence |
| --- | --- | --- | --- | --- | --- | --- |
| CS01 | 1 · Motegi | ✓ | ✓ | ✓ |  | K10 and K11 |
| CS02 | 2 · Suzuka Short | ✓ | ✓ |  |  | K15 and Q11 |
| CS03 | 3 · Monza |  |  |  |  |  |
| CS04 | 4 · Sugo |  |  |  |  |  |
| CS05 | 5 · Suzuka |  |  |  |  |  |
| CS06 | 6 · Long Beach |  |  |  |  |  |

## Course unlocks

Use a fresh test driver for each award. Check the announcement on exit.
Then select the new track in Single Play, save progress, restart and
check availability again. Record each step independently. Rows U01–U08
track the announcement only. The [Dreamcast FAQ](https://www.cheatcodes.com/guide/faq-f355-challenge-passione-rossa-dreamcast-14927/)
describes these triggers, distance thresholds and mode restrictions. Treat
them as expectations to verify on the USA port.

| ID | Result to check | Tested | Evidence or next check |
| --- | --- | --- | --- |
| U01 | Arcade podium at Motegi → Atlanta | ✓ | `9c5f5534` · Motegi reference · frame 19,800 |
| U02 | Arcade podium at Suzuka Short → Atlanta |  | AR02 ended at the save question |
| U03 | Arcade podium at Monza → Nürburgring |  | AR03 |
| U04 | Arcade podium at Sugo → Nürburgring |  | AR04 |
| U05 | Arcade podium at Suzuka → Laguna Seca |  | AR05 |
| U06 | Arcade podium at Long Beach → Laguna Seca |  | AR06 |
| U07 | Championship podium → Sepang |  | C11 or C12 |
| U08 | Six Championship wins → Fiorano |  | C13 |
| U09 | Re-earn a track, then earn several together |  | Check for duplicate or missing announcements |
| U10 | Select Fiorano and inspect mode choices and Records |  | Expect Training and Driving only, Free records |
| U11 | After unlocking, recheck Arcade course list | ✓ | `9c5f5534` · Motegi reference · still six after Atlanta at frame 22,400 |
| U12 | Single Play → Random with a new driver |  | Play the chosen course and verify it was available |
| U13 | Single Play → Random with all tracks available |  | Check mode choices agree with chosen course |
| U14 | Options → hold X + Y → Password, cancel or enter an invalid value |  | No new course, normal exit |
| U15 | Finish fourth on a fresh Arcade profile |  | Check no podium award |

Use separate drivers for distance and password checks. Cross each threshold from
below, finish the event and check which tracks appear. Enter each
[course password](https://www.cheatcc.com/articles/cheatcc-f355-challenge-passione-rossa-cheats-codes-guides-walkthroughs-and-cheat-codes-dreamcast-dc/)
with the original case. Tick **Save and reload** once the unlock survives a
clean restart and remains private to that driver.

| ID | Course | Distance target | Distance | Password | Save and reload | Evidence |
| --- | --- | --- | --- | --- | --- | --- |
| U16 | Atlanta | 500 km |  |  |  |  |
| U17 | Nürburgring | 600 km |  |  |  |  |
| U18 | Laguna Seca | 700 km |  |  |  |  |
| U19 | Sepang | 800 km |  |  |  |  |
| U20 | Fiorano | 1,000 km |  |  |  |  |

## Race events

Use a named route above and note its ID when marking a branch. Repeat on
a different circuit if the behaviour depends on its layout. These checks
are independent of the route's finish status.

| ID | Action and expected result | Tested | Evidence or next check |
| --- | --- | --- | --- |
| E01 | Arcade Race → beat a checkpoint and gain time |  | Compare clock just before and after the extension |
| E02 | Arcade Race → time out before the finish |  | Check Game Over without a continue |
| E03 | Arcade Training → time out | ✓ | 31 Dec 2026 · `6f99ab32` · Motegi at 32:9. The clock expired on lap one. GAME OVER stayed at 2560 × 720 without a Continue prompt. The save prompt returned to 960 × 720. |
| E04 | Arcade Driving → Start during Continue |  | 31 Dec 2026 · `6f99ab32` · Motegi at 32:9. Start restored 99 seconds and kept 2560 × 720 through the countdown and return to driving. Still to check the next checkpoint. |
| E05 | Arcade Driving → let Continue expire |  | 31 Dec 2026 · `6f99ab32` · Motegi before completing a lap. [Continue text and countdown](../tests/flycast/aspect_test.cpp) matched the 4:3 layout at 16:9 and 32:9. Both held their width through GAME OVER and returned to 4:3 at the save prompt. Still to check after a completed lap. |
| E06 | Finish first in Arcade Race |  | Check win, ranking, credits and prompts |
| E07 | Finish off the podium in Arcade Race |  | Check replay and ranking behaviour |
| E08 | Arcade Race → let credits finish without input | ✓ | `b8923836` · [AR02](../tests/flycast/check_suzuka.py) · prompt by frame 20,400 |
| E09 | Arcade Race → advance credits with A and Start | ✓ | `b8923836` · [AR02](../tests/flycast/check_suzuka.py) · prompt by frame 18,700 |
| E10 | Arcade → decline driving-data save, enter initials and start again | ✓ | `9c5f5534` · [AR01](../tests/flycast/check_saves.py) · AAA, unchanged cards |
| E11 | Arcade → accept driving-data save and reload it |  | Verify the correct course and best lap |
| E12 | Arcade → open card selection then back out |  | Check exit and unchanged cards |
| E13 | Single Play Race → Retry after a finish | ✓ | `79eea820` · [SR01](../tests/flycast/check_series.py) · back to grid |
| E14 | Single Play Race → Digest Replay, let it end, replay and skip |  | Return to unchanged results both times |
| E15 | Single Play → Course Change → start a different mode and track |  | No stale lap, map or ghost |
| E16 | Single Play → Car Setting from results → Retry |  | Check changed car on restart |
| E17 | Single Play → Exit from results → title → re-enter |  | Check normal navigation |
| E18 | Single Play Training → end session, retry and save a lap |  | Check guidance and Free record |
| E19 | Single Play Driving → Quit before completing a lap | ✓ | 31 Dec 2026 · `6f99ab32` · Motegi at 32:9. Pause → Quit kept 2560 × 720 until Results. The 4:3 menu showed blank times, Save Driving Data available and Digest Replay disabled. |
| E20 | Single Play Driving → Quit after several laps → save |  | Check fastest valid lap |
| E21 | Set a time outside the ranking table |  | No replacement of a faster entry |
| E22 | Set a record, edit initials, confirm and beat it again |  | Check ordering and retained initials |
| E23 | Hit a wall, trigger Reverse and keep driving | ✓ | `79eea820` · [`offcourse`](../tests/flycast/check_series.py) · Motegi, beyond frame 7,823 |
| E24 | Spin, rejoin and pass the next timing line |  | Check warning clears and lap counts once |
| E25 | Pass, be passed and collide in traffic |  | Compare position, radar, mirror and results |
| E26 | Enter and leave the pits where available |  | Check speed, pit animation, controls and timing |
| E27 | Toggle SC, TC, ABS and IBS separately in Novice |  | Check each lamp and effect, then all off |
| E28 | Shift up and down in Intermediate |  | Check gear limits, available assists and IBS restriction |
| E29 | Training with IBS on, then off |  | Compare speed advice, line, brake and voice cues |

### Pause menu

Log the available actions in each mode. Check that pause freezes the clock,
BGM toggles, Resume restores input and each exit goes to the right screen.
Try each exit separately. Mark **N/A** only after confirming that an
action is unavailable in that mode.

| ID | Session | Resume | BGM display | Retry | Retire | Quit | Evidence |
| --- | --- | --- | --- | --- | --- | --- | --- |
| P01 | Arcade Race |  |  |  |  |  |  |
| P02 | Arcade Driving |  |  |  |  |  |  |
| P03 | Arcade Training |  |  |  |  |  |  |
| P04 | Single Play Race |  |  |  |  |  |  |
| P05 | Single Play Driving |  |  |  |  |  |  |
| P06 | Single Play Training |  |  |  |  |  |  |
| P07 | Championship Race | ✓ | ✓ |  | ✓ |  | C16, C06 |
| P08 | Championship Test Run |  |  |  | ✓ | ✓ | C03, C04 |

## Menus and options

The [Dreamcast manual](https://manuals.plus/m/9a3563866a85a6395767d24bf9f9cfc1632a977528c41df0525bf6358421e2a4)
describes the game rules and menu actions. The [local menu](../tests/flycast/check_series.py)
has eight selectable entries. This plan covers one player on port A.
Online services, split-screen and cable play are outside the current port's scope.

| ID | Scenario and expected result | Tested | Evidence or notes |
| --- | --- | --- | --- |
| M01 | Watch the logos to reach Press Start, or press once after the driver loads to open the main menu | ✓ | `29d9fa34` · [`run_quick.py --startup`](../tests/flycast/run_quick.py) · An early tap was ignored. Simulated presses at the load confirmation, SEGA and Ferrari opened Arcade. Down moved to Championship. With no input, the title appeared and all 2,040 frames replayed correctly. |
| M01a | Enable **Play intro**, watch the opening movie and check the logo shortcut in both modes | ✓ | `7adece3a` · [`run_quick.py --intro` and `--startup`](../tests/flycast/run_quick.py) · Control passed to the movie at frame 1683 with no automatic Start. A launcher session replayed all 2,563 frames with both cards unchanged. |
| M02 | Leave the title idle until the demo shows the Start prompt | ✓ | `46370232` · [`idle`](../tests/flycast/check_modes.py) |
| M03 | Interrupt the demo with Start and enter the main menu | ✓ | `7adece3a` · `--intro` · Start during the race demo opened Arcade. Down moved to Championship. |
| M04 | Let the demo return to the title and start a second cycle | ✓ | `7adece3a` · `--intro` · Resumed from frame 5800, checked the flyby, assists and 4:3 closing title, then the logos and opening movie again. |
| M05 | Navigate all eight rows both ways and wrap at each end | ✓ | `3b790197` · [`menu`](../tests/flycast/check_series.py) · 18 screens |
| M06 | Skip disabled Network Race, Home Page and Versus Play | ✓ | `3b790197` · One-controller menu |
| M07 | Enter each selectable main menu item | ✓ | Local menu sweep |
| M08 | Preview all six initial courses and all three modes | ✓ | Local menu sweep |
| M09 | Back out of Arcade at course, level and mode selection, then reselect |  |  |
| M10 | Back out of Single Play at each selection and at the Start screen |  |  |
| M11 | Back out of Championship before starting round one |  |  |
| M12 | Return to the title with A+B+X+Y+Start during a race, then start again |  |  |
| M13 | Switch Arcade → Single Play → Championship without restarting |  | Check car, assists and lap times each time |

### Options

| ID | Scenario and expected result | Tested | Evidence or notes |
| --- | --- | --- | --- |
| O01 | Game Settings → Ghost Car off to on → exit to main menu | ✓ | `3b790197` · [`options`](../tests/flycast/check_series.py) |
| O02 | Reopen Game Settings in the same session | ✓ | `690adfee` |
| O03 | Set Steering to each limit and compare response on track | ✓ | 28 Dec 2026 · `35908c1c` · [Scripted comparison](wheel-support.md#what-changed-on-track). Pad response changed. Wheel commands matched at both limits. |
| O04 | Change the starting assists and cursor, then check the cockpit |  |  |
| O05 | Time Difficulty → Easy, Normal, Hard and Hardest on the same Arcade route |  | Record starting time and extension for each |
| O06 | Magic Weather → Fine and Random, repeat a race and inspect sky and lighting |  |  |
| O07 | Cycle Handicap settings, back out and reopen |  | Menu only |
| O08 | Change Driver Name and Country, save to A1 and restart | ✓ | `4831cc2d` · [Identity check](../tests/flycast/run_driver.py) · CA to MX |
| O09 | Edit a maximum-length name, delete characters, cancel and reopen |  |  |
| O10 | Save changed options, restart, verify and restore defaults |  |  |
| O11 | Device Settings → Type A to B, confirm and leave | ✓ | `3b790197` · [`devices`](../tests/flycast/check_series.py) |
| O12 | Drive with each controller preset and confirm its actions |  |  |
| O13 | Assign a custom layout including a direct assist button, reload and use it |  |  |
| O14 | Analog Calibration → visit stick and both trigger rows, then exit | ✓ | `3b790197` · [`devices`](../tests/flycast/check_series.py) · scripted input |
| O15 | Calibrate a physical pad at neutral and extremes, drive and reset |  |  |
| O16 | Sound & Screen → change sound settings, adjust screen to (1, 1), exit | ✓ | `3b790197` · [`devices`](../tests/flycast/check_series.py) · menu only |
| O17 | Compare stereo and mono, BGM volume limits, BGM Test and Default by ear |  |  |
| O18 | Check Wide is grey and skipped in both directions with launcher widescreen | ✓ | `3b790197` · [`devices`](../tests/flycast/check_series.py) |
| O19 | At 4:3 switch in-game Wide on and back off | ✓ | `3b790197` · Menu sweep |
| O20 | Adjust screen to each edge, restore centre and confirm on track |  |  |

### Longer races

For each available lap setting, start **Single Play → Race**, check the
lap counter, finish the full distance and review the results. The
[Single Play table](#single-play) tracks the default distance. Record
the level and actual lap count here.

In Arcade and Single Play, the live HUD shows up to **four completed
laps and the current lap**, plus a separate TOTAL. On lap six, expect
rows 2–6. On lap ten, expect 6–10 with space for two digits. The USA
game starts at index `max(0, completed - 4)` at `0x0c06125c`, loops
through the completed laps up to `0x0c061474`, then draws the current
row at `0x0c0615e2`.

Race looks up the circuit and lap setting in the table at `0x0c14fe44`
(`0x0c04858a`). Driving sets the lap target to `-1` at `0x0c02efe4`.
Arcade Driving still has a countdown.

| ID | Circuit | Grand Prix | Endurance | Evidence |
| --- | --- | --- | --- | --- |
| L01 | Motegi |  |  | 31 Dec 2026 · `75a9631b` · Novice starts only at 32:9. Grand Prix showed 1/28 and Endurance showed 1/56. Full distances and results remain unchecked. |
| L02 | Suzuka Short |  |  |  |
| L03 | Monza |  |  |  |
| L04 | Sugo |  |  |  |
| L05 | Suzuka |  |  |  |
| L06 | Long Beach |  |  |  |
| L07 | Atlanta |  |  |  |
| L08 | Nürburgring |  |  |  |
| L09 | Laguna Seca |  |  |  |
| L10 | Sepang |  |  |  |

## Car settings

Check the main editor and the separate Car Setting screens in Single
Play and Championship. Use disposable setups. After saving, exit normally
and [load the setup explicitly](playing.md#saving).

| ID | Scenario and expected result | Tested | Evidence or notes |
| --- | --- | --- | --- |
| K01 | Main menu → edit setup name and restore defaults | ✓ | Local menu sweep |
| K02 | Check car number limits (1 and 99) and all eight colours | ✓ | USA setup checks · bounds and swatches |
| K03 | Main menu → save, overwrite, delete, check empty slots and reload car 3 | ✓ | Local menu sweep |
| K04 | Save two differently named setups and overwrite only one | ✓ | Setup save and overwrite check |
| K05 | Load a setup from a full 16-entry card | ✓ | USA setup checks · prepared card |
| K06 | Try to add a 17th setup, cancel replacement and check all existing entries |  |  |
| K07 | Save a setup on A2, load it from a fresh process and delete it |  | Check A1 unchanged |
| K08 | Single Play → change the car before Start and inspect it in the race |  |  |
| K09 | Single Play → load an existing preset, race and retry with it |  |  |
| K10 | Championship → save car 2 to A1, exit, restart and load it | ✓ | `b7bf1380` · [`setup` full](../tests/flycast/check_series.py) |
| K11 | Championship → change number, colour and front ride height, save and reload | ✓ | [`7944b495`](../tests/flycast/check_series.py) |
| K12 | Championship → cancel save, restore Default and Delete on empty card | ✓ | `b7bf1380` · [`default`](../tests/flycast/championship_edges.py) |
| K13 | Championship → overwrite car 2 with car 3 in the same slot | ✓ | `b7bf1380` · [`overwrite`](../tests/flycast/championship_edges.py) |
| K14 | Championship → save, delete and check original settings restored | ✓ | `b7bf1380` · [`delete`](../tests/flycast/championship_edges.py) |
| K15 | Retire once, save a setup before loading round two | ✓ | `b7bf1380` · [`round2save`](../tests/flycast/championship_edges.py) |
| K16 | Load a main-menu setup in Championship and use it for two races |  | Check visible car and retained values |
| K17 | Cancel Load, Delete and exit confirmation after editing a setup |  | Check in-memory changes and card contents |
| K18 | Save Game after changing car appearance without saving a preset | ✓ | White car 99 · restart at red car 1 |

For each adjustment below, set a low and high value, confirm it survives
a save and load, then drive with it. Vary the front and rear separately
where available.

| ID | Adjustment | Front | Rear | Evidence |
| --- | --- | --- | --- | --- |
| K19 | Ride height |  |  |  |
| K20 | Spring |  |  |  |
| K21 | Stabilizer |  |  |  |
| K22 | Camber |  |  |  |
| K23 | Toe |  |  |  |
| K24 | LSD lock rate | N/A |  |  |
| K25 | Wing | N/A |  |  |

## Saves and Driving Data

**Save Game** stores progress. **Car Setting → Save** stores a preset.
**Save Driving Data** stores a lap. Check the selected driver, card and
record after a clean exit and restart. Use a throwaway profile for
overwrite, deletion and damage tests.

| ID | Scenario and expected result | Tested | Evidence or notes |
| --- | --- | --- | --- |
| S01 | Set a Motegi best time, start another race without saving and see it in memory | ✓ | [AR01](../tests/flycast/check_saves.py) · cards unchanged |
| S02 | Save Game → A1 → Yes → restart, recover the new best time | ✓ | [Restart check](../tests/flycast/check_save_progress.py) · AAA 2:49.045 |
| S03 | Save Game → A2, restart and Load Game from A2 | ✓ | `3b790197` · Menu sweep |
| S04 | Change a setting, manually Load Game → A1 and verify it reverts |  |  |
| S05 | Save different progress to A1 and A2 and load each in turn |  | Check startup choice separately |
| S06 | Cancel Save Game and Load Game at card and confirmation screens |  | No writes or lost changes |
| S07 | Attempt Load Game with no valid progress on the selected card |  | Check message and return |
| S08 | Save over an existing game, restart and check previous backup |  |  |
| S09 | Run out of card space during a new lap save |  | Existing laps survive, retry on other card |
| S10 | Decline overwriting a lap, reload and verify the original |  |  |
| S11 | Overwrite a lap, reload and verify only that course changed |  |  |
| S12 | Save two different laps of the same course on A1 and A2 |  | Compare in D13 |
| S13 | Save laps for two courses on the same card, then reload both |  |  |
| S14 | Save race progress after a setup and a lap, then recover all three |  |  |

### By course

Check **Records** opens on the selected circuit. For **Save**, write a
best lap from Single Play. **Load** it into Data Area 1 after a restart.
Check the graph in **Analysis** and watch the saved lap in **Replay**.
Turn Ghost Car on and check the saved **Ghost** in Driving. Tick each
column separately.

| ID | Course | Records | Save | Load | Analysis | Replay | Ghost | Evidence |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| D01 | Motegi | ✓ | ✓ | ✓ | ✓ | ✓ |  | [Records](../tests/flycast/check_series.py) · [A1 lap](../tests/flycast/run_lap.py) · 39.081 s |
| D02 | Suzuka Short | ✓ |  |  |  |  |  | [`data`](../tests/flycast/check_series.py) · clean cards |
| D03 | Monza |  |  |  |  |  |  |  |
| D04 | Sugo |  |  |  |  |  |  |  |
| D05 | Suzuka |  |  |  |  |  |  |  |
| D06 | Long Beach |  |  |  |  |  |  |  |
| D07 | Atlanta |  |  |  |  |  |  |  |
| D08 | Nürburgring |  |  |  |  |  |  |  |
| D09 | Laguna Seca |  |  |  |  |  |  |  |
| D10 | Sepang |  |  |  |  |  |  |  |
| D11 | Fiorano |  |  |  |  |  |  |  |

### Comparison and replay

| ID | Scenario and expected result | Tested | Evidence or notes |
| --- | --- | --- | --- |
| D12 | Load the same Motegi lap into both areas and open Analysis and Replay | ✓ | `3b790197` · Menu sweep |
| D13 | Load two distinct laps of the same track, compare graphs and replay both |  | Check both cars and swap which is followed |
| D14 | Try two different circuits in the data areas |  | Check mismatch handling and recovery |
| D15 | Load from empty A1, dismiss the message and leave | ✓ | `677ef2c1` · Driving Data |
| D16 | Load into Area 2 first, then replace each area and cancel a load |  | Check available actions after each step |
| D17 | Move graph marker, change camera, pause, resume and back out | ✓ | `3b790197` · [A1 Motegi](../tests/flycast/run_lap.py) · no card writes |
| D18 | Let a complete lap replay return to Driving Data automatically | ✓ | A1 Motegi |
| D19 | Try all four replay views and seek forward and back near both ends |  |  |
| D20 | Cycle Records through levels, Race, Free and Championship |  | Check saved times and points after restart |
| D21 | Enable Ghost Car without a saved lap, then disable it and repeat |  | Check default ghost and clean solo view |
| D22 | Enable Ghost Car for a Championship Test Run |  | Check correct circuit and behaviour on Quit |

## Windows and launcher

### First run and profiles

| ID | Scenario and expected result | Tested | Evidence or notes |
| --- | --- | --- | --- |
| W01 | Choose a USA CHD, install, Play now and close normally | ✓ | `be88b3a6` · [Windows picker](../tests/flycast/run_media.py) · startup only |
| W02 | Drag and drop a USA image, change the selection and install |  |  |
| W03 | Reject a wrong-region image, cancel a valid import and retry successfully | ✓ | [`a0e78101`](../tests/flycast/run_media.py) |
| W04 | Import GDI with raw and cooked tracks | ✓ | `a0e78101` · [Media checks](../tests/flycast/run_media.py) · converted fixtures |
| W05 | Import split and shared CUE/BIN tracks | ✓ | `a0e78101` · [Media checks](../tests/flycast/run_media.py) · converted fixtures |
| W06 | Import a high-density ISO | ✓ | `a0e78101` · [Media checks](../tests/flycast/run_media.py) · converted fixture |
| W07 | Import an independent, compatible CDI dump |  | Earlier coverage used synthetic CDI tables |
| W08 | Reject missing tracks and changed media without leaving a partial install | ✓ | `a0e78101` · [Media checks](../tests/flycast/run_media.py) |
| W09 | Try installation with insufficient space, then retry after freeing space |  |  |
| W10 | Verify installed files, detect a missing file in a copy and recover |  |  |
| W11 | Check another disc image without replacing installed files or saves |  |  |
| W12 | Quick setup → Escape, then Save changes and check the next launch | ✓ | `a0e78101` · [First-run check](../tests/flycast/run_media.py) |
| W13 | Skip driver creation | ✓ | First-run profile check |
| W14 | Create a driver, Play now and reopen with that driver selected | ✓ | First-run profile check |
| W15 | Try a duplicate name and switch between existing drivers | ✓ | First-run profile check |
| W16 | Check empty, invalid, 1-, 12- and 13-character names and all country choices |  |  |
| W17 | Rename a driver in-game, then confirm the launcher keeps the original file |  |  |
| W18 | Give two drivers different records, setups and F11 slots, switch and check isolation |  |  |
| W19 | Move an installed copy to a writable path with spaces and non-ASCII characters |  | Play without the original image |
| W20 | Skip launcher, hold Shift to reopen, then try `--launcher` and `--play` |  | Check one-off overrides leave the preference intact |

### Controls, picture and sound

| ID | Scenario and expected result | Tested | Evidence or notes |
| --- | --- | --- | --- |
| W21 | Navigate launcher and settings with mouse, keyboard and pad separately |  |  |
| W22 | Edit all four settings sections, Cancel, then repeat with Save changes |  | Reopen and compare each setting |
| W23 | Remap a key, swap a conflict, cancel a binding, reset and drive |  |  |
| W24 | Steer and operate pedals from the keyboard, press both steering keys |  | Check return to centre |
| W25 | Choose Automatic and a numbered XInput slot, drive with each |  | Include an empty slot and keyboard fallback |
| W26 | Try Test buttons, swap stick, triggers and face buttons, then drive |  | Compare physical input with mapped meters |
| W27 | Adjust sensitivity and dead zones through limits, check full travel and reset |  | Physical pad needed |
| W28 | Disconnect and reconnect during a race and at the launcher |  | Check keyboard takeover and no stuck inputs |
| W29 | Lose focus with a pedal held, release it and return to play |  |  |
| W30 | Compare the same Motegi drive in 4:3, 16:9 and 32:9 | ✓ | `064f7bf8` · [Camera checks](../tests/flycast/run_camera.py) |
| W31 | Check 32:9 at 960p and 1440p with screen limit off and on | ✓ | [Render targets](../tests/flycast/run_camera.py) · 1080p desktop |
| W32 | Pause a 32:9 Championship race twice, resume, retire to a 4:3 menu | ✓ | `e4b69fc0` · Motegi |
| W33 | Check map and HUD on the five other initial circuits at 16:9 and 32:9 | ✓ | `91f91143` · Partial Arcade drives |
| W34 | Check a physical 5120 × 1440 screen in fullscreen and windowed modes |  | [Fullscreen on the DD1 rig](wheel-support.md#long-beach-cpu-retest). Windowed still open. |
| W35 | Resize, switch monitors and toggle Alt+Enter mid-race and while paused |  | Check aspect, HUD and focus |
| W36 | Compare VSync on and off, toggle F and check pacing through a whole race |  | [Long Beach CPU retest](wheel-support.md#long-beach-cpu-retest) · 5120 × 1440 fullscreen with VSync. The retest averaged 59.943 scanouts/s over 182 seconds. VSync off and F still open. |
| W37 | Compare muted, low and full launcher volume in menus and on track |  |  |
| W38 | Listen through a race, pause, replay and return to menu |  | Check engine, collisions, announcer, music and dropouts |
| W39 | Pause with Esc or F10, choose Exit to desktop, reopen with saved settings and close the window | ✓ | 30 Dec 2026 · `3e2f11af` · [Windows test](../tests/flycast/standalone_start.cpp) · Both keys resumed after discarding edits. Exit closed without a prompt. Saved settings survived relaunch and window close. Keyboard exit and Alt+F4 also passed. |
| W40 | Press F9 to save the full game frame, hold it, then press twice quickly | ✓ | 28 Dec 2026 · `909b6a3f` · Three 1280 × 960 PNGs from a 960 × 720 window at the title screen. Recovered after a file blocked the folder. |
| W41 | Start windowed at 32:9, save 16:9 with F10 and switch views during a race | ✓ | 30 Dec 2026 · `6c308e83` · [Window checks](../tests/flycast/standalone_start.cpp) and a Motegi resume on a 1920 × 1080 desktop. The client and DX11 both changed from 1856 × 522 to 1280 × 720. Mid-race 4:3, 32:9 and 16:9 matched their render targets. Alt+Enter restored the selected view. Cancel and resolution-only edits preserved the window. |
| W42 | Use [RecompLauncher](recomplauncher.md) for Easy Setup, Play, settings, saves and Big Picture | ✓ | 31 Dec 2026 · `c96f27ba` · Desktop and Big Picture reached the game. Settings transferred both ways. A clean extraction on the same PC restored two disposable drivers and both cards per driver byte for byte. A simulated conflict prompted for a choice. Gamepad samples were synthetic. |
| W43 | Run the registered EXE directly, then check a separate standalone installation with an incomplete import | ✓ | 31 Dec 2026 · `18f7b8f2` · With no arguments or launcher variables, the game skipped setup, used the same 1280 × 720 window and loaded both PIT cards byte for byte. All 484 files outside the cache matched after exit. The [package test](../tests/flycast/run_recomplauncher.py) also verified explicit path priority and fallback beside the EXE. |
| W44 | Cancel and confirm permanent driver deletion, reuse the name and check the next launch | ✓ | 31 Dec 2026 · `77fa62b2` · [Launcher test](../tests/flycast/standalone_start.cpp) covered active and inactive drivers. [File checks](../tests/flycast/settings_test.cpp) covered both quick slots, previous saves and locked files. A disposable managed installation switched from PIT to Default, reopened directly and had an empty saves folder after deleting the last driver. Cloud sync was not exercised. |
| W45 | Finish Motegi at 32:9 in Single Play Race and Arcade Race | ✓ | 31 Dec 2026 · `758a240d` · [Camera checks](../tests/flycast/run_camera.py) with `--finish single` (SR01) and `--finish` (AR01). Both held 2560 × 720 through GOAL and GAME OVER, including Arcade credits. Lap times cleared GOAL. Name entry and menus returned to 960 × 720. |
| W46 | Keep 32:9 through both Training finishes and Single Play Driving exits at Motegi | ✓ | 31 Dec 2026 · `6f99ab32` · Five strict native runs. AT01 and ST01 held 2560 × 720 through GOAL and GAME OVER. E03, E19 and SD01 also held 32:9 until their menus. Every run switched directly to 960 × 720 at the first menu. |
| W47 | Keep all four Training lap times together and clear of GOAL at 32:9 | ✓ | 31 Dec 2026 · `75a9631b` · [HUD tests](../tests/flycast/aspect_test.cpp) and Motegi replays of AT01 and ST01. Across 14 paired screenshots only the timing panel changed. All five SD01 and 14 SR01 comparison images matched their references. |
| W48 | Keep the [five Driving times](#longer-races) aligned as the list scrolls at 32:9 | ✓ | 31 Dec 2026 · `75a9631b` · At Motegi, AD01 and SD01 kept laps 1–5 together under TOTAL at 2560 × 720. SD01 scrolled to 2–6, then 6–10. All five times shifted together to accommodate the second digit. |

### Wheel and pedals

[Scripted results](wheel-support.md#phase-1-findings) are separate from these physical checks. Record the base,
rim, pedal connection, rotation, assist settings and build for each pass.
Run the input checks with game forces off. Use the [motor test precautions](wheel-support.md#before-enabling-motors)
for supervised feedback tests only.

**First playable build `19282127` · 28 Dec 2026.** The
[precision mode](wheel-support.md#first-playable-build) passed the
widescreen `fine`, `sweep` and `shift` runs. The original wheel and pad
control runs matched their Phase 1 input, steering and CPU traces.
These five strict runs used no game-instruction interpreter. The rig
install passed file and system checks. The [first Motegi drive](wheel-support.md#first-motegi-drive)
established a DD1 baseline with Precision and SEN 540°. The checks below
remain open until all their steps have been verified.

**DD1 capability check `6404c5d6` · 28 Dec 2026.** The read-only
[DirectInput check](wheel-support.md#directinput-force-feedback) found
the steering actuator on X (offset 0), constant force with duration,
static and dynamic parameter masks `0x3ed`, and auto-centre enabled.
Gain was zero. The game exited after 1,442 scanouts, before live player
input. No effects were created. See the private capture
`wheel-rig/dd1-preflight-20261228-203758/`. WH09 and WH10 remain open.

**DD1 stationary test `f95644d4` · 28 Dec 2026.** Five attempts at
ticks 5106, 5293, 5553, 5632 and 5661 opened the effect at zero. Each
disarmed three ticks later with zero force writes. The car stayed at
0 km/h, steering was −213, both pedals read zero and player control
was valid throughout those intervals. See the private capture
`wheel-rig/dd1-minimum-20261228-205013/`. The first build did not log
setup duration or F6. Simulating the three-tick gap during setup
reproduced the stop. With the corrected controller each 90-frame
window passed a simulated hold, trigger and stop at nominal 60 Hz.

**DD1 stationary retest `add7e7df` · 28 Dec 2026.** Setup took 48 ms
at tick 2905. The game armed at 2908 and accepted one of four F6
keypresses. It sent one −20/10,000 constant-force request for 40 ms.
The driver reported playing, then stopped at the 46 ms observation.
Output locked off at tick 3168. From ticks 2800 through 3235 the game
reported −188 steering and 0 km/h. The driver at the rig felt nothing.
This confirms software playback reporting and lockout only. Physical
strength, direction and stop behaviour remain open under WH09. See
`wheel-rig/dd1-minimum-20261228-205902/`.

**DD1 2% attempt `4d99ff70` · 28 Dec 2026.** The gain read succeeded
at 10,000. State 2 meant STOPPED with both optional actuator flags
absent. The old positive-flag check blocked setup at tick 2853 after
48 ms. Zero writes. See `wheel-rig/dd1-step-20261228-211111/`.
Use the [standalone DD1 test](../tools/input/README.md#standalone-dd1-test)
for the next hardware check. Game-specific interlocks still need WH09.

**DD1 standalone v1 `e988b6c3` · 28 Dec 2026.** The driver at the rig
felt a gentle movement. Both checks returned gain 10,000 and state 2.
One −200/10,000 request for 40 ms played. The tester observed playback
end at 43 ms. All 41 pre-trigger X samples were 32,771. X first increased
at 25 ms and was +20 counts relative to baseline at 43 ms (right).
No samples between 43 and 94 ms during device release. X crossed back
through baseline at 107 ms and reached −46 counts at 155 ms. This is
steering displacement, not measured motor torque. Verify initial motion
with the opposite sign before enabling continuous feedback. The private
log and plot are in `wheel-rig/dd1-standalone/`. WH09 remains open.

**DD1 standalone v2 `d9f26e83` · 28 Dec 2026.** The
[standalone tester](../tools/input/README.md#standalone-dd1-test)
supports alternating pulses with fresh arming, adjustable magnitude
and duration, and two overlaid traces. The fake device passed repeated
opposite requests, cooldown, cancellation, focus loss, stop and release
failures, and bounds checks. An offscreen replay of the v1 readings
recovered +4 at 25 ms, the −46 to +20 range and the 51 ms gap.

**DD1 v2 physical session · 28 Dec 2026, 21:34:58.** All four attempts
issued one 40 ms request. The driver reported playback then completion
each time. The largest interval between steering readings was 6 ms.
Values below are changes in raw X counts from each pulse's own baseline.

| Request | Command | First change | Peak in requested direction | End first observed |
| --- | ---: | ---: | ---: | ---: |
| Left 2% | +200 | −5 at 21 ms | −133 at 104 ms | 56 ms |
| Right 2% | −200 | +4 at 23 ms | +62 at 71 ms | 57 ms |
| Right 4% | −400 | +4 at 17 ms | +195 at 86 ms | 53 ms |
| Left 4% | +400 | −5 at 23 ms | −287 at 122 ms | 56 ms |

Initial motion verifies the sign on this DD1. Both right pulses returned
past baseline. The four baselines drifted from 32,742 to 32,630. These
single trials cannot establish directional torque differences. End times
are status observations. WH09 still needs repeated updates and stop tests.
See the private `wheel-rig/dd1-standalone/DD1-test-20261228-213458-924.txt`,
`DD1-four-pulses.png` and `DD1-213458-analysis.json`.

**DD1 standalone v3 `1ae691b6` · Stage 3A · 29 Dec 2026.** The initial
[live test](../tools/input/README.md#live-3a) stopped at sample 38 during
redraws. Rendering now runs separately. An early poll after a late tick
waits for a new reading at least 12 ms after the last sample. The final
three offscreen runs each took 360 samples in six seconds, issued 341
nonzero requests, reversed four times and stopped. Maximum gaps were
19, 23 and 20 ms. The second run deferred one early poll. Freezing the
display stopped simulated output. All 34 native checks passed.

**DD1 physical Stage 3A · 29 Dec 2026, 09:05:51.** Two runs with 1%
centring completed all 360 samples each, first with 0.25% damping and
then without. The driver felt a gentle, smooth pull, could distinguish
the damping and reported no judder or lingering force after expiry.
The tester recorded 291 and 297 nonzero writes, peaks of 105 and 114
units, 14–19 ms intervals and zero final commands. All 720 pre-update
playback observations matched. See the private log under
`wheel-rig/dd1-standalone/DD1-test-20261229-090551-054.txt`. This
confirms timed stops. Physical F8, manual disarm and stall tests remain
open under WH09.

**DD1 driving build `aad544bf` · Stage 3B · 29 Dec 2026.** The
[launcher](../tools/input/README.md#in-game-dd1-drive-stage-3b) uses
gain 5, reversed direction and an initial 2% command limit. All 34 native
checks and machine, graphics and sound checks passed. With a fake
wheel the [driving controller](../src/runtime/input/force_drive.h)
processed the 10,143 active Long Beach ticks, including 48 protected
collision ticks. It made 9,616 writes including zero transitions,
reversed 92 times and finished at zero. At 30 km/h and above the median,
95th percentile and peak were 34, 104 and 175 units respectively. This
replay assumed a 60 Hz clock and live player control. The original run
predates the control witness. Physical in-game feedback remains open.

The five scripted Motegi checks ran with strict native execution and no
game instruction fallback. Input, wheel and virtual force traces matched
the retained v2 references byte for byte. See the private
`recomp/static-v1/virtual-force-t_4biwih/verification.json` for hashes.
Replaying these traces separately through a fake wheel disarmed at pause
frame 4462 and stayed off after resume. The pad-only wall run never
armed. An isolated launcher check verified the DD1 mapping guard,
recording override, gain controls, disarmed limit edits and F8 lockout
without starting a device worker.

**Long Beach DD1 `aad544bf` · 29 Dec 2026, 09:34:49.** The device
armed at gain 7, limit 200, tick 3299. The driver raised gain to 10,
reported little force and had to end the process after Esc hung.
The private `wheel-rig/dd1-drive-20261229-093449/` contains 5,473
consecutive complete controlled samples from tick 3299 through 8771.
The command file was still empty. Neither actual writes nor the point
where shutdown stalled can be recovered from this run. At frames 8598
and 8618 speed fell from 29 to 9 and 12 to 2 km/h with no wall event.

**Revised drive `737bece6`.** All 34 checks passed including a simulated
synchronous driver callback during shutdown. The strict Motegi pause
check matched the retained input, wheel and force CSVs with zero
instruction fallback. A local Esc trial with an unmatched wheel ID
exited in 282 ms and completed the exit log. Replaying the partial lap
at gain/limit pairs 10/4, 15/4, 20/6, 30/8 and 40/10 through a fake
device gave peak commands 272, 400, 531, 776 and 1,000. Each detected
14 road-load changes and two speed losses. Verify cue timing, feel,
in-session logging and Esc with the physical base before closing WH09
or WH10.

**Long Beach DD1 `737bece6` · 29 Dec 2026, 09:55:30.** The rig recorded
7,357 driving ticks (frames 3527–10883), 7,257 successful writes and no
dropped rows. Esc completed. Gain reached 40 and the peak command stayed
at 400. The driver reported no useful feedback. The private evidence is
under `wheel-rig/dd1-drive-20261229-095530/`.

**Full-range drive `e3a1c6d0`.** The same Long Beach physics samples
were replayed through the live mix, normalisation and a simulated device
at 60 Hz. The 0.55 trial reference gave a peak of 5,397 at gain 100.
The three largest loads occurred on consecutive frames, well above
the sustained cornering loads. A fixed 0.30 reference gave the following
absolute commands across all 7,357 driving ticks, including slow sections.
Clipping counts requests exceeding ±10,000 before the rise limit.

| Gain | Median | 95th percentile | Peak | Clipped ticks |
| ---: | ---: | ---: | ---: | ---: |
| 5% | 90 | 347 | 484 | 0 |
| 10% | 180 | 693 | 967 | 0 |
| 20% | 359 | 1,386 | 1,934 | 0 |
| 40% | 719 | 2,772 | 3,869 | 0 |
| 100% | 1,796 | 6,931 | 9,671 | 3 |

That trace contained 37 road cues and no speed-loss cues. The earlier
partial run produced 14 road cues and two speed-loss cues. Both simulated
devices ended at zero. All 34 native tests and the machine, graphics and
sound checks passed. A launcher probe verified the four controls, HUD
state, recording override, zero-gain disarm and F8 lockout. A local
unmatched-device run closed in 235 ms after Esc. Measured shaft torque,
direction under load, cue timing and physical stop behaviour remain open.

**Three-lap Long Beach DD1 run, 29 Dec 2026, 10:29:36.** See private
`wheel-rig/dd1-drive-20261229-102936/`. The rig wrote 13,800 consecutive
driving rows with 13,760 successful commands and no playback mismatches.
At gain 85 (10,504 samples), absolute commands had a median of 2,567,
95th percentile of 5,881 and peak of 8,073. Only three requests clipped.
On straights (≥60 km/h, absolute steering below 1,500) the median was
208 and there were no road cues. With ≥6,500 steering counts at ≥50 km/h
the median was 4,749. The driver liked the last-lap contact response.
At frame 15602 speed fell from 122 to 113 km/h. The tyre term changed
sign and the device command went from +4,594 through zero to −2,550.
Neither the wall kick nor the speed-loss cue fired.

At frame 18212 control ended normally after the flag. There was no
corresponding stop row. The CPU returned after 52 ms on exit. In the
`e3a1c6d0` dump the main thread waited for the reader. The reader's
return address at executable offset `0x1e5134` follows the call through
device vtable offset `0x38` (`IDirectInputDevice8W::Acquire`) at the end
of `DirectForce::close(true)`. A DirectInput worker waited to enter a
critical section. The blocked acquisition predated the exit request.

**Finish-line fix `195fd769`.** Separate effect removal from device
release. All 34 checks passed, including two simulated races on one
foreground acquisition, failed stop, lockout and final auto-centre
restoration. Replaying the recorded model outputs and gain schedule
matched all 13,800 commands and stopped at zero. Recomputing the model
from the raw CSV differed by one command unit at frame 16937 near a
rounding threshold. A local unmatched-device Esc check took 360 ms.

**DD1 finish-line retest, 29 Dec 2026, 12:46:09.** Three laps of Long
Beach followed by Enter and Esc passed on `195fd769`. The trace recorded
14,394 consecutive driving ticks, 14,361 writes and zero playback
mismatches. After frame 18651 the effect stopped and the game continued
for 164 inactive frames. Wheel release succeeded and shutdown took 252 ms.
At gain 95, 16 of 13,620 requests clipped and six commands reached full
scale. The driver liked the weight but reported weak kerb and straight
detail. Of 4,108 fast straight samples only four triggered the road cue.
See private `wheel-rig/dd1-drive-20261229-124609/`.

**Surface detail trial `dcb522d8`.** Replayed that run at 60 Hz with
its recorded gain changes and Road and Kerb at 50. During the 95% gain
section the median absolute change between consecutive commands at
≥60 km/h and below 1,500 steering counts rose from 23 to 105 units.
Median absolute cornering command (≥50 km/h, ≥6,500 counts) stayed
within one unit of 4,809. The kerb detector started 33 bursts. The
same 16 requests clipped and seven commands reached full range, up
from six. All commands in the wall guard matched. An independent replay
of the 10:29:36 run preserved the contact reversal on frames 15602–15613.
Both replays ended at zero on a simulated wheel.

All 34 native checks passed. The strict 4,650-frame Motegi pause run
matched the retained input, wheel and virtual force traces byte for byte
with zero declined or stale dispatches. The launcher probe checked five
controls and the kerb indicator. Local Esc with an unmatched device took
234 ms. On the rig compare the same line with Road or Kerb set to zero.
Check whether bursts align with visible kerbs, whether the straight
texture masks steering cues and whether the wheel oscillates near centre.

**DD1 Long Beach, three laps with surface detail (`dcb522d8`).** Private
`wheel-rig/dd1-drive-20261229-130805/` contains 13,772 consecutive driving
ticks, 13,768 writes, no playback mismatches, no clipped requests and 760
rate-limited updates. Peak absolute command was 8,106 of 10,000. The game
disarmed at the finish, released the wheel and closed in 126 ms after the
shutdown request. Both pedals reached 65,535 and overlapped for 362 device
polls. No stale game samples or buffer overflows.

The driver held gain 85, road 60, kerb 85, impact 50 and damping 40 for
the final 6,095 ticks. At those settings the median absolute command
change on fast straights was 115 units against 23 on the preceding run
at gain 95. The runs differed in gain and driving line. There were 25
groups of nonzero kerb contributions across all three laps (gap over
three frames). At gain 85 the peak contribution rose from 850 at kerb 50
to 1,445 at kerb 85 before rate limiting. None fired in the final 2,085
fast straight samples. Compare the underline with actual kerb crossings
on the rig. Command logs cannot measure rim torque.

**Wheel settings and pedal display (`91256d64`).** A disposable local run
with an unmatched device verified F5, F10 prefill, saving all five sliders,
cancelling a reset, zero output commands and clean exit. Restarting
restored gain 85 and the hidden overlay with feedback disarmed. A simulated
input check covered overlap, stale readings, feedback lockout and toggling
while armed. On the rig check both bars with assists off and verify
that the saved tune survives a restart.

**Phase 4A device selection (`ee08c5eb`).** All 34 native tests and the
machine, graphics and sound checks passed. In a disposable installation,
the normal launcher with a missing saved device used pad and keyboard.
Cancelling and saving through F10 retained the absent device's profile.
There was no wheel session or force command log. A separate console probe
substituted a synthetic inventory for Windows enumeration. It covered
first use, input only, DD1 opt-in, an absent selected base, unsupported
feedback, the legacy input profile and a manual 2% limit. All seven
started disarmed. No physical driving test was performed.

**Phase 4A hardware follow-up.** The DD1 exposed two identically named
interfaces. The 108-button device gave both pedals full travel, four
paddle pulls and no stale reads. The 63-button companion lacked the
generic brake axis. With feedback selected at 80%, the old build logged
three shortcut presses and zero command rows. The log did not capture
the reason each attempt failed.

**Automatic driving feedback.** Replayed the 1,851 controlled samples
through the new link, surface cues, drive controller and simulated device
at 60 Hz with the saved 80% gain. The effect was ready at frame 5009.
All 579 stationary samples had zero command. The first moving frame
(5580) produced the first command. There were 1,238 nonzero frames,
one open, one close and zero final command. This checks software timing
only. The [native tests](../tests/flycast/force_output_test.cpp) also cover
missing frames, startup with a pedal held, fade, pause, stale data and
faults. [Launcher tests](../tests/flycast/home_test.cpp) cover the DD1
companion, distinct devices, custom mappings and the F10 switch.

**F10 follow-up (`3ab90e3f`).** The DD1 issued 2,820 writes before
the stop at frame 7457. All 1,945 remaining frames reported unavailable
input to the force model. Feedback was still selected at 80% and the
new mix was saved. The screenshot showed pedals alone. The log lacks
a reason for the sustained loss of output. The revised build retires
the reader before the dialog takes focus and logs the first fresh axes,
feedback switch and lock state on resume. A simulated F10 save retained
52,000 throttle counts, resumed a force request after fresh samples and
ignored F5 outside driving, including on an input-only profile.

**DD1 driving and F10 saves (`77c6c4ad`).** Both saves resumed at
65,535 throttle, zero brake, 80% gain and no feedback lock. At 188
and 217 km/h before opening Settings, the first nonzero commands
returned 13 and 12 game frames later, excluding time in the editor.
Road went from 75% to 60% to 55%. Kerb went from 75% to 70% on the
second save. Both the final command trace and saved settings agreed.
The driver reported good feel. The 13,971 driving rows peaked at
7,437 of 10,000 with no clipping, driver faults or dropped rows.
One 50 ms signal timeout at 0 km/h stopped a zero effect. It recovered
before movement and did not recur while driving. No stale wheel reads
or buffer overflows occurred. The window closed 175 ms after the stop
request.

**Phase 4B.1 input monitoring.** Synthetic checks cover independent
throttle and brake, inverted and signed axes, rapid button taps, multiple
buttons held together, button 128 and four directional hats. The native
launcher tests render the three input pages and the waiting and
unavailable states, with separate navigation checks for input-only and
feedback-capable devices.

**Long Beach on the DD1 (`51e0067f`).** The driver reported a good
experience with the monitors. The driving log recorded 23 paddle pulls,
full throttle and brake, 86 overlapping polls, no stale reads and no
buffer overflows. F10 resumed with full throttle at 80% gain and the
first nonzero feedback command followed after 14 game frames. All 5,831
driving rows were free of clipping and playback faults. A brief gap in
player control on the stationary grid recovered before motion. The
window closed in 143 ms. The logs do not record the monitor displays.

**Phase 4B.2 calibration.** Native checks compare every 16-bit input
with the original defaults. They cover asymmetric and reversed steering,
pedal inversion and overlap, independent trims, rejected spikes, stale
samples, disconnects, F10 resume with a held pedal, per-device storage
and corrupt entries. Launcher fixtures render the editors and check
navigation and hit areas. Force tests check the restoring direction
under reversed coordinates without driving a motor.

**DD1 calibration run (`a915021f`).** The driver reported good results
in the launcher and in the race. Both acquisitions used centre 33,049,
full ranges and zero trims. The stationary F10 return restored feedback
at 80% gain with no lockout. The input log reached both steering limits,
full throttle and full brake with 59 paddle pulls, 301 overlapping polls,
no stale reads and no buffer overflows. The post-pause driving segment
averaged 59.95 frames/s at 5120 × 1440. All 13,727 command rows were
saved. One request clipped at frame 12,554 and the rate limiter sent
−800 of 10,000 on that frame. No playback faults occurred. The window
closed in 257 ms.

The log shows one resume with near-zero throttle and no brake trim.
A saved nonzero trim across a restart and a reset with the throttle
held still need a separate hardware check. After this run, a regression
test reproduced a stale centre or rest point when the final movement
stayed inside the 0.5% stability band. The guide now captures the latest
settled position. That adjustment has only been tested in software.

**Phase 4B.3 button mapping and rim profiles.** Native fixtures cover
both slots for each wheel action, holding two buttons for the
same input, one shift per paddle pull, moving or swapping conflicting
assignments, unassigning, rejecting ambiguous input and cancelling on
disconnect. The DD1 fixture imports both earlier 4B.3 formats and checks
the resulting Maple bits for every assigned physical input both on
track and in menus. Settings tests cover named rims, switching bases,
reloading and rejection of malformed layouts.

**DD1 follow-up (`6e64cc33`).** The driver approved the separate D-pad
and shift assignments on the Porsche Endurance rim. The saved layout
imports A, B and Start on buttons 7, 11 and 1. Buttons 5 and 6 shift on
track. The D-pad handles vertical navigation in menus.

**Formula V2.5 on the DD1 (`a97dde24`).** The driver reported successful
profile switching. The saved Formula layout used buttons 9, 22 and 10
for A, B and Start. The Porsche layout retained 7, 11 and 1. Both used
5 and 6 for the paddles and shared steering and pedal calibration and
80% feedback gain. The Formula run recorded 28 paddle pulls. The log
shows one F10 return at full throttle. It does not distinguish save
from cancel or show a temporary secondary binding.

**Phase 4B.4 independent inputs.** Native tests compare all 65,536
positions of the original DD1 mapping with the shared source mapper.
Synthetic sources cover a steering-only base, two USB pedal axes with
different ranges and directions, a separate rim, device reordering,
duplicate and missing IDs, stale readings, simultaneous pedal travel,
combined pedals, ambiguous movement, swaps and settings round trips.
Launcher fixtures exercise movement capture, manual selection and the
split-device preview. These tests do not establish physical USB timing.

**DD1 follow-up (`fe7a5a18`).** With the Porsche Endurance rim and
the V3s connected through the base, the driver found assignment
intuitive and reported that the car still felt good to drive. Input
timing was not measured in this check. WH06 still needs a physical
rig with independent USB pedals and a second wheel family.

**Phase 4D resilience.** The [wheel resilience test](../tests/flycast/wheel_resilience_test.cpp)
uses a simulated clock and motor. It runs 100 menu and driving transitions
and 20 race cycles through the input and output code. It checks held
buttons, queued shifts, F10 save and cancel, changing layout, focus loss,
reader replacement, feedback toggles and fault lockout. It also stalls
each of four independent input sources in turn. No DirectInput devices
are opened. These checks do not exercise Windows event delivery, driver
timing or physical force output.

**Phase 4D on the DD1 (`a97dde24`).** The driver reported a clean run
with the Porsche Endurance rim and base-connected V3s. All four F10
returns sampled full throttle, zero brake and no feedback lockout.
Feedback went off and back on at 80% gain. Road stayed at 55%.
Both model timeouts coincided with F10 returns. Nonzero commands
resumed after 14 and 13 game frames, excluding time in Settings.
The trace recorded 25,477 driving rows, a peak of 7,927 out of 10,000
and no clipping, playback faults or dropped rows.

The input log recorded 54 upshifts and 48 downshifts at the paddles,
no stale reads and no buffer overflows. Across 36,582 game polls the
99th percentile sample age was 3 ms. The two longest uninterrupted
driving sections averaged 59.95 and 59.94 game frames/s at 5120 × 1440.
All seven acquisitions released cleanly. The window closed 357 ms
after the stop request.

**Track selection reconnect on the DD1 (`183bab0b`).** On `a97dde24`,
powering off the base at track selection locked feedback for the rest
of the session. Input recovered but the command trace stayed empty.
On the retest with the Formula rim, the disconnect left feedback
unlocked. The game waited 18 polls for neutral, then accepted input.
The driver received 545 force commands before F10 and 3,775 afterwards. The one
F10 return resumed at full throttle with no further wait for neutral.
The game then received 3,789 polls, steering in both directions,
full throttle and full brake. The rim recorded 16 more paddle pulls.
Road remained at 55%.

The post-F10 stretch averaged 59.94 game frames/s at 5120 × 1440.
One request clipped, with the rate limiter sending 2,841 of 10,000
on that frame. There were no stale reads, buffer overflows, playback
faults or dropped rows. The window closed in 310 ms. The simulated
checks also cover paused races, stale scene data, an active effect
and preservation of a previous fault. The physical test covered a
menu disconnect only.

**DD1 stopped effect, 1 January 2027.** The player's log in
`build/input/dd1-20270101-172906/` shows a successful −471 command
at tick 12870. At tick 12871 (frame 14188), 33 ms later, the status
query returned stopped. The requested duration was 40 ms. The reason
for the early report is unknown. F355 locked feedback, released the
reader and waited 243 game polls for neutral on the next acquisition.
The session recorded no stale polls or buffer overflows. A later F10
return confirmed feedback selected at 80% with the lock still set.

On developer build `d4b3eb7b`, a fake device replayed the 2,258 rows
using the recorded timing, playback status and rounded force requests.
Both versions matched the 2,257 rows before the fault and all 1,684
writes. Only the previous version retired the reader at tick 12871.
The [resilience test](../tests/flycast/wheel_resilience_test.cpp)
continues with synthetic controls through fresh handovers and fades.
The [adapter checks](../tests/flycast/force_output_test.cpp)
cover early and unconfirmed stops, unreadable status, playback at zero,
failed stop or unload, and zero device gain on retry. The lock message
fit the overlay in offscreen checks from 640 × 480 to 5120 × 1440.

All 35 native checks and the machine, graphics and sound checks passed.
The isolated 5,280-frame wide `shift wheel-fine` check delivered all
5,213 controller polls, shifted at frames 5022 and 5082 and used strict
native execution with no stale or declined instructions, coverage stops
or game-instruction interpreter fallback. No physical outputs were
sent. WH05 and WH09 still need supervised hardware checks.

**DD1 rolling recovery, 1 January 2027 (`12d337b5`).** The same
2,258-row replay preserved all 1,684 writes before the late stop
and entered recovery without releasing the reader. The recording
ends at that stop. Synthetic fixtures then exercised two complete
recoveries, a third stop at 29,999 driving milliseconds and expiry
at 30,000. The second entry still counted after the first expired.
Time in Settings, stationary samples and disabled feedback did not
advance the clock. A moving straight with zero demand advanced it
without confirming playback. A stop during fade-in locked feedback
and kept input. A recovery setup timeout retired the reader.

The amber arrow and red padlock fit the overlay at 640 × 480,
1280 × 720, 1920 × 1080 and 5120 × 1440 in offscreen ImGui checks.
All 35 native checks and the three installed-data backend checks
passed. The isolated 4,650-frame `force-pause wheel-fine` Motegi
run delivered all 4,583 controller polls. Virtual force went to zero
during pause and returned on resume. Strict execution recorded no
stale or declined instructions, coverage stops or game-instruction
interpreter fallback. See `build/input/force-pause-12d337b5.json`.
Recovery on a physical wheel still needs a supervised drive.

| ID | Scenario and expected result | Tested | Evidence or notes |
| --- | --- | --- | --- |
| WH01 | Bind the DD1, Porsche rim with Endurance Module and base-connected V3 pedals. Verify centre, both locks, pedal release and overlap. |  | [DD1 probe](wheel-support.md#dd1-input-test) · Porsche, SEN Auto. Pedals independent, overlap confirmed. Partial steering sweeps only. Verify both locks and compare with the Fanatec App in game. |
| WH02 | Drive Motegi and Suzuka Short. Hold a line, unwind, correct a slide and trail brake. |  | Motegi felt responsive and light. The [second DD1 drive](wheel-support.md#second-dd1-drive) reached full right input. Confirm Suzuka Short, verify manoeuvres and [compare modes](wheel-support.md#first-drive-on-the-dd1). |
| WH03 | Select Intermediate paddle shift. Check up, down, a held paddle, rapid taps, pause and assists. |  | [DD1 probe](wheel-support.md#dd1-input-test) detected all three pulls. Motegi logged 15 presses and the second DD1 drive logged 17. Check actual gears and limits against E28. |
| WH04 | Save and cancel F10 edits, restart, change to Formula v2.5 and select its layout. |  | Both layouts retained on `a97dde24`. Verify a secondary binding across cancel and save separately. |
| WH05 | Lose focus or disconnect with throttle held, then reconnect. No stuck controls or unsolicited takeover. |  | Track selection reconnect passed on `183bab0b`. Held-pedal disconnect covered in software. Check with a connected XInput pad. |
| WH06 | Bind a second wheel family and independent USB pedals. Reorder devices and relaunch. |  | Include inverted axes |
| WH07 | Save and load A1 and A2, resume a wheel quick slot and replay a wheel recording with no rig attached. |  | Check old pad recordings separately |
| WH08 | Compare both rims' LEDs to the tachometer through shifts, pause and exit. |  | Check for competing LED writers |
| WH09 | Check stop, timeout and re-arm behaviour at minimum force before driving. |  | Supervised only |
| WH10 | Compare loaded corners, front grip loss and recovery with feedback on and off. |  | Check clipping, oscillation and unexpected forces |

### Quick saves and recordings

| ID | Scenario and expected result | Tested | Evidence or notes |
| --- | --- | --- | --- |
| Q01 | F11 → exit → F12 in a new process, restore the same race state | ✓ | `9c5f5534` · [Fresh slot](../tests/flycast/run_quick.py) |
| Q02 | Restore a paused 32:9 race and keep the wide view | ✓ | `e4b69fc0` · Pause check |
| Q03 | Load a damaged slot and keep the current profile and slot intact | ✓ | `9c5f5534` · [Damaged-slot check](../tests/flycast/run_quick.py) |
| Q04 | Change card data after a quick save, then reject the outdated slot | ✓ | `7893e59e` · “Profile changed since quick save” |
| Q05 | Try F12 without a slot, then save, replace and load twice |  |  |
| Q06 | Try F11 during a card write, then retry after it finishes |  | Check previous slot remains safe |
| Q07 | Save separate 16:9 and 32:9 slots, switch views and load each |  |  |
| Q08 | Switch 4:3 to 16:9 with a shared slot, then return to the original view |  | Reject mismatched view without losing progress |
| Q09 | Change render resolution within one view and resume |  |  |
| Q10 | Resume Championship round two, start Suzuka Short and pause on Retire | ✓ | `9c5f5534` · [Archived race](../tests/flycast/run_resume.py) |
| Q11 | Resume round two and save car 2 to A1, leaving A2 unchanged | ✓ | `9c5f5534` · [Archived setup](../tests/flycast/run_resume.py) |
| Q12 | Record a normal session, disable recording and play the preserved file | ✓ | [Toggle check](../tests/flycast/standalone_start.cpp) · `8446f82c`, 2,425 frames |
| Q13 | Replay a session started from a quick save | ✓ | `9c5f5534` · embedded snapshot, 179 frames |
| Q14 | Play a 16:9 recording while the launcher is set to 32:9 | ✓ | `064f7bf8` · replay matched 6,551 frames |
| Q15 | Record shorter, longer and equal-length sessions, check latest and longest |  |  |
| Q16 | Reject a damaged recording and verify saves and quick slots are unchanged |  |  |
| Q17 | Reproduce a strict stop after resume from a recording | ✓ | Test build · reproduced `0x0C0F188E` |
| Q18 | On a real stop, check the report and reproduce it with recording enabled |  | Use [diagnostics](playing.md#reporting-a-problem) and record the address only |
