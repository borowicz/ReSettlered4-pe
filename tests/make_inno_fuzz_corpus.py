#!/usr/bin/env python3
"""Generate a structural PE/Inno corpus without shipping a proprietary installer."""
from __future__ import annotations

import hashlib
import lzma
import pathlib
import struct
import sys
import zlib


def put16(buf: bytearray, offset: int, value: int) -> None:
    struct.pack_into("<H", buf, offset, value)


def put32(buf: bytearray, offset: int, value: int) -> None:
    struct.pack_into("<I", buf, offset, value)


def put64(buf: bytearray, offset: int, value: int) -> None:
    struct.pack_into("<Q", buf, offset, value)


def utf16_string(value: str) -> bytes:
    encoded = value.encode("utf-16le")
    return struct.pack("<I", len(encoded)) + encoded


def add_header_block(payload: bytes, compressed: bool = False) -> bytes:
    # Each <=4096-byte stored piece is preceded by CRC32. The 9-byte block
    # descriptor has a separate CRC over stored-size plus compression flag.
    if compressed:
        filters = [{"id": lzma.FILTER_LZMA1, "dict_size": 1 << 20,
                    "lc": 3, "lp": 0, "pb": 2}]
        stream = lzma.compress(payload, format=lzma.FORMAT_RAW, filters=filters)
        payload = bytes([2 * 5 * 9 + 3]) + struct.pack("<I", 1 << 20) + stream
    pieces = []
    for offset in range(0, len(payload), 4096):
        piece = payload[offset:offset + 4096]
        pieces.append(struct.pack("<I", zlib.crc32(piece)) + piece)
    stored = b"".join(pieces)
    descriptor = struct.pack("<IB", len(stored), int(compressed))
    return struct.pack("<I", zlib.crc32(descriptor)) + descriptor + stored


def pe_prefix(buffer_size: int, section_size: int = 0x800) -> bytearray:
    buf = bytearray(buffer_size)
    buf[:2] = b"MZ"
    put32(buf, 0x3C, 0x80)
    buf[0x80:0x84] = b"PE\0\0"
    put16(buf, 0x84, 0x14C)       # IMAGE_FILE_MACHINE_I386
    put16(buf, 0x86, 1)           # one section
    put16(buf, 0x94, 224)         # PE32 optional header
    opt = 0x98
    put16(buf, opt, 0x10B)
    put32(buf, opt + 92, 16)  # IMAGE_OPTIONAL_HEADER.NumberOfRvaAndSizes
    put32(buf, opt + 96 + 2 * 8, 0x1000)  # resource directory RVA
    section = opt + 224
    put32(buf, section + 8, section_size)   # virtual size
    put32(buf, section + 12, 0x1000)        # virtual address
    put32(buf, section + 16, section_size)  # raw size
    put32(buf, section + 20, 0x400)         # raw file offset
    return buf


def add_resource_and_offset_table(buf: bytearray, headers_offset: int,
                                  data_offset: int) -> None:
    # Resource directory root: RT_RCDATA (10) -> resource id 11111 -> data.
    opt = 0x98
    put32(buf, opt + 96 + 2 * 8 + 4, 0x70)  # complete resource tree + data entry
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
    put32(table, 32, headers_offset)
    put32(table, 36, data_offset)
    put32(table, 40, zlib.crc32(table[:40]))
    buf[0x500:0x500 + len(table)] = table


def pe_without_resource() -> bytes:
    return bytes(pe_prefix(4096, section_size=0x400))


def pe_with_empty_inno_headers() -> bytes:
    headers_offset = 0x800
    data_offset = 0x1200
    buf = pe_prefix(data_offset)
    add_resource_and_offset_table(buf, headers_offset, data_offset)
    version = b"Inno Setup Setup Data (5.6.2) (u)"
    buf[headers_offset:headers_offset + len(version)] = version

    first_header = (b"\0\0\0\0" * 34 +
                    b"\0" * (16 * 4 + 87 + 6))
    blocks = add_header_block(first_header) + add_header_block(b"")
    block_start = headers_offset + 64
    buf[block_start:block_start + len(blocks)] = blocks
    return bytes(buf)


def pe_with_minimal_gog_file(compress_headers: bool = False) -> bytes:
    content = b"fuzz-seed"
    packed = zlib.compress(content)
    digest = hashlib.md5(content).hexdigest()

    check = utf16_string("check_if_install('en-US#')")
    after = utf16_string(f"after_install('{digest}', '{len(packed)}', '{len(content)}')")
    before = utf16_string(f"before_install('{digest}', 'Exe/Fuzz.bin', '1')")

    # The 5.6.2 file entry consists of seven length-prefixed strings, three
    # script strings, 20 fixed bytes, a data-entry location and a 19-byte tail.
    file_entry = (b"\0\0\0\0" * 7 + check + after + before +
                  b"\0" * 20 + struct.pack("<I", 0) + b"\0" * 19)
    counts = [0] * 16
    counts[7] = 1  # one file entry
    counts[8] = 1  # one data entry
    first_header = (b"\0\0\0\0" * 34 + struct.pack("<16I", *counts) +
                    b"\0" * 87 + b"\0" * 6 + file_entry)

    data_entry = bytearray(74)
    put32(data_entry, 8, 0)                # chunk offset relative to data_start
    put64(data_entry, 12, 0)               # offset inside chunk
    put64(data_entry, 20, len(packed))    # packed byte count
    put16(data_entry, 72, 0)              # no unsupported data flags

    headers_offset = 0x800
    data_offset = 0x1200
    buf = pe_prefix(data_offset + 4 + len(packed))
    add_resource_and_offset_table(buf, headers_offset, data_offset)

    version = b"Inno Setup Setup Data (5.6.2) (u)"
    buf[headers_offset:headers_offset + len(version)] = version
    blocks = (add_header_block(first_header, compressed=compress_headers) +
              add_header_block(bytes(data_entry), compressed=compress_headers))
    block_start = headers_offset + 64
    buf[block_start:block_start + len(blocks)] = blocks

    # A supported GOG data part: magic + a complete zlib stream. The parser
    # inflates it in memory and verifies both part and whole-file MD5 values.
    buf[data_offset:data_offset + 4] = b"zlb\x1a"
    buf[data_offset + 4:data_offset + 4 + len(packed)] = packed
    return bytes(buf)


def main() -> None:
    destination = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "build/inno-corpus")
    destination.mkdir(parents=True, exist_ok=True)
    seeds = {
        "empty": b"",
        "dos-mz": b"MZ",
        "pe-truncated": pe_without_resource()[:0x1A0],
        "pe-no-resource": pe_without_resource(),
        "inno-empty-file-list": pe_with_empty_inno_headers(),
        "inno-valid-single-file": pe_with_minimal_gog_file(),
        "inno-valid-single-file-lzma-headers": pe_with_minimal_gog_file(compress_headers=True),
    }
    for name, data in seeds.items():
        (destination / name).write_bytes(data)
    print(f"wrote {len(seeds)} Inno parser seeds to {destination}")


if __name__ == "__main__":
    main()
