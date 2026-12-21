# Development status

Updated December 21, 2026.

The main branch contains the ARMv7 AOT pipeline, an early startup probe, a validated object cache and a bounded Vita3K test runner. The following results come from experimental runtime builds under development.

| Milestone | Status |
| --- | --- |
| Program initialization | All 649 Mach-O static initializers have executed in Vita3K. |
| Save storage | Game-generated save creation, writing, closing and subsequent readback have been verified. |
| Resource loading | A real localization resource was read and all 1,965 strings were parsed. Level and rendering resources remain to be verified. |
| Graphics | Game GL initialization calls have been observed. A rendered game frame is pending. |
| Playability | Main menu, starting Chapter 1 on a fresh save, input and audio remain pending. |

Development is focused on VFS root-path resolution for the font and level-index resources, followed by graphics presentation and level startup. Physical Vita performance, memory usage and compatibility require hardware testing.

There is no playable release at this stage. See the [build guide](BUILDING.md) for the diagnostic workflow available on the main branch.
