#!/usr/bin/env python3
"""Flatten verified ARMv7 Mach-O load segments for an external Vita test run."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import struct


HEADER = struct.Struct("<7I")
LOAD = struct.Struct("<2I")
SEGMENT = struct.Struct("<2I16s8I")


def prepare(manifest_path: Path, output: Path) -> dict[str, object]:
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    binary_path = manifest_path.parent / manifest["executable"]["path"]
    binary = binary_path.read_bytes()
    if len(binary) != manifest["executable"]["size"]:
        raise ValueError("executable size differs from manifest")
    image = manifest["image"]
    magic, cpu, _, kind, count, commands_size, _ = HEADER.unpack_from(binary)
    if (magic, cpu, kind) != (0xFEEDFACE, 12, 2):
        raise ValueError("expected a little-endian ARMv7 Mach-O")
    commands = memoryview(binary)[HEADER.size:HEADER.size + commands_size]
    segments = []
    offset = 0
    for _ in range(count):
        command, size = LOAD.unpack_from(commands, offset)
        if command == 1:
            row = SEGMENT.unpack_from(commands, offset)
            _, _, raw_name, vmaddr, vmsize, fileoff, filesize, *_ = row
            name = raw_name.rstrip(b"\0").decode("ascii")
            if fileoff + filesize > len(binary):
                raise ValueError(f"segment outside executable: {name}")
            if vmsize and vmaddr + vmsize > 0x02000000:
                raise ValueError("flat guest image exceeds 32 MiB probe memory")
            segments.append((name, vmaddr, vmsize, fileoff, filesize))
        offset += size
    if offset != commands_size:
        raise ValueError("load command size mismatch")
    if image["load_address"] != 0x1000:
        raise ValueError("unexpected guest image base")
    size = max(vmaddr + vmsize for _, vmaddr, vmsize, _, _ in segments)
    flat = bytearray(size)
    for name, vmaddr, vmsize, fileoff, filesize in segments:
        if filesize:
            flat[vmaddr:vmaddr + filesize] = binary[fileoff:fileoff + filesize]
        if vmsize > filesize:
            flat[vmaddr + filesize:vmaddr + vmsize] = bytes(vmsize - filesize)
    if output.exists():
        raise FileExistsError(f"output exists: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(flat)
    report = {
        "guest_sha256": manifest["executable"]["sha256"],
        "load_address": image["load_address"],
        "entry": image["entry"],
        "segments": [{"name": name, "vmaddr": vmaddr, "vmsize": vmsize,
                      "file_offset": fileoff, "file_size": filesize}
                     for name, vmaddr, vmsize, fileoff, filesize in segments],
        "bytes": len(flat),
        "output": str(output),
    }
    output.with_suffix(output.suffix + ".json").write_text(
        json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return report


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        print(json.dumps(prepare(args.manifest, args.output), indent=2))
    except (OSError, ValueError, struct.error) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

