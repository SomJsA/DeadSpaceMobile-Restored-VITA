# Development status

Updated December 21, 2026.

The main branch contains the ARMv7 AOT pipeline, an early startup probe, a validated object cache and a bounded Vita3K test runner. The following results come from experimental runtime builds under development.

| Milestone | Status |
| --- | --- |
| Program initialization | All 649 Mach-O static initializers have executed in Vita3K. |
| Save storage | A run with no seeded saves created survival, settings and achievement saves. A second process reopened all three and preserved their contents. |
| Resource loading | The runtime parsed all 1,965 localization strings and opened the TrueType font, UI layout and level index. Chapter assets still need verification during level startup. |
| Graphics | Game GL calls have reached state-only bindings. A rendered game frame is pending. |
| Audio | The FMOD worker reached its mixer callback. PCM output and audible playback remain unverified. |
| Playability | A usable main menu, input and starting Chapter 1 on a fresh save remain pending. |

Current work covers filesystem compatibility, audio worker synchronization, graphics presentation and fresh-save level startup. Physical Vita performance, memory usage and compatibility require hardware testing.

There is no playable release at this stage. See the [build guide](BUILDING.md) for the diagnostic workflow available on the main branch.
