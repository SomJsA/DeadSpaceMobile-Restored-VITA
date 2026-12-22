# Development status

Updated December 22, 2026.

The main branch contains the ARMv7 AOT pipeline, an early startup probe, a validated object cache and a bounded Vita3K test runner. The following results come from experimental runtime builds under development.

| Milestone | Status |
| --- | --- |
| Program initialization | All 649 Mach-O static initializers have executed in Vita3K. |
| Save storage | A run with no seeded saves created survival, settings and achievement saves. A second process reopened all three and preserved their contents. A separate checkpoint experiment wrote a level save file. Entering Chapter 1 still requires gameplay verification. |
| Resource loading | With the guest file metadata layout corrected, the runtime read the level index at its actual size and parsed its database. The same startup path read the TrueType font and UI layout and parsed all 1,965 localization strings. An experimental build using straight-line AOT dispatch registered six font wrapper objects within the existing milestone budget. The host-side TrueType metrics and sequential CoreGraphics font provider now pass standalone tests. Guest callback integration and font rendering remain pending. Startup continued initializing UI layouts after additional guest functions were translated, reaching 12 million dispatches in 70.3 seconds with the original milestone bounds. Loading the first chapter and its assets remains pending. |
| Graphics | The standalone vitaGL sample passed all nine pixel checks in Vita3K with surface synchronization enabled. A separate synthetic test verified depth-tested drawing with a texture color attachment and blitting to the backbuffer. A game replay exercised texture uploads, indexed drawing and repeated swaps. Cold startup now initializes its vertex arrays with nonzero strides. A recognizable game frame remains unverified. |
| Audio | The FMOD worker reached its mixer callback. PCM output and audible playback remain unverified. |
| Playability | A usable main menu, input and starting Chapter 1 on a fresh save remain pending. |

An experimental checkpoint replay uploaded two textures, completed 1,205 indexed draws and performed 602 display swaps. The captured frames were black. An experiment with corrected vertex strides in a diagnostic copy of the checkpoint, floating-point math imports and an alpha texture conversion fix produced a static 12×5 white mark in both framebuffers.

A separate run from the original executable image completed all 649 static initializers and computed four correct vertex-array strides using the signed division import. All four values were present in the checkpoint written by the game host. A second run resumed that checkpoint and was still initializing resources when it reached its dispatch budget.

Current work covers AOT coverage, graphics presentation, audio worker synchronization and fresh-save level startup. Physical Vita performance, memory usage and compatibility require hardware testing.

There is no playable release at this stage. See the [build guide](BUILDING.md) for the diagnostic workflow available on the main branch.
