#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Generate an original SNES test scene and its matching preview profile."""

import argparse
import hashlib
import json
from pathlib import Path


def store(code, address, value):
    lo, hi = address & 255, address >> 8
    code.extend((0xA9, value, 0x8D, lo, hi) if value else (0x9C, lo, hi))


def dma_to_vram(code, source, vram_word, count, *, interleaved=True, high_byte=False):
    for address, value in (
        (0x2115, 0x80 if interleaved or high_byte else 0), (0x2116, vram_word & 255), (0x2117, vram_word >> 8),
        (0x4300, int(interleaved)), (0x4301, 0x19 if high_byte else 0x18),
        (0x4302, source & 255), (0x4303, source >> 8),
        (0x4304, 0), (0x4305, count & 255), (0x4306, count >> 8), (0x420B, 1),
    ):
        store(code, address, value)


def tile(pixel):
    return bytes(
        sum(((pixel(x, y) >> plane) & 1) << (7 - x) for x in range(8))
        for y in range(8) for plane in range(2)
    )


def load_palette(code, colors):
    for index, r, g, b in colors:
        rgb = r | (g << 5) | (b << 10)
        store(code, 0x2121, index)
        store(code, 0x2122, rgb & 255)
        store(code, 0x2122, rgb >> 8)


def build_mode0_rom():
    # The back plane is teal and the foreground has transparent corners and warm panels.
    pattern = (
        bytes(16)
        + tile(lambda x, y: 1 if (x, y) == (2, 3) else 2 + ((x + y) & 1))
        + tile(lambda x, y: 0 if x == 0 or y == 0 else 3 if x == 1 or y == 1 else 1 + ((x + y) % 3 == 0))
    ).ljust(128, b"\0")
    # The OBJ uses character 4 in the same VRAM bank. Its upper two bitplanes are zero.
    pattern += tile(lambda x, y: 0 if abs(2 * x - 7) + abs(2 * y - 7) > 10 else 1 + ((x + y) & 1)) + bytes(16)
    front_map = bytes(
        value
        for y in range(32) for x in range(32)
        for value in (2 if 7 <= x < 25 and 7 <= y < 22 and ((x + y) % 5 != 0) else 0, 0)
    )
    back_map = bytes((1, 0)) * (32 * 32)

    code = bytearray((0x78, 0x18, 0xFB))  # SEI; CLC; XCE
    for address, value in (
        (0x2100, 0x80), (0x2105, 0), (0x2107, 4), (0x2108, 8),
        (0x210B, 0), (0x2101, 0), (0x2133, 0),
    ):
        store(code, address, value)
    dma_to_vram(code, 0x8200, 0, len(pattern))
    dma_to_vram(code, 0x9000, 0x0400, len(front_map))
    dma_to_vram(code, 0x9800, 0x0800, len(back_map))

    load_palette(code, (
        (0, 3, 6, 10), (1, 31, 31, 0), (2, 31, 16, 4), (3, 20, 7, 1),
        (33, 0, 31, 31), (34, 0, 8, 13), (35, 2, 16, 19), (129, 31, 31, 31), (130, 31, 8, 24),
    ))
    for reg in (0x210D, 0x210E, 0x210F, 0x2110):
        store(code, reg, 0)
        store(code, reg, 0)
    store(code, 0x2102, 0)
    store(code, 0x2103, 0)
    for value in (124, 91, 4, 0x30):
        store(code, 0x2104, value)
    store(code, 0x212C, 0x13)
    return pack_rom(code, ((0x200, pattern), (0x1000, front_map), (0x1800, back_map)), b"SNES2DHD M2 DEMO")


MODE7_REGISTERS = {
    "hoffset": (0x210D, 0, 32), "voffset": (0x210E, 0, 32),
    "a": (0x211B, 192, 128), "b": (0x211C, 0, 128),
    "c": (0x211D, 0, 128), "d": (0x211E, 192, 128),
    "hcenter": (0x211F, 0, 64), "vcenter": (0x2120, 0, 64),
}


