# F355 Recomp

[![CI](https://github.com/craigshaw/F355Recomp/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/craigshaw/F355Recomp/actions/workflows/ci.yml)

A native, widescreen static recompilation of *F355 Challenge – Passione Rossa*
(Dreamcast, USA) for Windows x64.

You supply your own USA Dreamcast disc image.
[Download and install](#download-and-install) · [PC shortcuts](#pc-shortcuts) · [Build from source](#build-from-source)

<p align="center">
  <a href="docs/images/title.webp"><img src="docs/images/title.webp" width="26.4%" alt="F355 Challenge – Passione Rossa title screen"></a>
  <a href="docs/images/suzuka.webp"><img src="docs/images/suzuka.webp" width="35.2%" alt="The opening straight at Suzuka"></a>
  <a href="docs/images/motegi.webp"><img src="docs/images/motegi.webp" width="35.2%" alt="Finishing third at Motegi"></a>
</p>

## Status and features

Arcade, Single Play and Championship are playable offline. We haven’t
tested every combination of mode, track and settings yet.

- **Widescreen racing.** Choose 4:3, 16:9 or 32:9. Wider views show more
  of the track, with the mirrors, instruments and circuit map repositioned.
- **Configurable controls.** Remap the keyboard or an XInput controller.
  Test steering and pedals live and adjust sensitivity and dead zones.
- **Steering wheels and pedals.** [Calibrate your wheel and pedals](docs/playing.md#steering-wheel),
  including separate USB pedals. Save a button layout for each rim and
  tune force feedback on supported wheelbases with **F10**.
- **Quick launch.** Once your driver loads, press **Start** or any face
  button during the logos to go straight to the main menu.
- **Intro movie.** Turn on **Settings → Launcher → Play intro** to watch
  the original opening and driving demos. The game skips the intro by default.
- **Screenshots.** Capture the game at full resolution, even in a smaller window.
- **In-game settings.** Change the driving view, resolution, controls or
  volume, then save and resume the same race.
- **Driver profiles.** Each driver has separate memory cards and quick saves.
- **[RecompLauncher](docs/playing.md#recomplauncher).** Development builds support
  Easy Setup, direct Play, nine settings and optional cloud saves for all drivers.

**Help test wheel support.** We’ve tested a Fanatec DD1 with two rims
and ClubSport V3 pedals connected through the base.
Using another wheelbase or separate USB pedals?
[Tell us how it went](https://github.com/craigshaw/F355Recomp/issues/new/choose).
Include your hardware models, how they’re connected and whether steering,
pedals and force feedback worked.

### PC shortcuts

| Key | Action |
| --- | --- |
| **Shift** | Hold while starting `F355.exe` to open the launcher even if you’ve enabled **Skip launcher**. |
| **F5** | Toggle the steering, pedal and force feedback overlay while driving with a wheel. |
| **F9** | Save a full-resolution PNG in `screenshots/` under the game’s data folder. |
| **Esc**, **F10** or controller **View/Back** | Pause and open Settings. Choose **Exit to desktop** to quit or **Cancel** to resume. |
| **F11** | Save the race, replacing the current driver’s quick save for this view. |
| **F12** | Resume the saved race, even after restarting the game. |
| **F** | Toggle the frame rate counter. |
| **Alt+Enter** | Switch between fullscreen and windowed mode. |

To quit, press **Esc** or **F10** and choose **Exit to desktop**.

**F11** and **F12** are disabled in wheel mode.
[Driving controls and save details](docs/playing.md#driving).

### Widescreen

The same moment on the opening lap at Long Beach.

<p align="center">
  <a href="docs/images/long-beach-original.webp"><img src="docs/images/long-beach-original.webp" width="37.5%" alt="Long Beach in the original 4:3 view"></a><br>
  <em>4:3 Original</em>
</p>

<p align="center">
  <a href="docs/images/long-beach-wide.webp"><img src="docs/images/long-beach-wide.webp" width="50%" alt="Long Beach in 16:9 with more of the grandstand visible"></a><br>
  <em>16:9 Wide</em>
</p>

<p align="center">
  <a href="docs/images/long-beach.webp"><img src="docs/images/long-beach.webp" width="100%" alt="Long Beach in 32:9 with the roll cage, left wing mirror and full dashboard visible"></a><br>
  <em>32:9 Superwide</em>
</p>

## Download and install

**[Windows x64 ZIP (0.3.0)](https://github.com/craigshaw/F355Recomp/releases/download/v0.3.0/F355Recomp-v0.3.0-Windows-x64.zip)**
· [Release notes](https://github.com/craigshaw/F355Recomp/releases/tag/v0.3.0)
· [SHA-256 checksum](https://github.com/craigshaw/F355Recomp/releases/download/v0.3.0/F355Recomp-v0.3.0-Windows-x64.zip.sha256)

1. Extract the ZIP to a writable folder and run `F355.exe`.
2. Select your **USA Dreamcast disc image (MK-0100)** and choose **Install game files**.
3. Create a driver or use the default, then choose **Play now**.

The launcher accepts CHD, GDI, CUE/BIN and compatible CDI or ISO images.
Allow 250 MiB for the import. [First run, controls and saves](docs/playing.md).

**Upgrading from v0.2.0?** Simply replace `F355.exe` in your existing
installation. Your game files, settings and driver saves are preserved.
Quick saves from v0.2.0 are incompatible.

## Build from source

Game files and generated C++ are excluded from this repository.

Install Git, PowerShell 7, Python 3.11+ and Visual Studio 2026 Build Tools
with C++ desktop development, the Windows SDK and CMake. CHD also needs 7-Zip.
From the repository root, point the build at your USA CHD or GDI.

```powershell
./tools/bootstrap.ps1
./tools/build.ps1 -Target Game -DiscPath 'D:\Games\F355.chd'
```

Run the `F355.exe` printed at the end. [Rebuilding and tests](tools/README.md).

## Credits and licence

F355 Recomp uses [Flycast](https://github.com/flyinghead/flycast) for
graphics and sound and [dream-recomp](https://github.com/phobos665/dream-recomp)
for SH-4 analysis and floating-point operations. [How it works](docs/flycast-research.md).

Original project code uses [GPL-2.0-or-later](LICENSE). Third-party code
retains its own licences. This unofficial project has no affiliation with
Sega or Ferrari. Game artwork and trademarks belong to their respective owners.
