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

The repository started empty. The first milestone is a data-free AOT and Vita
packaging probe. It must compile a small ARMv7/Thumb fixture through the same
translator ABI used by the game, create a SELF and a VPK, and run to a clean
exit in Vita3K. The next milestone accepts a user-provided 1.3.34 IPA, prepares
the verified ARMv7 Mach-O input, and links generated AOT units into a Vita host.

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

## Source and data boundary

The port may copy public source code and build scripts needed for the Vita
target. It does not commit original game assets, IPA/APK/marker files, private
translation output, saves, signing material, or device captures.

