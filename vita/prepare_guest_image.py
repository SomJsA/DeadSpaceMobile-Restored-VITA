#!/usr/bin/env python3
"""Flatten verified ARMv7 Mach-O load segments for an external Vita test run."""
from __future__ import annotations

import argparse
from collections import Counter
import json
from pathlib import Path
import struct


HEADER = struct.Struct("<7I")
LOAD = struct.Struct("<2I")
SEGMENT = struct.Struct("<2I16s8I")


def _uleb(data: bytes, cursor: int) -> tuple[int, int]:
    value = 0
    shift = 0
    while cursor < len(data):
        byte = data[cursor]
        cursor += 1
        value |= (byte & 0x7f) << shift
        if byte & 0x80 == 0:
            return value, cursor
        shift += 7
        if shift > 63:
            break
    raise ValueError("invalid ULEB128 in dyld bind stream")


def _sleb(data: bytes, cursor: int) -> tuple[int, int]:
    value = 0
    shift = 0
    byte = 0
    while cursor < len(data):
        byte = data[cursor]
        cursor += 1
        value |= (byte & 0x7f) << shift
        shift += 7
        if byte & 0x80 == 0:
            if shift < 32 and byte & 0x40:
                value |= -1 << shift
            return value, cursor
    raise ValueError("invalid SLEB128 in dyld bind stream")


def _cstr(data: bytes, cursor: int) -> tuple[str, int]:
    end = data.find(b"\0", cursor)
    if end < 0:
        raise ValueError("unterminated symbol in dyld bind stream")
    return data[cursor:end].decode("utf-8", "replace"), end + 1


def _signed_machine_word(value: int) -> int:
    return value - (1 << 64) if value >= (1 << 63) else value


def _apply_internal_binds(flat: bytearray, binary: bytes, segments: list[tuple],
                         symtab: tuple[int, int, int, int], bind: bytes) -> tuple[int, int, dict[str, int]]:
    symoff, nsyms, stroff, strsize = symtab
    strings = binary[stroff:stroff + strsize]
    symbols: dict[str, tuple[int, bool]] = {}
    for index in range(nsyms):
        n_str, n_type, _, n_desc, value = struct.unpack_from("<IBBHI", binary, symoff + index * 12)
        if n_str >= len(strings) or n_type & 0x0e != 0x0e:
            continue
        end = strings.find(bytes([0]), n_str)
        if end < 0:
            continue
        name = strings[n_str:end].decode("utf-8", "replace")
        symbols[name] = (value, bool(n_desc & 0x8))

    segment_index = 0
    segment_offset = 0
    symbol_name = ""
    addend = 0
    pointer_type = True
    cursor = 0
    operations = 0
    internal = external = 0
    external_names: Counter[str] = Counter()

    def bind_one() -> None:
        nonlocal internal, external
        if segment_index >= len(segments):
            raise ValueError("dyld bind segment index outside load commands")
        _, vmaddr, _, _, _ = segments[segment_index]
        address = vmaddr + segment_offset
        if address + 4 > len(flat):
            raise ValueError(f"dyld bind address outside flat guest image: segment={segment_index} offset={segment_offset:#x} address={address:#x} size={len(flat):#x}")
        resolved = symbols.get(symbol_name)
        if resolved is None:
            external += 1
            external_names[symbol_name] += 1
            return
        value, thumb = resolved
        old = struct.unpack_from("<I", flat, address)[0]
        struct.pack_into("<I", flat, address, (value + old + addend) | int(thumb))
        internal += 1

    while cursor < len(bind):
        operations += 1
        if operations > 100000:
            raise ValueError("dyld bind stream exceeded operation limit")
        opcode = bind[cursor]
        cursor += 1
        operation = opcode & 0xf0
        immediate = opcode & 0x0f
        if operation == 0x00:
            break
        if operation in (0x10, 0x20, 0x30):
            if operation == 0x20:
                _, cursor = _uleb(bind, cursor)
            continue
        if operation == 0x40:
            symbol_name, cursor = _cstr(bind, cursor)
        elif operation == 0x50:
            if immediate not in (1, 2, 3):
                raise ValueError("unsupported dyld bind type")
            pointer_type = immediate == 1
        elif operation == 0x60:
            addend, cursor = _sleb(bind, cursor)
        elif operation == 0x70:
            if immediate >= len(segments):
                raise ValueError("dyld bind segment index outside load commands")
            segment_index = immediate
            segment_offset, cursor = _uleb(bind, cursor)
            if segment_offset > 0x10000000:
                raise ValueError(f"dyld bind segment offset exceeds limit: {segment_offset:#x}")
        elif operation == 0x80:
            delta, cursor = _uleb(bind, cursor)
            delta = _signed_machine_word(delta)
            segment_offset += delta
        elif operation == 0x90:
            if not pointer_type:
                external += 1
            else:
                bind_one()
            segment_offset += 4
        elif operation == 0xa0:
            delta, cursor = _uleb(bind, cursor)
            delta = _signed_machine_word(delta)
            if not pointer_type:
                external += 1
            else:
                bind_one()
            segment_offset += delta + 4
        elif operation == 0xb0:
            if not pointer_type:
                external += 1
            else:
                bind_one()
            segment_offset += 4 * (immediate + 1)
        elif operation == 0xc0:
            times, cursor = _uleb(bind, cursor)
            skip, cursor = _uleb(bind, cursor)
            if times > 1000000:
                raise ValueError("dyld bind repeat count exceeds limit")
            if skip > 0x100000:
                raise ValueError(f"dyld bind skip exceeds limit: {skip:#x}")
            for _ in range(times):
                if not pointer_type:
                    external += 1
                else:
                    bind_one()
                segment_offset += skip + 4
        else:
            raise ValueError(f"unsupported dyld bind opcode {operation:#x}")
    return internal, external, dict(external_names.most_common(64))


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
    symtab = None
    bind_range = None
    offset = 0
    for _ in range(count):
        command, size = LOAD.unpack_from(commands, offset)
        if command == 2:
            symtab = struct.unpack_from("<6I", commands, offset)[2:]
        elif command == 0x80000022:
            info = struct.unpack_from("<10I", commands, offset)
            bind_range = (info[4], info[5])
        elif command == 1:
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
    internal_binds = external_binds = 0
    external_symbols: dict[str, int] = {}
    if symtab is not None and bind_range is not None:
        bind_off, bind_size = bind_range
        internal_binds, external_binds, external_symbols = _apply_internal_binds(
            flat, binary, segments, symtab, binary[bind_off:bind_off + bind_size])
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
        "internal_binds": internal_binds,
        "external_binds": external_binds,
        "external_symbols": external_symbols,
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

