# Building and testing on Windows

## Requirements

- Python 3.10 or later, CMake and a host C compiler.
- [VitaSDK](https://vitasdk.org/) with the `arm-vita-eabi` compiler and Vita packaging tools.
- [Vita3K](https://vita3k.org/) for emulator tests and a local configuration template containing `pref-path`.
- Python packages `capstone` and `psutil`.

Run the commands from the repository root. Choose an unused output directory outside the checkout. Set the following paths for your local installation.

```powershell
python -m pip install capstone psutil
$env:VITASDK = Read-Host 'VitaSDK directory'
$vita3k = Read-Host 'Vita3K executable'
$config = Read-Host 'Vita3K configuration template'
$work = Read-Host 'External work directory'
New-Item -ItemType Directory -Path $work -Force | Out-Null
```

## Smoke test without game data

```powershell
python -B vita\probe.py
python -B vita\build_probe.py --sdk $env:VITASDK --output (Join-Path $work 'probe')
```

The probe checks the toolchain and packages a minimal Vita executable. It does not require any game input. The VPK contains `eboot.bin` and `sce_sys/param.sfo`.

### Graphics smoke test

Install a vitaGL build with Vita3K support and its dependencies into VitaSDK. The test uses a locally provisioned `libshacccg.suprx`. In a separate copy of your Vita3K configuration template, set `backend-renderer: OpenGL`, `disable-surface-sync: false`, and `async-pipeline-compilation: false`.

```powershell
$graphicsConfig = Read-Host 'Vita3K configuration with surface synchronization enabled'
$shaderCompiler = Read-Host 'Path to your local libshacccg.suprx'
$graphicsBuild = Join-Path $work 'graphics-build'
$graphicsState = Join-Path $work 'graphics-state'
python -B vita\build_probe.py --sdk $env:VITASDK --graphics --output $graphicsBuild
python -B vita\run_vita3k.py --vita3k $vita3k --vpk (Join-Path $graphicsBuild 'dsmr-gl-smoke.vpk') `
  --state $graphicsState --config-template $graphicsConfig --timeout 25 `
  --seed-file "ur0/data/libshacccg.suprx=$shaderCompiler"
Get-Content (Join-Path $graphicsState 'ux0/data/dsmr-gl-smoke.txt')
```

The sample passes when its report starts with `pass=1 pixels_ok=1 gl_error=0x0000` and `run-report.json` reports no timeout or remaining processes. The sample checks the clear color at nine points, the textured triangle at the center and the unchanged background at the other eight points. These checks use synthetic pixels and require no guest image or game resources.

## Experimental game startup

Use your own supported iOS 1.3.34 ARMv7 game input. The input verifier checks its executable, bundle and architecture before translation. The supported Mach-O has bundle ID `com.ea.deadspace.bv`, size 18,428,848 bytes and executable SHA-256 `4732db2574300a5407b783c72e0caa6002e961441379cbb86ef5780fa06d36f0`. Generated files must stay in the external work directory. The following example builds a bounded startup probe from the current development source.

```powershell
$ipa = Read-Host 'Path to your own compatible IPA'
$inputDir = Join-Path $work 'input'
$manifest = Join-Path $inputDir 'aot-input.json'
$generated = Join-Path $work 'generated'
$objects = Join-Path $work 'objects'
$bindings = Join-Path $work 'bindings.c'
$guestMemory = Join-Path $work 'guest-memory.bin'

python -B vita\prepare_aot_input.py --ipa $ipa --output $inputDir
python -B vita\guest_aot\translate.py --input $manifest --output $generated --limit 100000
python -B vita\generate_bindings.py --manifest $manifest --output $bindings
python -B vita\prepare_guest_image.py --manifest $manifest --output $guestMemory
python -B vita\compile_aot.py --sdk $env:VITASDK --generated $generated --output $objects
```

If the object build is interrupted after writing a checkpoint, rerun `compile_aot.py` with the interrupted directory as `--previous` and choose a new `--output` directory. The compiler verifies reusable objects, source, headers and compiler settings before linking them into the new directory. Pass the completed directory to the runner once `aot-objects.json` exists.

Use a fresh output and emulator state directory for each run.

```powershell
python -B vita\run_aot_tier.py --tier daily --sdk $env:VITASDK `
  --objects $objects --bindings $bindings --build-output (Join-Path $work 'aot-build') `
  --vita3k $vita3k --state (Join-Path $work 'aot-state') --config-template $config `
  --guest-memory $guestMemory
```

For a game startup or rendering test, pass `--resource-cache` with the path to your locally prepared `published` directory. For the English startup path, check that it contains `data/level_index.sb`, `fonts/RussellSquare.ttf` and `stringdata/ENG_US/deadspace_iphone.bin`. Keep mutable save data out of the input cache and all resources outside Git.

The runner records the staged file count under `resources` in `run-report.json`. A probe can create a `published/var` save directory even when no source resources were staged. If startup stops while loading fonts or layouts, check the resource count and emulator log for missing files before diagnosing guest code.

| Test tier | Dispatch limit | Emulator process deadline |
| --- | ---: | ---: |
| `daily` (default) | 7,000,000 | 40 s |
| `milestone` | 12,000,000 | 75 s |

Both tiers report guest ticks consumed using the AOT instruction counter. The builder also accepts `--tick-budget` for a specific short diagnostic when an instruction-count stop is needed.

The runner stages independent input copies and contains the emulator process tree in a Windows Job Object. `run-report.json` records the package hash, exit code, process and cleanup times, memory samples, probe counters and budget exhaustion. Exit code 2 flags timeout or unconfirmed cleanup. For the guest outcome, inspect `exit_code` and `probe` in the report. These diagnostic limits do not model real Vita performance.

Add `--vpk-only` to `run_aot_tier.py` or `build_aot_vpk.py` for repeated runs. A successful build keeps the VPK and `build-report.json`. If `vita-elf-create` fails, the build keeps the linked ELF, any partial VELF and the error in `failed-link/`. Omit `--vpk-only` when you need the other intermediates for debugging.

Add `--trace-pc-ring` to either builder to save up to 65,536 recent guest dispatch entries when the probe exits. The local `aot-pc-ring.txt` lists the dispatch number and the guest PC, LR and CPSR in hexadecimal, ordered oldest first. The trace records dispatch boundaries. A single dispatch can execute several guest instructions. A host timeout can stop the probe before it writes the trace.

## Running unit tests

```powershell
python -B -m unittest discover -s vita -p 'test_*.py' -q
python -B -m unittest discover -s vita\guest_aot -p 'test_*.py' -q
```

The Windows process containment tests exercise actual child processes. The standalone C font metrics and CoreGraphics provider tests use synthetic font data and can be built and run with a host compiler.

```powershell
cmake -S vita -B (Join-Path $work 'host-font-tests')
cmake --build (Join-Path $work 'host-font-tests') --config Release
ctest --test-dir (Join-Path $work 'host-font-tests') -C Release --output-on-failure
```

Test reports and emulator states should stay local.
