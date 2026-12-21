# Dead Space Mobile: Restored · Vita

This repository is the Vita port for `SomJsA/DeadSpaceMobile-Restored`.
It is maintained separately from the Dead Space 2 Vita experiments and from
the Android, iOS, Windows, and desktop source repositories.

The port uses the public iOS 1.3.34 ARMv7 AOT pipeline from
`SomJsA/DeadSpaceLegacy-iOS`. The Vita target is `arm-vita-eabi` and the
runtime is built around VitaSDK and Vita3K. Game data, IPA files, generated
game translation units, saves, keys, shader modules, and emulator evidence
remain outside Git.

## Current stage

The main branch contains the AOT and Vita packaging pipeline, an early game
startup probe, and a bounded Windows Vita3K runner. Experimental runtime
builds have advanced through static initialization, save serialization and
localized string loading. See [development status](docs/VITA-PORT-STATUS.md)
for the current test results and integration boundaries.

The actual game acceptance condition is a real game entry, resource reads from
the user data directory, a valid game-rendered frame, input, audio, and clean
save storage in one bounded run. A platform or synthetic frame probe does not
count as game playability.

## Toolchain

The reproducible local paths used during development are:

- VitaSDK at `F:\VitaSDK`
- Vita3K at `F:\Vita3K-install\app\Vita3K.exe`
- Read-only iOS source checkout at `F:\DeadSpaceMobile-Restored-ios-source`
- Read-only Android source checkout at `F:\DeadSpaceMobile-Restored-android-source`

Build output belongs in a fresh directory outside this repository.

```powershell
Set-Location -LiteralPath 'F:\DeadSpaceMobile-Restored-VITA'
$env:VITASDK = 'F:\VitaSDK'
python -B vita\probe.py
python -B vita\build_probe.py --sdk $env:VITASDK --output 'F:\VitaSDK-install\deadspace-mobile-vita-probe'
```

The probe never searches for or opens game data. The package verifier accepts
only `eboot.bin` and `sce_sys/param.sfo` in a VPK.

### Bounded Vita3K runs on Windows

With `psutil` installed, pass the Vita3K executable, a local config template
containing `pref-path`, and a fresh state directory outside the repository.

```powershell
python -B vita\run_vita3k.py --vita3k $vita3k --vpk $vpk --state $runDir `
  --config-template $config --guest-memory $guestMemory --timeout 30
```

The runner copies inputs into the isolated state and records the VPK hash,
the emulator exit code, sampled process-tree memory, and probe counters in
`run-report.json`. The runner exits with code 2 after a timeout or if process
cleanup could not be confirmed. Check `exit_code` and `probe` in the report for
the guest outcome. For a readback run, use a new state directory and pass the
previously generated save with `--seed-file DEST=SOURCE`. Set `DEST` to its
relative path under `ux0/data/DeadSpaceMobileRestored`. The report records each
seed's SHA-256 before launch.

For repeatable AOT diagnostics, `vita/run_aot_tier.py` builds and runs with
matching dispatch, instruction tick, and emulator time limits. Pass the
external object manifest directory and generated binding source explicitly.

| Tier | Dispatches | Ticks | Process timeout |
| --- | ---: | ---: | ---: |
| `daily` (default) | 7,000,000 | 8,000,000 | 40 s |
| `milestone` | 12,000,000 | 14,000,000 | 75 s |

```powershell
python -B vita\run_aot_tier.py --tier daily --sdk $env:VITASDK `
  --objects $objects --bindings $bindings --build-output $buildDir `
  --vita3k $vita3k --state $runDir --config-template $config `
  --guest-memory $guestMemory --resource-cache $publishedCache
```

`--resource-cache` is an optional prepared `published` directory without
mutable save data. Resources are copied into each isolated state. The report
records the selected budget, budget exhaustion, and separate process and
cleanup times. These limits are test boundaries. Hardware performance
calibration requires measurements on Vita.

## Source and data boundary

The port may copy public source code and build scripts needed for the Vita
target. It does not commit original game assets, IPA/APK/marker files, private
translation output, saves, signing material, or device captures.

