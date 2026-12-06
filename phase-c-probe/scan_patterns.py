#!/usr/bin/env python3
import argparse
import json
import struct
import sys
from pathlib import Path


def parse_pattern(text):
    result = []
    for part in text.split():
        if part == "??":
            result.append(None)
        else:
            result.append(int(part, 16))
    return result


def find_matches(data, pattern):
    matches = []
    if not pattern or all(byte is None for byte in pattern):
        raise ValueError("pattern must contain at least one fixed byte")
    anchor = next(i for i, byte in enumerate(pattern) if byte is not None)
    start = 0
    while True:
        found = data.find(bytes([pattern[anchor]]), start)
        if found < 0:
            break
        offset = found - anchor
        if offset >= 0 and offset + len(pattern) <= len(data) and all(
            byte is None or data[offset + i] == byte
            for i, byte in enumerate(pattern)
        ):
            matches.append(offset)
        start = found + 1
    return matches


def pe_image_base_and_text(data):
    if data[:2] != b"MZ":
        raise ValueError("not a PE file")
    pe_offset = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_offset:pe_offset + 4] != b"PE\0\0":
        raise ValueError("invalid PE signature")

    machine, number_sections = struct.unpack_from("<HH", data, pe_offset + 4)
    optional_offset = pe_offset + 24
    magic = struct.unpack_from("<H", data, optional_offset)[0]
    if magic == 0x20B:
        image_base = struct.unpack_from("<Q", data, optional_offset + 24)[0]
    elif magic == 0x10B:
        image_base = struct.unpack_from("<I", data, optional_offset + 28)[0]
    else:
        raise ValueError("unsupported PE optional-header format")

    section_table = optional_offset + struct.unpack_from("<H", data, pe_offset + 20)[0]
    section_size = 40
    for i in range(number_sections):
        entry = section_table + i * section_size
        name = data[entry:entry + 8].rstrip(b"\0").decode("ascii", "replace")
        virtual_size, virtual_address = struct.unpack_from("<II", data, entry + 8)
        raw_size, raw_address = struct.unpack_from("<II", data, entry + 16)
        if name == ".text":
            return image_base, data[raw_address:raw_address + raw_size], raw_address, virtual_address
    raise ValueError(".text section not found")


def main():
    parser = argparse.ArgumentParser(description="Scan the Enshrouded PE for Phase C patterns")
    parser.add_argument("exe", type=Path)
    parser.add_argument("--patterns", type=Path, default=Path(__file__).with_name("core_patterns.json"))
    parser.add_argument("--json", action="store_true", help="write machine-readable JSON")
    args = parser.parse_args()

    try:
        data = args.exe.read_bytes()
        image_base, text, raw_address, virtual_address = pe_image_base_and_text(data)
        config = json.loads(args.patterns.read_text(encoding="utf-8"))
    except (OSError, ValueError, json.JSONDecodeError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    results = {}
    failed = False
    for entry in config["patterns"]:
        pattern = parse_pattern(entry["pattern"])
        relative_matches = find_matches(text, pattern)
        absolute_matches = [
            image_base + virtual_address + offset
            for offset in relative_matches
        ]
        status = "unique" if len(relative_matches) == 1 else "missing" if not relative_matches else "ambiguous"
        results[entry["name"]] = {
            "status": status,
            "matches": len(relative_matches),
            "addresses": [f"0x{address:x}" for address in absolute_matches],
            "expected": entry["base_address"],
        }
        if status != "unique":
            failed = True

    if args.json:
        print(json.dumps({"exe": str(args.exe), "image_base": f"0x{image_base:x}", "results": results}, indent=2))
    else:
        print(f"EXE: {args.exe}")
        print(f"Image base: 0x{image_base:x}")
        for name, result in results.items():
            addresses = ", ".join(result["addresses"]) or "-"
            print(f"{name}: {result['status']} ({result['matches']}), {addresses}, expected {result['expected']}")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
