# F355 Recomp

[![CI](https://github.com/craigshaw/F355Recomp/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/craigshaw/F355Recomp/actions/workflows/ci.yml)

A native, widescreen static recompilation of *F355 Challenge – Passione Rossa*
(Dreamcast, USA) for Windows x64.

You supply your own disc image. Game files and generated C++ are excluded
from this repository.

<p align="center">
  <a href="docs/images/title.webp"><img src="docs/images/title.webp" width="26.4%" alt="F355 Challenge – Passione Rossa title screen"></a>
  <a href="docs/images/suzuka.webp"><img src="docs/images/suzuka.webp" width="35.2%" alt="The opening straight at Suzuka"></a>
  <a href="docs/images/motegi.webp"><img src="docs/images/motegi.webp" width="35.2%" alt="Finishing third at Motegi"></a>
</p>

## Status and features

Arcade, Single Play and Championship are playable offline. Some routes
still reach untranslated code and stop the game.

- **Widescreen racing.** Choose 4:3, 16:9 or 32:9. Wider views show more
  of the track, with the mirrors, instruments and circuit map repositioned.
- **Configurable controls.** Remap the keyboard or an XInput controller.
  Test steering and pedals live and adjust sensitivity and dead zones.
- **Driver profiles.** Each driver has separate memory cards and quick
  saves. Press **F11** to save a race and **F12** to resume.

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

## Disc requirements

Use the **USA Dreamcast release (MK-0100)**. The launcher can import
CHD, GDI, CUE/BIN and compatible CDI or ISO images.
See [first run and controls](docs/playing.md).

## Build from source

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
