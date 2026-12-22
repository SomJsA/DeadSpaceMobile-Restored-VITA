# Dead Space Mobile: Restored · Vita

An unofficial experimental PlayStation Vita compatibility port of
[Dead Space Mobile: Restored](https://github.com/SomJsA/DeadSpaceMobile-Restored).
The project uses the ARMv7 ahead-of-time (AOT) translation pipeline from
[DeadSpaceLegacy-iOS](https://github.com/SomJsA/DeadSpaceLegacy-iOS), with a VitaSDK
runtime targeting `arm-vita-eabi` and initial testing through Vita3K.

## Current stage

**Work in progress. No playable Vita release is available.** The main branch
contains the build pipeline, an early startup probe, and a bounded Vita3K
test runner. Development experiments have reached game initialization,
save serialization, localized string loading and a readable startup prompt. See
[development status](docs/VITA-PORT-STATUS.md) for the tested boundaries.

### Latest visible Vita3K frame

![Vita3K display frame showing the game's headphones prompt rotated sideways](docs/images/vita3k-latest-frame.png)

The game now renders its headphones prompt. The capture is from display swap
512 during an experimental startup checkpoint replay. [View the rotated
preview](docs/images/vita3k-latest-frame-portrait.png) to read the text in its
intended orientation. Native screen orientation, menu navigation and fresh-save
entry into Chapter 1 still require work.

## Building and testing

Install [VitaSDK](https://vitasdk.org/), Python 3.10 or later, CMake and a host
C compiler. The AOT tooling requires Capstone, and the Windows Vita3K runner
requires psutil. See [the build guide](docs/BUILDING.md) for setup, the
data-free smoke test and the experimental AOT workflow.

## Game data and contributions

Users supply their own lawfully obtained game input. Keep application
binaries, assets, generated game-derived sources and objects, saves, keys,
shader modules, emulator states, and local logs outside the repository.
When reporting a build problem, include the source revision, tool versions,
reproduction steps and relevant sanitized diagnostics.

## Attribution and licensing

See [NOTICE](NOTICE.md) for upstream attribution and licensing details for
the inherited source. This is an unofficial community project.

