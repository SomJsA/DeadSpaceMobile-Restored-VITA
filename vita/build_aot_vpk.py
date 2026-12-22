#!/usr/bin/env python3
"""Link a compiled AOT batch into a bounded Vita probe VPK."""
from __future__ import annotations

import argparse
from contextlib import nullcontext
import hashlib
import json
from pathlib import Path
import os
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import zipfile

from package_vpk import package
from aot_budget import DAILY, TICK_COUNTER_START


ROOT = Path(__file__).resolve().parent
FLAGS = ("-mthumb", "-march=armv7-a+simd", "-mfloat-abi=hard", "-mfpu=neon")


def tool(sdk: Path, name: str) -> str:
    for candidate in (sdk / "bin" / name, sdk / "bin" / f"{name}.exe"):
        if candidate.is_file():
            return str(candidate.resolve())
    found = shutil.which(name)
    if found:
        return str(Path(found).resolve())
    raise FileNotFoundError(f"missing VitaSDK tool: {name}")


def run(command: list[str]) -> None:
    result = subprocess.run(command, text=True, encoding="utf-8", errors="replace",
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=120, check=False)
    if result.returncode:
        detail = " ".join((result.stdout or "").split())[-1600:]
        raise RuntimeError(f"command failed {result.returncode}: {' '.join(command)}\n{detail}")


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def build(sdk: Path, objects_dir: Path, output: Path,
          bindings: Path | None = None,
          diagnostic_skip_hash: bool = False,
          call_budget: int = DAILY["calls"], tick_budget: int | None = None, *,
          vpk_only: bool = False, trace_pc_ring: bool = False) -> dict[str, object]:
    if not 0 < call_budget <= 0xffffffff:
        raise ValueError("dispatch budget must be a positive 32-bit integer")
    if tick_budget is not None and not 0 < tick_budget <= TICK_COUNTER_START:
        raise ValueError("optional tick budget must be a positive 64-bit integer")
    tick_counter_start = TICK_COUNTER_START if tick_budget is None else tick_budget
    sdk = sdk.resolve()
    objects_dir = objects_dir.resolve()
    output = output.resolve()
    manifest_path = objects_dir / "aot-objects.json"
    if not manifest_path.is_file():
        manifest_path = objects_dir.parent / "aot-objects.json"
    if not manifest_path.is_file():
        raise FileNotFoundError(f"missing object manifest: {manifest_path}")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    object_paths = []
    for item in manifest.get("objects", []):
        path = Path(item["object"])
        if path.parent not in (objects_dir, objects_dir / "objects") or not path.is_file() or digest(path) != item["object_sha256"]:
            raise ValueError(f"object manifest mismatch: {path}")
        object_paths.append(path)
    if not object_paths:
        raise ValueError("object manifest is empty")
    if output.exists() and any(output.iterdir()):
        raise FileExistsError(f"output directory is not empty: {output}")
    output.mkdir(parents=True, exist_ok=True)
    compiler = tool(sdk, "arm-vita-eabi-gcc")
    include = ["-I", str(ROOT / "guest_aot"), "-I", str(sdk / "arm-vita-eabi" / "include")]
    probe_defines = ["-DDSMR_VITA_SDK=1"]
    probe_defines.extend([f"-DDSMR_CALL_BUDGET={call_budget}u", f"-DDSMR_TICK_BUDGET={tick_counter_start}ULL"])
    if diagnostic_skip_hash:
        probe_defines.append("-DDSMR_DIAGNOSTIC_SKIP_HASH=1")
    if trace_pc_ring:
        probe_defines.append("-DDSMR_TRACE_PC_RING=1")
    if bindings is not None:
        bindings = bindings.resolve()
        if bindings.suffix != ".c" or not bindings.is_file():
            raise FileNotFoundError(f"binding source not found: {bindings}")
    vpk = output / "dsmr-aot-probe.vpk"
    # Keep temporary link outputs on the same volume as the requested build.
    with (TemporaryDirectory(dir=output, prefix="link-") if vpk_only
          else nullcontext(output)) as staging:
        staging = Path(staging)
        probe_object = staging / "vita_aot_probe.o"
        run([compiler, "-std=c11", "-O2", "-Wall", "-Wextra", *FLAGS,
             *probe_defines, *include, "-c", str(ROOT / "vita_aot_probe.c"),
             "-o", str(probe_object)])
        link_objects = [str(probe_object)]
        if bindings is not None:
            binding_object = staging / "guest_bindings.o"
            run([compiler, "-std=c11", "-O2", "-Wall", "-Wextra", *FLAGS,
                 *probe_defines, *include, "-I", str(ROOT), "-c",
                 str(bindings), "-o", str(binding_object)])
            link_objects.append(str(binding_object))
        link_objects.extend(str(path) for path in object_paths)
        elf = staging / "dsmr-aot-probe.elf"
        run([compiler, *FLAGS, "-Wl,-q", "-o", str(elf), *link_objects,
             "-lSceProcessmgr_stub", "-lm"])
        velf = staging / "dsmr-aot-probe.velf"
        self_file = staging / "dsmr-aot-probe.self"
        try:
            run([tool(sdk, "vita-elf-create"), str(elf), str(velf)])
        except (OSError, RuntimeError, subprocess.TimeoutExpired) as exc:
            if vpk_only:
                failed_link = output / "failed-link"
                try:
                    failed_link.mkdir()
                    elf.rename(failed_link / elf.name)
                    if velf.is_file():
                        velf.rename(failed_link / velf.name)
                    (failed_link / "failure.txt").write_text(str(exc) + "\n", encoding="utf-8")
                except OSError as preservation_error:
                    print(f"Could not preserve all link diagnostics: {preservation_error}", file=sys.stderr)
            raise
        run([tool(sdk, "vita-make-fself"), "-s", "-c", str(velf), str(self_file)])
        param = staging / "sce_sys" / "param.sfo"
        param.parent.mkdir()
        run([tool(sdk, "vita-mksfoex"), "-s", "TITLE_ID=DSMRAOT1",
             "Dead Space Mobile Restored AOT Probe", str(param)])
        package(self_file, param, vpk)
    with zipfile.ZipFile(vpk) as archive:
        entries = sorted(archive.namelist())
    if entries != ["eboot.bin", "sce_sys/param.sfo"]:
        raise RuntimeError(f"unexpected VPK entries: {entries}")
    report = {
        "schema": 1,
        "target": "arm-vita-eabi / ARMv7 hard-float",
        "aot_objects": len(object_paths),
        "guest_sha256": manifest.get("guest_sha256"),
        "coverage_sha256": manifest.get("coverage_sha256"),
        "bindings": str(bindings) if bindings is not None else None,
        "diagnostic_skip_hash": diagnostic_skip_hash,
        "trace_pc_ring": trace_pc_ring,
        "call_budget": call_budget,
        "tick_budget": tick_budget,
        "tick_counter_start": tick_counter_start,
        "game_data_read": False,
        "entries": entries,
        "vpk": str(vpk),
        "sha256": digest(vpk),
    }
    (output / "build-report.json").write_text(json.dumps(report, indent=2) + "\n",
                                               encoding="utf-8")
    return report


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", type=Path,
                        default=Path(os.environ["VITASDK"]) if os.environ.get("VITASDK") else None,
                        required=not bool(os.environ.get("VITASDK")))
    parser.add_argument("--objects", type=Path, required=True)
    parser.add_argument("--bindings", type=Path)
    parser.add_argument("--diagnostic-skip-hash", action="store_true")
    parser.add_argument("--call-budget", type=int, default=DAILY["calls"])
    parser.add_argument("--tick-budget", type=int,
                        help="optional instruction counter limit for a focused diagnostic")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--vpk-only", action="store_true",
                        help="retain only the VPK and build report on success")
    parser.add_argument("--trace-pc-ring", action="store_true",
                        help="record the last 65536 guest dispatch entries")
    args = parser.parse_args()
    try:
        print(json.dumps(build(args.sdk, args.objects, args.output, args.bindings,
                               args.diagnostic_skip_hash, args.call_budget, args.tick_budget,
                               vpk_only=args.vpk_only, trace_pc_ring=args.trace_pc_ring),
                         ensure_ascii=False, indent=2))
    except (OSError, RuntimeError, subprocess.TimeoutExpired, ValueError,
            zipfile.BadZipFile) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

