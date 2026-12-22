# Development status

Updated December 22, 2026.

The main branch contains the ARMv7 AOT pipeline, an early startup probe, a validated object cache and a bounded Vita3K test runner. The following results come from experimental runtime builds under development.

| Milestone | Status |
| --- | --- |
| Program initialization | All 649 Mach-O static initializers have executed in Vita3K. |
| Save storage | A run with no seeded saves created survival, settings and achievement saves. A second process reopened all three and preserved their contents. A separate checkpoint experiment wrote a level save file. Entering Chapter 1 still requires gameplay verification. |
| Resource loading | With the guest file metadata layout corrected, the runtime read the level index at its actual size and parsed its database. The same startup path read the TrueType font and UI layout and parsed all 1,965 localization strings. An experimental build using straight-line AOT dispatch registered six font wrapper objects within the existing milestone budget. The host-side TrueType metrics and sequential CoreGraphics font provider now pass standalone tests. Guest callback integration and font rendering remain pending. Startup continued initializing UI layouts after additional guest functions were translated, reaching 12 million dispatches in 70.3 seconds with the original milestone bounds. Loading the first chapter and its assets remains pending. |
| Graphics | The standalone vitaGL sample passed all nine pixel checks in Vita3K with surface synchronization enabled. A separate synthetic test verified depth-tested drawing with a texture color attachment and blitting to the backbuffer. A continuation of cold startup rendered a changing 12×5 pixel mark and presented it to the display. A recognizable game frame remains unverified. |
| Audio | The FMOD worker reached its mixer callback. PCM output and audible playback remain unverified. |
| Playability | A usable main menu, input and starting Chapter 1 on a fresh save remain pending. |

An experimental checkpoint replay uploaded two textures, completed 1,205 indexed draws and performed 602 display swaps. The captured frames were black. An experiment with corrected vertex strides in a diagnostic copy of the checkpoint, floating-point math imports and an alpha texture conversion fix produced a static 12×5 white mark in both framebuffers.

A separate run from the original executable image completed all 649 static initializers and computed four correct vertex-array strides using the signed division import. All four values were present in the checkpoint written by the game host. A later continuation of that checkpoint chain restored one game texture, uploaded a second and forwarded 143 texture-coordinate pointer calls. Vita3K completed 3,037 indexed draws and 2,893 swaps without a reported graphics backend error. A repeat from the same checkpoint at 12 million dispatches took 71.359 seconds within the 75-second limit. The guest framebuffer and display backbuffer matched at swaps 2,800, 2,850 and 2,890. Each contained a grayscale 12×5 mark whose brightness changed from sample to sample.

An experimental checkpoint format restored both game textures in a fresh Vita3K process. A later run encountered an allocation failure in the startup path. Two consecutive runs with a prototype guest allocator continued from that point and each completed 12 million dispatches in under 58 seconds, with 1,039 swaps and zero reported graphics backend errors per run. The last sampled frames showed the same 12×5 mark. The checkpoint and allocator changes remain under review.

In a new cold run with the prototype allocator, the virtual filesystem recovered its resource mounts after its address checks were extended to cover the new heap. The game opened the bundled font, level index and localization data. Startup completed 12 million dispatches in 49.578 seconds and wrote an experimental checkpoint. A fresh Vita3K process resumed that checkpoint and spent another 12 million dispatches constructing resource objects. A third run reached an untranslated guest function before the first draw on this cold-start path.

Additional AOT entries advanced this cold-start continuation through more audio resource initialization. The subsequent run exposed an invalid thread-lock receiver left in a saved guest object. The experimental host constructor wrote to the original heap only, omitting lock fields allocated in the extended heap. With that write corrected, a fresh run from the original executable image completed 12 million dispatches in 49.563 seconds. It constructed 10 lock objects, completed 161 lock/unlock operations of each kind and reported zero invalid lock receivers. The newly saved startup state contains the initialized lock field. This run reached 44 graphics imports, but produced no texture uploads, draws or display swaps and reported one graphics backend error. Further continuation from the corrected startup state is under way.

The next experimental cold run also corrected the graphics name outputs in the extended guest heap. The game received its framebuffer name and Vita3K reported a complete framebuffer with color and depth attachments. A fresh process restored that state without a graphics backend error. A subsequent startup continuation received 18 glyph drawing requests using the real font data and a bitmap context. It completed 1,307 indexed draws and 932 display swaps, and uploaded one texture without a reported draw or presentation error. The glyph requests had yet to produce pixels, and all captured frames were dark. The glyph rasterizer and font API integration remain under active development.

The frame on the repository home page is from a checkpoint replay. Its 1,000th display swap matched the guest framebuffer pixel for pixel, with 60 nonblack pixels in a 12 × 5 region. A later replay of the corrected framebuffer setup reproduced the same visible pixels.

Current work covers AOT coverage, graphics presentation, audio worker synchronization and fresh-save level startup. Physical Vita performance, memory usage and compatibility require hardware testing.

There is no playable release at this stage. See the [build guide](BUILDING.md) for the diagnostic workflow available on the main branch.
