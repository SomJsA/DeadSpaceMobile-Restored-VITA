#!/usr/bin/env python3
"""Compile a generated Mobile Restored AOT batch for the Vita ABI.

The input directory is private build output from ``guest_aot/translate.py``.
Only C objects and a JSON receipt are written to the requested external output
directory. The IPA and generated source tree are never copied into the repo.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import os
import shutil
import subprocess


ROOT = Path(__file__).resolve().parent
FLAGS = ("-mthumb", "-march=armv7-a+simd", "-mfloat-abi=hard", "-mfpu=neon")


def tool(sdk: Path, name: str) -> str:
    for candidate in (sdk / "bin" / name, sdk / "bin" / f"{name}.exe"):
        if candidate.is_file():
            return str(candidate.resolve())
    found = shutil.which(name)
    if found:
        return str(Path(found).resolve())
    raise FileNotFoundError(f"missing VitaSDK compiler: {name}")


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(command: list[str]) -> None:
    result = subprocess.run(command, text=True, encoding="utf-8", errors="replace",
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=120, check=False)
    if result.returncode:
        detail = " ".join((result.stdout or "").split())[-1600:]
        raise RuntimeError(f"command failed {result.returncode}: {' '.join(command)}\n{detail}")


def compile_batch(sdk: Path, generated: Path, output: Path) -> dict[str, object]:
    sdk = sdk.resolve()
    generated = generated.resolve()
    output = output.resolve()
    coverage_path = generated / "coverage.json"
    if not coverage_path.is_file():
        raise FileNotFoundError(f"missing generated coverage: {coverage_path}")
    if output.exists() and any(output.iterdir()):
        raise FileExistsError(f"output directory is not empty: {output}")
    coverage = json.loads(coverage_path.read_text(encoding="utf-8"))
    names = coverage.get("generated_sources")
    if not isinstance(names, list) or not names or len(names) != len(set(names)):
        raise ValueError("coverage has no valid generated source list")
    sources = []
    for name in names:
        path = generated / name
        if path.is_symlink() or not path.is_file() or path.suffix != ".c":
            raise ValueError(f"invalid AOT source: {name}")
        sources.append(path)
    output.mkdir(parents=True, exist_ok=True)
    objects = output / "objects"
    objects.mkdir()
    compiler = tool(sdk, "arm-vita-eabi-gcc")
    common = [compiler, "-std=c11", "-O2", "-ffreestanding", "-fno-builtin",
              "-Wall", "-Wextra", "-Werror=return-type", *FLAGS,
              "-I", str(generated), "-I", str(ROOT / "guest_aot"),
              "-I", str(sdk / "arm-vita-eabi" / "include")]
    rows = []
    for source in sources:
        object_file = objects / f"{source.stem}.o"
        run([*common, "-c", str(source), "-o", str(object_file)])
        rows.append({"source": source.name, "source_sha256": digest(source),
                     "object": str(object_file), "object_sha256": digest(object_file),
                     "bytes": object_file.stat().st_size})
    report = {
        "schema": 1,
        "target": "arm-vita-eabi / ARMv7 hard-float",
        "guest_sha256": coverage.get("guest_sha256"),
        "coverage_sha256": digest(coverage_path),
        "source_count": len(rows),
        "objects": rows,
        "game_data_read": False,
    }
    (output / "aot-objects.json").write_text(json.dumps(report, indent=2) + "\n",
                                             encoding="utf-8")
    return report


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", type=Path,
                        default=Path(os.environ["VITASDK"]) if os.environ.get("VITASDK") else None,
                        required=not bool(os.environ.get("VITASDK")))
    parser.add_argument("--generated", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        print(json.dumps(compile_batch(args.sdk, args.generated, args.output),
                         ensure_ascii=False, indent=2))
    except (FileExistsError, FileNotFoundError, OSError, RuntimeError, ValueError) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

