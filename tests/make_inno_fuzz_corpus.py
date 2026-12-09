#!/usr/bin/env python3
"""Generate a small structural corpus for the Inno Setup parser fuzzer."""
from __future__ import annotations

import pathlib
import struct
import sys
import zlib


def put16(buf: bytearray, offset: int, value: int) -> None:
    struct.pack_into("<H", buf, offset, value)


def put32(buf: bytearray, offset: int, value: int) -> None:
    struct.pack_into("<I", buf, offset, value)


def add_header_block(payload: bytes) -> bytes:
    # Inno stores each <=4096-byte piece as CRC32 + bytes. The outer
    # 9-byte descriptor has its own CRC over stored-size plus compression flag.
    if payload:
        stored = struct.pack("<I", zlib.crc32(payload)) + payload
    else:
        stored = b""
    descriptor = struct.pack("<IB", len(stored), 0)
    return struct.pack("<I", zlib.crc32(descriptor)) + descriptor + stored


def pe_without_resource() -> bytes:
    buf = bytearray(4096)
    buf[:2] = b"MZ"
    put32(buf, 0x3C, 0x80)
    buf[0x80:0x84] = b"PE\0\0"
    put16(buf, 0x84, 0x14C)       # IMAGE_FILE_MACHINE_I386
    put16(buf, 0x86, 1)           # one section
    put16(buf, 0x94, 224)         # PE32 optional header
    opt = 0x98
    put16(buf, opt, 0x10B)
    put32(buf, opt + 96 + 2 * 8, 0x1000)  # resource directory RVA
    section = opt + 224
    put32(buf, section + 8, 0x400)        # virtual size
    put32(buf, section + 12, 0x1000)     # virtual address
    put32(buf, section + 16, 0x400)     # raw size
    put32(buf, section + 20, 0x400)     # raw file offset
    return bytes(buf)


def pe_with_empty_inno_headers() -> bytes:
    # A structurally valid PE resource tree and Inno offset table whose header
    # blocks describe an empty file/data list. It reaches the GOG entry parser
    # without creating files; find_game_files then rejects the empty game list.
    buf = bytearray(0x1000)
    buf[:2] = b"MZ"
    put32(buf, 0x3C, 0x80)
    buf[0x80:0x84] = b"PE\0\0"
    put16(buf, 0x84, 0x14C)
    put16(buf, 0x86, 1)
    put16(buf, 0x94, 224)
    opt = 0x98
    put16(buf, opt, 0x10B)
    put32(buf, opt + 96 + 2 * 8, 0x1000)
    section = opt + 224
    put32(buf, section + 8, 0x800)
    put32(buf, section + 12, 0x1000)
    put32(buf, section + 16, 0x800)
    put32(buf, section + 20, 0x400)

    # Resource directory root: RT_RCDATA (10) -> resource id 11111 -> data.
    base = 0x400
    put16(buf, base + 14, 1)
    put32(buf, base + 16, 10)
    put32(buf, base + 20, 0x80000020)

    put16(buf, base + 0x20 + 14, 1)
    put32(buf, base + 0x20 + 16, 11111)
    put32(buf, base + 0x20 + 20, 0x80000040)

    put16(buf, base + 0x40 + 14, 1)
    put32(buf, base + 0x40 + 16, 0)
    put32(buf, base + 0x40 + 20, 0x60)

    # IMAGE_RESOURCE_DATA_ENTRY points to the Inno offset table at file 0x500.
    put32(buf, base + 0x60, 0x1100)
    put32(buf, base + 0x64, 44)

    table = bytearray(44)
    table[:12] = bytes([ord("r"), ord("D"), ord("l"), ord("P"), ord("t"), ord("S"),
                        0xCD, 0xE6, 0xD7, 0x7B, 0x0B, 0x2A])
    headers_offset = 0x800
    data_offset = 0x900
    put32(table, 32, headers_offset)
    put32(table, 36, data_offset)
    put32(table, 40, zlib.crc32(table[:40]))
    buf[0x500:0x500 + len(table)] = table

    version = b"Inno Setup Setup Data (5.6.2) (u)"
    buf[headers_offset:headers_offset + len(version)] = version
    cursor = headers_offset + 64

    # 34 length-prefixed empty strings, 16 zero counts, fixed fields and flags.
    first_header = b"\0\0\0\0" * 34 + b"\0" * (16 * 4 + 87 + 6)
    block1 = add_header_block(first_header)
    block2 = add_header_block(b"")
    end = cursor + len(block1) + len(block2)
    if end > len(buf):
        buf.extend(b"\0" * (end - len(buf)))
    buf[cursor:cursor + len(block1)] = block1
    cursor += len(block1)
    buf[cursor:cursor + len(block2)] = block2
    return bytes(buf[:cursor + len(block2)])


def main() -> None:
    destination = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "build/inno-corpus")
    destination.mkdir(parents=True, exist_ok=True)
    seeds = {
        "empty": b"",
        "dos-mz": b"MZ",
        "pe-truncated": pe_without_resource()[:0x1A0],
        "pe-no-resource": pe_without_resource(),
        "inno-empty-file-list": pe_with_empty_inno_headers(),
    }
    for name, data in seeds.items():
        (destination / name).write_bytes(data)
    print(f"wrote {len(seeds)} Inno parser seeds to {destination}")


if __name__ == "__main__":
    main()
