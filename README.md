# Dead Space Mobile: Restored · Vita

An unofficial experimental PlayStation Vita compatibility port of
[Dead Space Mobile: Restored](https://github.com/SomJsA/DeadSpaceMobile-Restored).
The earlier Vita prototype uses the ARMv7 ahead-of-time (AOT) translation pipeline from
[DeadSpaceLegacy-iOS](https://github.com/SomJsA/DeadSpaceLegacy-iOS), with a VitaSDK
runtime targeting `arm-vita-eabi` and initial testing through Vita3K.

## C99 rewrite update

IvaYar’s independent New 3DS port inspired a ground-up **C99 engine rewrite**.
I’m building a shared engine core for PlayStation Vita and New Nintendo 3DS,
with a native backend for each handheld. [IvaYar’s 3DS project](https://github.com/IvaYar/dead-space-3ds-port)

Please give me about a month for the next progress update. The screenshot shows
an early New Nintendo 3DS hardware test of the rewrite. [Original r/3DSPorts post](https://www.reddit.com/r/3DSPorts/comments/1ysg7ap/it_runs_on_the_3dsas_for_how_well_it_performs/)

<a href="https://www.reddit.com/r/3DSPorts/comments/1ysg7ap/it_runs_on_the_3dsas_for_how_well_it_performs/"><img src="docs/images/c99-rewrite-new3ds.png" alt="Early C99 engine prototype running on New Nintendo 3DS" width="360"></a>

## Current stage

**Work in progress. No playable Vita release is available.** The main branch
contains the build pipeline, an early startup probe, and a bounded Vita3K
test runner. Development experiments have reached game initialization,
save serialization, localized string loading and a readable startup prompt. See
[development status](docs/VITA-PORT-STATUS.md) for the tested boundaries.

### Latest visible Vita3K frame

![Vita3K display frame showing the game's sideways headphones text](docs/images/vita3k-latest-frame.png)

The current Vita3K capture contains the headphones text from display swap 512,
but it is rotated and does not yet contain the character or the headphones
panel. The mobile game's clean-save reference is a horizontal frame with the
armored character on the left and the headphones prompt on the right. [View the
rotated Vita preview](docs/images/vita3k-latest-frame-portrait.png) for the
captured text. Native orientation, the missing image draw chain, menu navigation
and fresh-save entry into Chapter 1 still require work.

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

