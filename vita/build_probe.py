#!/usr/bin/env python3
"""Build the data-free Vita SELF and source-only VPK."""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import os
import shutil
import subprocess
import sys
import zipfile

from package_vpk import package


ROOT = Path(__file__).resolve().parent
FLAGS = ("-mthumb", "-march=armv7-a+simd", "-mfloat-abi=hard", "-mfpu=neon")


def tool(sdk: Path, *names: str) -> str:
    for name in names:
        for candidate in (sdk / "bin" / name, sdk / "bin" / f"{name}.exe"):
            if candidate.is_file():
                return str(candidate.resolve())
        found = shutil.which(name)
        if found:
            return str(Path(found).resolve())
    raise FileNotFoundError(f"VitaSDK tool not found: {names}")


def execute(command: list[str], cwd: Path | None = None) -> None:
    result = subprocess.run(command, cwd=cwd, text=True, encoding="utf-8",
                            errors="replace", stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=120, check=False)
    if result.returncode:
        detail = " ".join((result.stdout or "").split())[-1200:]
        raise RuntimeError(f"command failed {result.returncode}: {' '.join(command)}\n{detail}")


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def build(sdk: Path, output: Path, *, graphics: bool = False) -> dict[str, object]:
    sdk = sdk.resolve()
    output = output.resolve()
    if not sdk.is_dir():
        raise FileNotFoundError(f"VitaSDK directory does not exist: {sdk}")
    if output.exists() and any(output.iterdir()):
        raise FileExistsError(f"output directory is not empty: {output}")
    output.mkdir(parents=True, exist_ok=True)
    objects = output / "objects"
    objects.mkdir()
    compiler = tool(sdk, "arm-vita-eabi-gcc")
    include = ["-I", str(sdk / "arm-vita-eabi" / "include")]
    common = [compiler, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic",
              "-DDSMR_VITA_SDK=1", *FLAGS, *include]
    source = ROOT / ("gl_smoke.c" if graphics else "vita_main.c")
    stem = "dsmr-gl-smoke" if graphics else "dsmr-vita-probe"
    title_id = "DMRGL0001" if graphics else "DSMOBILE1"
    title = "Vita Graphics Smoke Test" if graphics else "Dead Space Mobile Restored Vita Probe"
    libraries = ["-lSceProcessmgr_stub"]
    if graphics:
        libraries = [
            "-lvitaGL", "-lvitashark", "-lmathneon", "-lSceGxm_stub",
            "-lSceShaccCgExt", "-lSceShaccCg_stub", "-lSceDisplay_stub",
            "-lSceSysmodule_stub", "-lSceAppMgr_stub", "-lSceCommonDialog_stub",
            "-lSceKernelThreadMgr_stub", "-lSceLibKernel_stub", "-lSceProcessmgr_stub",
            "-lSceIofilemgr_stub", "-lSceKernelDmacMgr_stub", "-ltaihen_stub",
            "-lstdc++", "-lm",
        ]
    object_file = objects / (source.stem + ".o")
    execute([*common, "-c", str(source), "-o", str(object_file)])
    elf = output / (stem + ".elf")
    execute([compiler, *FLAGS, "-Wl,-q", "-o", str(elf), str(object_file), *libraries])
    elf_create = tool(sdk, "vita-elf-create", "vita-create-self")
    fself = tool(sdk, "vita-make-fself")
    mksfo = tool(sdk, "vita-mksfoex")
    velf = output / (stem + ".velf")
    self_file = output / (stem + ".self")
    execute([elf_create, str(elf), str(velf)])
    execute([fself, "-s", "-c", str(velf), str(self_file)])
    param = output / "sce_sys" / "param.sfo"
    param.parent.mkdir()
    execute([mksfo, "-s", f"TITLE_ID={title_id}", title, str(param)])
    vpk = output / (stem + ".vpk")
    package(self_file, param, vpk)
    with zipfile.ZipFile(vpk) as archive:
        entries = sorted(archive.namelist())
    expected = ["eboot.bin", "sce_sys/param.sfo"]
    if entries != expected:
        raise RuntimeError(f"unexpected VPK entries: {entries}")
    report = {
        "sdk": str(sdk),
        "target": "arm-vita-eabi / ARMv7 hard-float",
        "game_data_read": False,
        "entries": entries,
        "vpk": str(vpk),
        "sha256": sha256(vpk),
        "files": {"elf": str(elf), "velf": str(velf), "self": str(self_file),
                  "param_sfo": str(param)},
    }
    (output / "build-report.json").write_text(json.dumps(report, indent=2) + "\n",
                                               encoding="utf-8")
    return report


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", type=Path,
                        default=Path(os.environ["VITASDK"]) if os.environ.get("VITASDK") else None,
                        required=not bool(os.environ.get("VITASDK")))
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--graphics", action="store_true",
                        help="build the standalone vitaGL clear and textured-draw smoke test")
    args = parser.parse_args()
    try:
        print(json.dumps(build(args.sdk, args.output, graphics=args.graphics), ensure_ascii=False, indent=2))
    except (FileExistsError, FileNotFoundError, OSError, RuntimeError, ValueError,
            zipfile.BadZipFile) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

