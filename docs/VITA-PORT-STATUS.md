# Development status

Updated December 22, 2026.

The main branch contains the ARMv7 AOT pipeline, an early startup probe, a validated object cache and a bounded Vita3K test runner. The following results come from experimental runtime builds under development.

| Milestone | Status |
| --- | --- |
| Program initialization | All 649 Mach-O static initializers have executed in Vita3K. |
| Save storage | A run with no seeded saves created survival, settings and achievement saves. A second process reopened all three and preserved their contents. A separate checkpoint experiment wrote a level save file. Entering Chapter 1 still requires gameplay verification. |
| Resource loading | With the guest file metadata layout corrected, the runtime read the level index at its actual size and parsed its database. The same startup path read the TrueType font and UI layout and parsed all 1,965 localization strings. An experimental build using straight-line AOT dispatch registered six font wrapper objects within the existing milestone budget. The host-side TrueType metrics and sequential CoreGraphics font provider now pass standalone tests. Guest callback integration and font rendering remain pending. Startup continued initializing UI layouts after additional guest functions were translated, reaching 12 million dispatches in 70.3 seconds with the original milestone bounds. Loading the first chapter and its assets remains pending. |
| Graphics | The standalone vitaGL sample passed all nine pixel checks in Vita3K with surface synchronization enabled. A separate synthetic test verified depth-tested drawing with a texture color attachment and blitting to the backbuffer. An experimental game replay initialized a complete framebuffer and exercised texture uploads and indexed drawing. Visible game pixels and frame presentation remain pending. |
| Audio | The FMOD worker reached its mixer callback. PCM output and audible playback remain unverified. |
| Playability | A usable main menu, input and starting Chapter 1 on a fresh save remain pending. |

An experimental replay identified a loop that repeatedly deactivated and reactivated the application after a failed lock acquisition. A recovery test later preserved the lock owner across emulator processes. With the experimental lock and graphics implementations enabled, the game renderer bound its framebuffer, uploaded one guest texture and forwarded matrix operations to vitaGL. After additional AOT coverage for text layout and font metrics, a checkpoint replay submitted six indices through `glDrawElements`. Further texture-format dispatch coverage brought the replay to two game texture uploads and two successful indexed draws totaling 240 indices. The first draw's framebuffer center sample was zero, and no swap occurred before the next untranslated entry stopped execution.

Current work covers AOT coverage, graphics presentation, audio worker synchronization and fresh-save level startup. Physical Vita performance, memory usage and compatibility require hardware testing.

There is no playable release at this stage. See the [build guide](BUILDING.md) for the diagnostic workflow available on the main branch.
