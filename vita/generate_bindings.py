#!/usr/bin/env python3
"""Generate an external C binding table for verified ARMv7 Mach-O stubs."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import struct


HEADER = struct.Struct("<7I")
LOAD = struct.Struct("<2I")
SECTION = struct.Struct("<16s16s9I")


def c_string(value: str) -> str:
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def generate(manifest: Path, output: Path) -> dict[str, object]:
    source = json.loads(manifest.read_text(encoding="utf-8"))
    binary = (manifest.parent / source["executable"]["path"]).read_bytes()
    magic, _, _, _, command_count, command_bytes, _ = HEADER.unpack_from(binary)
    if magic != 0xFEEDFACE:
        raise ValueError("expected a little-endian ARMv7 Mach-O")
    symtab = None
    dysymtab = None
    stubs = []
    cursor = HEADER.size
    commands = memoryview(binary)[cursor:cursor + command_bytes]
    cursor = 0
    for _ in range(command_count):
        command, size = LOAD.unpack_from(commands, cursor)
        row = commands[cursor:cursor + size]
        if command == 2:
            symtab = struct.unpack_from("<6I", row, 0)[2:]
        elif command == 0xB:
            dysymtab = struct.unpack_from("<20I", row, 0)
        elif command == 1:
            nsects = struct.unpack_from("<I", row, 48)[0]
            for index in range(nsects):
                fields = SECTION.unpack_from(row, 56 + index * SECTION.size)
                name, _, address, section_size, _, _, _, _, flags, reserved1, reserved2 = fields
                if flags & 0xff != 8:
                    continue
                stubs.append((address, section_size, reserved1, reserved2))
        cursor += size
    if symtab is None or dysymtab is None or not stubs:
        raise ValueError("Mach-O has no symbol table or PIC stubs")
    symoff, nsyms, stroff, strsize = symtab
    strings = binary[stroff:stroff + strsize]
    indirect_offset = dysymtab[14]
    rows: list[tuple[int, str]] = []
    for address, section_size, first_index, entry_size in stubs:
        if entry_size == 0 or section_size % entry_size:
            raise ValueError("invalid PIC stub entry size")
        for index in range(section_size // entry_size):
            symbol_index = struct.unpack_from(
                "<I", binary, indirect_offset + 4 * (first_index + index)
            )[0]
            if symbol_index >= nsyms:
                continue
            string_index = struct.unpack_from(
                "<I", binary, symoff + symbol_index * 12
            )[0]
            if string_index >= len(strings):
                continue
            end = strings.find(bytes([0]), string_index)
            if end < 0:
                continue
            name = strings[string_index:end].decode("utf-8", "replace")
            rows.append((address + index * entry_size, name))
    rows.sort()
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("w", encoding="utf-8", newline="\n") as stream:
        stream.write('#include "vita_bindings.h"\n\n')
        stream.write("static const DsmrGuestBinding DSMR_BINDINGS[] = {\n")
        for address, name in rows:
            stream.write(f"    {{0x{address:08x}u, {c_string(name)}}},\n")
        stream.write("};\n\n")
        stream.write("const DsmrGuestBinding *dsmr_binding_lookup(uint32_t pc) {\n")
        stream.write("    for (unsigned i = 0; i < sizeof(DSMR_BINDINGS) / sizeof(DSMR_BINDINGS[0]); ++i) {\n")
        stream.write("        if (DSMR_BINDINGS[i].pc == pc) return &DSMR_BINDINGS[i];\n")
        stream.write("    }\n    return 0;\n}\n")
    report = {"guest_sha256": source["executable"]["sha256"],
              "bindings": len(rows), "output": str(output)}
    output.with_suffix(output.suffix + ".json").write_text(
        json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return report


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        print(json.dumps(generate(args.manifest, args.output), indent=2))
    except (OSError, ValueError, struct.error) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

