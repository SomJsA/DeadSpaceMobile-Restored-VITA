# Development status

Updated December 22, 2026.

The main branch contains the ARMv7 AOT pipeline, an early startup probe, a validated object cache and a bounded Vita3K test runner. The following results come from experimental runtime builds under development.

| Milestone | Status |
| --- | --- |
| Program initialization | All 649 Mach-O static initializers have executed in Vita3K. |
| Save storage | A run with no seeded saves created survival, settings and achievement saves. A second process reopened all three and preserved their contents. |
| Resource loading | With the guest file metadata layout corrected, the runtime read the level index at its actual size and parsed its database. The same startup path read the TrueType font and UI layout and parsed all 1,965 localization strings. An experimental build using straight-line AOT dispatch registered six font wrapper objects within the existing milestone budget. The host-side TrueType metrics and sequential CoreGraphics font provider now pass standalone tests. Guest callback integration and font rendering remain pending. Startup continued initializing UI layouts after additional guest functions were translated, reaching 12 million dispatches in 70.3 seconds with the original milestone bounds. Loading the first chapter and its assets remains pending. |
| Graphics | The standalone vitaGL sample passed all nine pixel checks in Vita3K with surface synchronization enabled. The first 44 game GLES calls were captured in a bounded startup run. They initialize renderbuffers, framebuffers and texture bindings. The observed depth-buffer allocation receives zero dimensions after the drawable color buffer is queried. Drawable storage and a rendered game frame remain pending. |
| Audio | The FMOD worker reached its mixer callback. PCM output and audible playback remain unverified. |
| Playability | A usable main menu, input and starting Chapter 1 on a fresh save remain pending. |

Current work covers filesystem compatibility, audio worker synchronization, graphics presentation and fresh-save level startup. Physical Vita performance, memory usage and compatibility require hardware testing.

There is no playable release at this stage. See the [build guide](BUILDING.md) for the diagnostic workflow available on the main branch.
