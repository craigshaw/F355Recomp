# Playing F355

Use a writable folder on Windows x64. Keep the DLLs and folders beside
`F355.exe`. Hold **Shift** while starting the game to reopen a skipped launcher.

## First run

If the launcher asks for game files, select your own **USA Dreamcast disc
(MK-0100)**. Allow 250 MiB free. Extract compressed archives first.

- For **CHD**, choose a self-contained v5 image.
- For **GDI** or **CUE**, select the descriptor and keep the tracks beside it.
- **CDI** needs the original track layout. **ISO** needs the complete
  high-density data track, including the boot header.

Choose **Install game files**. The launcher verifies 467 files. After that
you can put the disc image away. Create a driver or use the default, then
choose **Play now**.

Once the driver's save has loaded, press **Start** or any face button
during the confirmation or opening logos to go straight to the main menu.
On the keyboard, try **Enter** or **X**. Release the button you used to
launch the game before pressing again.

To watch the opening movie and driving demos, turn on **Settings → Launcher
→ Play intro**, save changes and leave the controls alone after launch.
Press **Start** during a movie or demo to leave it. If the title screen
appears, press **Start** again for the main menu.

**Play intro** defaults to off. With no input, the logos play and the
game skips to the title screen. The shortcut during the logos works
with either setting.

## RecompLauncher