def build_mode7_rom(raster=None, motion=False, split=None):
    # Make a two-color checker with a bright grid, using the Mode 7 low/high VRAM byte lanes.
    floor = bytes(3 if x == 0 or y == 0 else index for index in (1, 2) for y in range(8) for x in range(8))
    floor_map = bytes(((x // 4) + (y // 4)) & 1 for y in range(128) for x in range(128))
    code = bytearray((0x78, 0x18, 0xFB))
    store(code, 0x2100, 0x80)
    store(code, 0x2105, 0 if split == "horizon" else 7)
    dma_to_vram(code, 0x9000, 0, len(floor_map), interleaved=False)
    dma_to_vram(code, 0x8200, 0, len(floor), interleaved=False, high_byte=True)
    load_palette(code, ((0, 1, 3, 6), (1, 3, 12, 13), (2, 1, 7, 10), (3, 10, 24, 22)))
    for address, value, _ in MODE7_REGISTERS.values():
        if not raster and not motion and not split and address in (0x211B, 0x211E):
            value = 256
        store(code, address, value & 255)
        store(code, address, value >> 8)
    store(code, 0x212C, 2 if split == "horizon" else 1)
    payloads = [(0x200, floor), (0x1000, floor_map)]
    if raster:
        address, initial, changed = MODE7_REGISTERS["a" if raster == "unchanged" else raster]
        if raster == "unchanged":
            changed = initial
        # Channel 1 writes both bytes to one port, once at each 64-line boundary.
        table = bytes((64, initial & 255, initial >> 8, 64, changed & 255, changed >> 8, 0))
        payloads.append((0x5000, table))
        for register, value in ((0x4310, 2), (0x4311, address & 255), (0x4312, 0),
                                (0x4313, 0xD0), (0x4314, 0), (0x420C, 2)):
            store(code, register, value)
    elif split == "horizon":
        # Top 64 scanlines in Mode 0 (BG2 sky), bottom scanlines in Mode 7 (BG1 ground).
        payloads.append((0x5000, bytes((64, 0, 64, 7, 0))))
        payloads.append((0x5020, bytes((64, 2, 64, 1, 0))))
        for register, value in ((0x4310, 0), (0x4311, 0x05), (0x4312, 0x00), (0x4313, 0xD0), (0x4314, 0),
                                (0x4320, 0), (0x4321, 0x2C), (0x4322, 0x20), (0x4323, 0xD0), (0x4324, 0),
                                (0x420C, 6)):
            store(code, register, value)
    elif split == "exit":
        # Top 64 scanlines in Mode 7, then exit to Mode 0 mid-frame (must be rejected).
        payloads.append((0x5000, bytes((64, 7, 64, 0, 0))))
        for register, value in ((0x4310, 0), (0x4311, 0x05), (0x4312, 0x00), (0x4313, 0xD0), (0x4314, 0),
                                (0x420C, 2)):
            store(code, register, value)
    # Change scroll only in VBlank, so each visible frame still has one transform.
    if motion:
        loop = bytes((0xAD, 0x12, 0x42, 0x10, 0xFB,  # wait for VBlank
                      0xE6, 0x00, 0xA5, 0x00, 0x8D, 0x0D, 0x21, 0x9C, 0x0D, 0x21,
                      0xAD, 0x12, 0x42, 0x30, 0xFB, 0x80, 0xEA))
    elif split == "horizon":
        # Toggle Mode 7 tilemap entry (0,0) in VBlank to verify Mode 7 map cache refreshes across frames.
        loop = bytes((0xAD, 0x12, 0x42, 0x10, 0xFB,
                      0xE6, 0x00, 0xA5, 0x00, 0x29, 0x01,
                      0x9C, 0x15, 0x21, 0x9C, 0x16, 0x21, 0x9C, 0x17, 0x21, 0x8D, 0x18, 0x21,
                      0xAD, 0x12, 0x42, 0x30, 0xFB, 0x80, 0xE2))
    else:
        loop = None
    return pack_rom(code, payloads, b"SNES2DHD M2 MODE 7", loop=loop)


def pack_rom(code, payloads, title, *, loop=None):
    store(code, 0x2100, 0x0F)
    code.extend(loop if loop else (0x80, 0xFE))  # BRA -2
    assert len(code) <= 0x200

    rom = bytearray(b"\xff" * 32768)
    rom[:len(code)] = code
    for start, data in payloads:
        rom[start:start + len(data)] = data
    rom[0x7FC0:0x7FD5] = title.ljust(21, b" ")
    rom[0x7FD5:0x7FE0] = bytes((0x20, 0, 5, 0, 1, 0, 0, 0xFF, 0xFF, 0, 0))
    rom[0x7FE0:0x8000] = b"\x00\x80" * 16
    checksum = sum(rom) & 65535
    rom[0x7FDC:0x7FE0] = (checksum ^ 65535).to_bytes(2, "little") + checksum.to_bytes(2, "little")
    return bytes(rom)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path)
    parser.add_argument("profile", type=Path)
    parser.add_argument("--mode7", action="store_true", help="generate the Mode 7 floor instead")
    variant = parser.add_mutually_exclusive_group()
    variant.add_argument("--mode7-raster", choices=(*MODE7_REGISTERS, "unchanged"),
                         help="change this Mode 7 register after 64 lines (or rewrite its initial value)")
    variant.add_argument("--mode7-motion", action="store_true", help="change Mode 7 scroll between frames")
    variant.add_argument("--mode7-split", choices=("horizon", "exit"),
                         help="switch between Mode 0 and Mode 7 at scanline 64")
    args = parser.parse_args()
    mode7 = args.mode7 or args.mode7_raster or args.mode7_motion or args.mode7_split
    rom = build_mode7_rom(args.mode7_raster, args.mode7_motion, args.mode7_split) if mode7 else build_mode0_rom()
    profile = {
        "schema_version": 1,
        "game_id": "snes2dhd-synthetic-mode7" if mode7 else "snes2dhd-synthetic-preview",
        "rom_sha256": [hashlib.sha256(rom).hexdigest()],
        "scenes": [{
            "id": "preview",
            "camera": {"fov_deg": 42, "pitch_deg": 16, "distance": 2.8},
            "light": {"ambient": 0.78, "bloom": 0.18, "dof": 0.16},
            "layers": [
                {"layer": 0, "mode": "flat", "depth": 0.05, "tilt_deg": 12},
                {"layer": 1, "mode": "flat", "depth": 0.35, "tilt_deg": 22},
            ],
        }],
    }
    args.rom.write_bytes(rom)
    args.profile.write_text(json.dumps(profile, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
