#!/usr/bin/env python3
"""Create a source-only Vita VPK with a strict two-file allowlist."""
from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import time
import zipfile


def _timestamp() -> tuple[int, int, int, int, int, int]:
    raw = os.environ.get("SOURCE_DATE_EPOCH")
    try:
        value = max(315532800, int(raw)) if raw else time.time()
    except (TypeError, ValueError, OverflowError):
        value = time.time()
    return time.gmtime(value)[:6]


def package(eboot: Path, param_sfo: Path, output: Path) -> str:
    if eboot.suffix.lower() not in {".self", ".velf"} or not eboot.is_file():
        raise FileNotFoundError(f"missing Vita SELF or VELF: {eboot}")
    if param_sfo.suffix.lower() != ".sfo" or not param_sfo.is_file():
        raise FileNotFoundError(f"missing param.sfo: {param_sfo}")
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_suffix(output.suffix + ".tmp")
    stamp = _timestamp()
    try:
        with zipfile.ZipFile(temporary, "w", compression=zipfile.ZIP_STORED,
                             allowZip64=False) as archive:
            for source, name in ((param_sfo, "sce_sys/param.sfo"),
                                 (eboot, "eboot.bin")):
                info = zipfile.ZipInfo(name, stamp)
                info.compress_type = zipfile.ZIP_STORED
                info.external_attr = 0o100644 << 16
                with source.open("rb") as stream, archive.open(info, "w") as target:
                    shutil.copyfileobj(stream, target, length=1024 * 1024)
        temporary.replace(output)
    finally:
        if temporary.exists():
            temporary.unlink()
    digest = hashlib.sha256(output.read_bytes()).hexdigest()
    print(f"vpk={output}")
    print(f"sha256={digest}")
    print("entries=eboot.bin,sce_sys/param.sfo")
    return digest


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--eboot", type=Path, required=True)
    parser.add_argument("--param-sfo", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        package(args.eboot, args.param_sfo, args.output)
    except (OSError, ValueError, zipfile.BadZipFile) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

