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
choose **Play now**. The game skips the intro automatically.

## Driving

In **Settings → Display**, choose **4:3 Original**, **16:9 Wide** (default)
or **32:9 Superwide**. Menus stay at 4:3. On a smaller screen, **Limit to
screen size** reduces the work of rendering 32:9 without narrowing the view.

| Action | XInput | Keyboard |
| --- | --- | --- |
| Start / pause | Start | Enter |
| Navigate | D-pad | Arrow keys |
| Confirm / back | A / B | X / C |
| Steer | Left stick | J / L |
| Throttle / brake | Right / left trigger | V / B |
| X / Y | X / Y | Z / S |

Press **F9** to save the current game frame as a timestamped PNG in
`screenshots/` beside `F355.exe`. Screenshots use the full render
resolution even when the game window is smaller.

Press **F10** during play to pause and open the launcher's Settings page.
**Save & resume** applies the driving view, render resolution, Superwide
screen limit, fullscreen, VSync, frame counter, volume and controls immediately.
**Skip launcher** and **Record sessions for diagnostics** take effect on the
next launch. Press **F10** again or choose **Cancel** to discard changes.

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
and set SEN to 240° for the cockpit animation. Check that the displayed
axes match your pedals. Separate USB pedals still need binding support.

On supported setups, turn on **Force feedback** in **Wheel & pedals**.
Check gain in the **Force feedback** tab before arming. Set road, kerb,
impact and damping there too. Each base has its own saved values.
**F10** lets you edit the active tune. Change devices in the launcher.

**F5** toggles the overlay. Red **BRK** and green
**THR** show independent pedal inputs, including overlap, even with
feedback off. With driving feedback enabled, **F6** selects a setting
and **[** or **]** adjusts it. Hold **Ctrl** for one-point steps.

Live changes last until exit. To keep them, press **F10** and choose
**Save & resume**. Cancelling keeps the live values you had when you
opened Settings. Opening Settings disarms feedback. Check your gain and
use **Ctrl+F7** to arm again on a stationary grid with the wheel centred
and pedals released. **F8** locks feedback off until restart.

Use **Settings → Controls** to remap inputs. **Gamepad** shows live readings
and lets you adjust steering sensitivity and dead zones. **Alt+Enter** toggles
fullscreen and **F** toggles the frame counter. **Esc** backs out of Settings.
During play it closes the game.

## Saving

Each driver has separate memory cards. Back up `saves/` with the game closed.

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