Use a Windows package with `recomplauncher.json` beside `F355.exe`.
In [RecompLauncher](https://recomplauncher.com/), choose **Easy Setup** and
select your [US disc](#first-run). For GDI or CUE, select the descriptor
and keep its tracks alongside it. Once the import finishes, **Play** goes
straight to the game. Updates can reuse the imported files without the disc.

Open **Game Settings** to adjust the display, driving view, render resolution,
32:9 screen limit, VSync, FPS counter, volume, intro and launcher skip.
Turn off **Skip F355 launcher** or hold **Shift** on launch to choose a
driver, set up a wheel or check game files. The first driver is **Default**.

After Easy Setup, opening **F355.exe** directly in the same folder uses
the same imported game, settings, screenshots and driver saves in
`recompdata/`. If F355 cannot verify that import, a direct start uses
the standalone layout beside the EXE. Use Easy Setup to repair the import.

Separate standalone installations keep their own data. To bring progress
across from one, close the game and copy the desired
`saves/player-*.sav` files into `recompdata/saves/`. Back up matching
files before replacing them. Select the driver in F355's launcher.

When you play through RecompLauncher, it backs up both cards for every
driver after a normal exit. Optional cloud sync uses the same files.
After playing directly, close F355 and use **Saves → Sync Now** in
RecompLauncher before switching PCs. Screen preferences, controller
and wheel settings, screenshots, recordings and quick saves stay on this PC.

## Driving

In **Settings → Display**, choose **4:3 Original**, **16:9 Wide** (default)
or **32:9 Superwide**. The race stays in your chosen view through **GOAL**
and the on-track finish sequence. Name entry and menus use 4:3.
On a smaller screen, **Limit to screen size** reduces the work of rendering
32:9 without narrowing the view.

In windowed mode, saving a different driving view resizes and centres the
window on the current monitor. Changing only the render resolution keeps
your window size. In fullscreen, the new view sets the window size you'll
get when you press **Alt+Enter** to return to windowed mode.

| Action | XInput | Keyboard |
| --- | --- | --- |
| Start / pause | Start | Enter |
| Navigate | D-pad | Arrow keys |
| Confirm / back | A / B | X / C |
| Steer | Left stick | J / L |
| Throttle / brake | Right / left trigger | V / B |
| Look left / right | Hold LB / RB | Hold Q / E |
| Look behind | Press and hold the right stick | Hold Space |
| X / Y | X / Y | Z / S |

Hold **Look left** or **Look right** to turn your head towards the side
window. Release to ease back to centre. You can switch sides mid-turn.
Holding both buttons centres the view. The wing mirrors use a fixed texture.

**Look behind** takes priority and turns the main camera 180° for a
full-screen rear view. Steering and pedals keep working in all three views.
Remap the buttons in **Settings → Controls**. For a wheel, assign them in
**Steering wheel → Buttons** on each rim you use.

Press **F9** to save the current game frame as a timestamped PNG in
`screenshots/` in the data folder. Screenshots use the full render
resolution even when the game window is smaller.

Press **Esc**, **F10** or **View/Back** on the active XInput gamepad
to pause and open Settings. Use the D-pad to navigate, **A** to select
and **B** to go back. In wheel mode use the keyboard shortcut.
**Save & resume** applies the driving view, render resolution, Superwide
screen limit, fullscreen, VSync, frame counter, volume and controls immediately.
**Skip launcher** and **Record sessions for diagnostics** take effect on the
next launch. Press **Esc** or **F10** again or choose **Cancel** to discard
changes and resume. In a submenu, **Esc** goes back one step first.

To quit, choose **Exit to desktop** at the bottom of the sidebar. The game
closes immediately and discards any unsaved settings.

### Steering wheel

Connect the wheel and open **Settings → Steering wheel** in the normal
`F355.exe` launcher. If you skip the launcher, hold **Shift** while
starting the game. The section lights up when a wheel is detected.
Use the arrows to browse connected bases. Turn on **Use steering wheel**
for the one you want, then **Save changes**. Switch it off to use your
gamepad or keyboard. If the saved wheel is missing at startup, the game
uses those controls for that session and remembers your choice.

The [DD1 setup](wheel-support.md#launcher-device-selection) supports the
tested Porsche rim and V3 pedals connected to the base. Use PC mode
and set SEN to 240° for the cockpit animation. The launcher shows one
entry for the base and its pedals. No wiring or settings change is
needed for a working setup.

For separate USB pedals, a USB rim or unusual axes, open **Wheel & pedals
→ Assign inputs** in the launcher. The selected base supplies steering
and is the only possible force feedback target.

1. Choose **Reassign** beside Steering, Throttle or Brake. Start at rest.
   When prompted, turn right and return to centre, or press and release
   one pedal. Check the detected device, axis and live reading.
2. If detection is unclear, use **Select manually** or the arrows to pick
   the device and axis. Click **Normal** or **Inverted** to change direction.
   Choose **Use axis** to confirm. **Swap axes** exchanges two assignments.
   Only choose **Use combined pedals** for a legacy device where throttle
   and brake travel in opposite directions on the same axis. That setup
   cannot read both pedals together.
3. For a separate USB rim, reassign **Rim buttons**, select the controller,
   press a button to check it, then choose **Use device**. All named rims
   for this base use that button source. Check the button numbers again.
4. Choose **Done**, check each live preview, then **Save changes**.
   Device assignments take effect on launch. F10 keeps the same devices.

Reassigning an axis resets its calibration only if the mapping changes.
Changing the base steering axis or its direction disables force feedback.
If a required input is missing at startup, gamepad and keyboard remain
available. Reconnect or reassign the device in the launcher.

Check the inputs before saving a wheel or while paused in **F10**.

* **Steering** shows the direction, percentage of travel and raw value.
  The wheel graphic uses the cockpit's 240° sweep.
* **Pedals** shows throttle and brake independently. Press both together
  to check overlap on independent axes. Release both to check for zero.
* **Buttons** shows the current rim's Dreamcast assignments.
  **Test inputs** shows the numbered buttons and D-pads. Press **Esc**
  to return to the assignments. Use the mouse or keyboard on these pages.

If those readings already match your wheel, leave calibration alone.
To adjust an input, select **Calibrate** on the active wheel's **Steering**
or **Pedals** tab. Each axis has its own settings.

* For steering, hold the wheel straight and choose **Set centre**. Turn
  fully left, pause briefly, then centre the wheel. Choose **Next** and
  repeat on the right. The two sides can have different travel.
* For a pedal, release it and choose **Set rest**. Hold the pressure you
  want to count as 100% briefly, then release. The game detects direction.
* Choose **Use range** to preview the result. **Cancel range** drops an
  unfinished measurement. **Reset axis** restores that input's defaults.

Leave both dead zones at 0% for the most direct response. Increase the
centre or rest dead zone if the input drifts. Increase the outer dead zone
to reach full input sooner. Use **Invert axis** if movement is backwards.
**Done** returns to the monitor. Check the live readings, then choose
**Save changes** or **Save & resume** to keep them for that wheel.

#### Button mapping and rim profiles

Open **Buttons** on the selected wheel. Choose **Rename** to name the
first layout after your rim. **New** copies the current assignments so
you only need to change the differences. Use the arrows beside the name
to select a profile when you swap rims. Selection is manual. Profiles on
the same base share steering, pedal and feedback settings.

1. Select a **Primary** or **Secondary** slot for a control. Press a
   rim button or one D-pad direction. **Unassign** clears that slot.
   **Esc** cancels. Reusing a button prompts you to confirm a swap or move.
2. Bind **D-pad Up** and **D-pad Down** for menu navigation. Bind
   **Shift up** and **Shift down** separately for driving. A paddle
   mapped to a shift won't move the menu cursor, and pressing D-pad Up
   or Down won't change gear. Either slot works for the assigned action.
3. Check the highlighted inputs and choose **Save changes** or, in
   **F10**, **Save & resume**. **Cancel** drops the draft. **Reset layout**
   restores the preset buttons on the selected rim only.

The function hints assume **Options → Device Settings → Type A** in F355.
A confirms in menus and toggles the selected assist on track. B goes
back in menus and moves the assist cursor on track. Start also pauses.
Available assists and shifting depend on the game mode. PC shortcuts
stay on the keyboard.

#### Feedback and driving overlay

On supported setups, turn on **Force feedback** in **Wheel & pedals**.
Check the gain shown there before driving. Use the **Force feedback**
tab for gain, road, kerb, impact and damping. Start low. Each wheel has
its own saved settings. At startup, centre the wheel and release the
pedals and paddles briefly. Feedback starts automatically
as you drive. It stops in menus and while paused.

Press **F10** to pause and change feedback for the current wheel.
**Save & resume** applies your changes and keeps them for next time.
**Cancel** keeps your previous settings. Returning from F10 uses the
current steering and pedal positions on the same connected wheel.
If the connection changes, focus moves to another app or the wheel
takes too long to respond, centre the wheel and briefly release the
pedals and buttons to resume. Change devices in the launcher.

If the wheel disconnects at track selection, reconnect the same wheel
and let the controls return to neutral before starting the race.
Feedback can then start normally. A disconnect on track (even while
paused) or a force feedback driver fault requires a game restart for
feedback. Steering and pedals can still recover after reconnecting.

If the DD1 reports a stopped effect after a delayed update, F355 can
restart feedback twice in any 30 seconds of driving. Steering and
pedals stay live. Each recovery drops out of the count after 30 seconds
of driving with feedback enabled. Time stopped, paused or in another
app doesn't count.

- An amber circular arrow and **FFB RECOVERING** appear while F355
  checks the new effect and fades feedback in from zero.
- A third interruption within the window, a failed recovery or a driver
  fault locks feedback. A red padlock and **FFB LOCKED** appear on the
  overlay. Exit F355 and restart the game to restore feedback. Toggling
  feedback in F10 won't clear the lock.

For troubleshooting, copy `cache/last/wheel-input.txt` and
`cache/last/force-commands.csv` before relaunching. In a RecompLauncher
installation these files are under `recompdata/cache/last/`.

Press **F5** while driving to toggle the overlay. The amber pointer
shows steering input as a percentage of travel from centre to full lock.
The teal bar shows the direction and strength of the feedback command.
Red **BRK** and green **THR** show both pedals, including overlap.
Steering and pedals remain visible with feedback off. To keep your
overlay choice, use **Save & resume** in **F10**.

Use **Settings → Controls** to remap inputs. **Gamepad** shows live readings
and lets you adjust steering sensitivity and dead zones. **Alt+Enter** toggles
fullscreen and **F** toggles the frame counter.

## Saving

Each driver has separate memory cards. Back up `saves/` with the game closed.

- **Delete a driver** — Open **Active driver → Manage profiles**, use the
  arrows to find the driver, then choose **Delete driver**. Check the name
  and filename before confirming. This permanently deletes both cards,
  saved setups, the previous save and both quick saves. If you delete
  the last driver, you start with a fresh Default driver.
- **Progress** — Choose **Save Game → A1 → Yes**, wait for **Data saved**,
  then exit normally. Load car setups separately in **Car Setting → Load**.
- **Quick save** — Press **F11** to replace the current slot and **F12** to
  resume. Use the same driver, Windows account, build and view. **F11**
  uses the view active when you save. Superwide has its own slot. Original
  and Wide share one. Save again after a card write, as older snapshots
  can no longer restore the changed cards.

## Reporting a problem

If the game stops on untranslated code, note the mode, track and steps.
Check `cache/last-stop/report.json` for the build and stopped address.
Keep saves and recordings private. Recordings include both memory cards
and may include a full snapshot.
