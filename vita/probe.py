#!/usr/bin/env python3
"""Run the data-free host and VitaSDK availability probe."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parent
ALIASES = {
    "gcc": ("arm-vita-eabi-gcc",),
    "g++": ("arm-vita-eabi-g++",),
    "elf_create": ("vita-elf-create", "vita-create-self"),
    "fself": ("vita-make-fself",),
    "mksfo": ("vita-mksfoex",),
    "vpk": ("vita-pack-vpk", "vita-makepkg"),
}


def find(names: tuple[str, ...], sdk: Path | None) -> str | None:
    candidates = list(names)
    if sdk is not None:
        candidates += [str(sdk / "bin" / name) for name in names]
        candidates += [str(sdk / "bin" / f"{name}.exe") for name in names]
    for candidate in candidates:
        found = shutil.which(candidate)
        if found:
            return str(Path(found).resolve())
        path = Path(candidate)
        if path.is_file():
            return str(path.resolve())
    return None


def run(command: list[str], cwd: Path | None = None,
        timeout: int = 120) -> subprocess.CompletedProcess[str]:
    return subprocess.run(command, cwd=cwd, text=True, encoding="utf-8",
                          errors="replace", stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, timeout=timeout,
                          check=False)


def host_probe() -> dict[str, object]:
    cmake = shutil.which("cmake")
    result: dict[str, object] = {"attempted": True, "passed": False,
                                 "detail": "cmake not found"}
    if cmake is None:
        return result
    try:
        with tempfile.TemporaryDirectory(prefix="dsmr-vita-host-") as temp:
            build = Path(temp) / "build"
            configured = run([cmake, "-S", str(ROOT), "-B", str(build),
                              "-DCMAKE_BUILD_TYPE=Release"], timeout=120)
            if configured.returncode != 0:
                result["detail"] = "configure failed"
                return result
            built = run([cmake, "--build", str(build), "--config", "Release"],
                        timeout=120)
            if built.returncode != 0:
                result["detail"] = "build failed"
                return result
            executable = next((candidate for candidate in (
                build / "dsmr_vita_probe_host",
                build / "dsmr_vita_probe_host.exe",
                build / "Release" / "dsmr_vita_probe_host.exe",
            ) if candidate.is_file()), None)
            if executable is None:
                result["detail"] = "host executable missing"
                return result
            launched = run([str(executable)], timeout=15)
            result["passed"] = launched.returncode == 0
            result["detail"] = " ".join((launched.stdout or "").split())[-600:]
    except (OSError, subprocess.SubprocessError) as exc:
        result["detail"] = str(exc)
    return result


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--no-host-smoke", action="store_true")
    args = parser.parse_args()
    sdk_text = os.environ.get("VITASDK")
    sdk = Path(sdk_text).expanduser().resolve() if sdk_text else None
    commands = {key: find(names, sdk) for key, names in ALIASES.items()}
    required = [commands[key] for key in ("gcc", "g++", "elf_create", "fself", "mksfo", "vpk")]
    result = {
        "host": platform.platform(),
        "python": platform.python_version(),
        "VITASDK": str(sdk) if sdk_text else None,
        "commands": commands,
        "toolchain_available": bool(sdk and sdk.is_dir() and all(required)),
        "target": "arm-vita-eabi / ARMv7 hard-float",
        "host_smoke": {"attempted": False, "passed": False, "detail": "disabled"},
        "game_data_read": False,
        "binary_generated": False,
    }
    if not args.no_host_smoke:
        result["host_smoke"] = host_probe()
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 0 if result["host_smoke"]["passed"] or args.no_host_smoke else 1


if __name__ == "__main__":
    raise SystemExit(main())

