#!/usr/bin/env python3
"""Compile a generated Mobile Restored AOT batch for the Vita ABI.

The input directory is private build output from ``guest_aot/translate.py``.
Only C objects and a JSON receipt are written to the requested external output
directory. The IPA and generated source tree are never copied into the repo.
"""
from __future__ import annotations

import argparse
import errno
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from typing import BinaryIO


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


def digest_stream(stream: BinaryIO) -> str:
    checksum = hashlib.sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        checksum.update(block)
    return checksum.hexdigest()


def digest(path: Path) -> str:
    with path.open("rb") as stream:
        return digest_stream(stream)


def compiler_context(compiler: str, flags: list[str], timeout: int) -> dict[str, object]:
    hashes = {"gcc": digest(Path(compiler))}
    for name in ("cc1", "as"):
        program = subprocess.check_output(
            [compiler, f"-print-prog-name={name}"], text=True, timeout=timeout,
        ).strip()
        hashes[name] = digest(Path(shutil.which(program) or program))
    return {"tools": hashes, "flags": flags}


def preprocessed_digest(command: list[str], output: Path, timeout: int) -> str:
    # Avoid retaining a second copy of the generated batch or loading it into RAM.
    with tempfile.TemporaryFile(dir=output) as stream:
        subprocess.run(command, stdout=stream, check=True, timeout=timeout)
        stream.seek(0)
        return digest_stream(stream)


def run(command: list[str], timeout: int = 600) -> None:
    result = subprocess.run(command, text=True, encoding="utf-8", errors="replace",
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=timeout, check=False)
    if result.returncode:
        detail = " ".join((result.stdout or "").split())[-1600:]
        raise RuntimeError(f"command failed {result.returncode}: {' '.join(command)}\n{detail}")


def compile_batch(sdk: Path, generated: Path, output: Path,
                  compile_timeout: int = 600,
                  previous: Path | None = None,
                  opt_level: str = "O2") -> dict[str, object]:
    sdk = sdk.resolve()
    generated = generated.resolve()
    output = output.resolve()
    coverage_path = generated / "coverage.json"
    if not coverage_path.is_file():
        raise FileNotFoundError(f"missing generated coverage: {coverage_path}")
    if output.exists() and any(output.iterdir()):
        raise FileExistsError(f"output directory is not empty: {output}")
    compiler = tool(sdk, "arm-vita-eabi-gcc")
    flags = ["-std=c11", f"-{opt_level}", "-ffreestanding", "-fno-builtin",
             "-Wall", "-Wextra", "-Werror=return-type", *FLAGS]
    context = compiler_context(compiler, flags, compile_timeout)
    reusable: dict[str, dict[str, object]] = {}
    if previous is not None:
        previous = previous.resolve()
        if previous == output:
            raise ValueError("previous object directory and output must differ")
        try:
            receipt = (previous / "aot-objects.json").read_text(encoding="utf-8")
        except FileNotFoundError:
            receipt = (previous / "aot-objects.partial.json").read_text(encoding="utf-8")
        previous_manifest = json.loads(receipt)
        if previous_manifest.get("compiler_context") == context:
            for row in previous_manifest.get("objects", []):
                old_path = Path(row["object"]).resolve()
                if old_path.parent not in (previous, previous / "objects"):
                    raise ValueError(f"previous object leaves its directory: {old_path}")
                reusable[row["source"]] = row
    coverage = json.loads(coverage_path.read_text(encoding="utf-8"))
    names = coverage.get("generated_sources")
    if (not isinstance(names, list) or not names
            or not all(isinstance(name, str) and Path(name).name == name for name in names)
            or len(names) != len({name.casefold() for name in names})):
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
    common = [compiler, *flags,
              "-I", str(generated), "-I", str(ROOT / "guest_aot"),
              "-I", str(sdk / "arm-vita-eabi" / "include")]
    rows = []
    compiled: list[str] = []
    reused: list[str] = []
    report = {
        "schema": 1,
        "target": "arm-vita-eabi / ARMv7 hard-float",
        "guest_sha256": coverage.get("guest_sha256"),
        "coverage_sha256": digest(coverage_path),
        "source_count": len(sources),
        "compiled": compiled,
        "reused": reused,
        "opt_level": opt_level,
        "compiler_context": context,
        "objects": rows,
        "game_data_read": False,
    }
    checkpoint = output / "aot-objects.partial.json"
    pending = checkpoint.with_suffix(".tmp")
    for source in sources:
        object_file = objects / f"{source.stem}.o"
        source_hash = digest(source)
        preprocessed_hash = preprocessed_digest(
            [*common, "-E", "-P", str(source)], output, compile_timeout,
        )
        old = reusable.get(source.name)
        old_path = Path(old["object"]).resolve() if old is not None else None
        if (old is not None and old_path is not None and old.get("source_sha256") == source_hash
                and old.get("preprocessed_sha256") == preprocessed_hash
                and old_path.is_file() and digest(old_path) == old.get("object_sha256")):
            try:
                os.link(old_path, object_file)
            except OSError as exc:
                if exc.errno not in (errno.EXDEV, errno.ENOTSUP, errno.EACCES, errno.EPERM):
                    raise
                with old_path.open("rb") as old_stream, object_file.open("xb") as new_stream:
                    shutil.copyfileobj(old_stream, new_stream)
            reused.append(source.name)
        else:
            run([*common, "-c", str(source), "-o", str(object_file)], timeout=compile_timeout)
            compiled.append(source.name)
        rows.append({"source": source.name, "source_sha256": source_hash,
                     "preprocessed_sha256": preprocessed_hash,
                     "object": str(object_file), "object_sha256": digest(object_file),
                     "bytes": object_file.stat().st_size})
        # Publish only completed objects. An interrupted write leaves the last
        # complete checkpoint readable and does not make the batch linkable.
        pending.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        pending.replace(checkpoint)
    checkpoint.replace(output / "aot-objects.json")
    return report


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", type=Path,
                        default=Path(os.environ["VITASDK"]) if os.environ.get("VITASDK") else None,
                        required=not bool(os.environ.get("VITASDK")))
    parser.add_argument("--generated", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--compile-timeout", type=int, default=600,
                        help="per-translation-unit compiler timeout in seconds")
    parser.add_argument("--previous", type=Path,
                        help="reuse verified objects from a completed or interrupted batch")
    parser.add_argument("--opt-level", choices=("O0", "O1", "O2", "Os"), default="O2",
                        help="GCC optimization level for the batch")
    args = parser.parse_args()
    try:
        if args.compile_timeout <= 0:
            raise ValueError("compile timeout must be positive")
        print(json.dumps(compile_batch(args.sdk, args.generated, args.output,
                                       args.compile_timeout, args.previous, args.opt_level),
                         ensure_ascii=False, indent=2))
    except (FileExistsError, FileNotFoundError, OSError, RuntimeError, ValueError,
            subprocess.SubprocessError) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
