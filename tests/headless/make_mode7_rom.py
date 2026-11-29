#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Write synthetic 32 KiB Mode 7 LoROM test programs for headless HD tests."""

import sys
from pathlib import Path

VARIANTS = ("flat", "hdma", "hdma-nonmono", "mosaic", "hdma-grad-win")


def st(code: bytearray, addr: int, val: int) -> None:
    lo, hi = addr & 0xFF, (addr >> 8) & 0xFF
    code += bytes([0x9C, lo, hi]) if val == 0 else bytes([0xA9, val & 0xFF, 0x8D, lo, hi])


def st16(code: bytearray, addr: int, val: int) -> None:
    st(code, addr, val & 0xFF); st(code, addr, (val >> 8) & 0xFF)


def build_hdma_blocks(entries: list[bytes]) -> bytes:
    out = bytearray()
    for start in (0, 112):
        out.append(0xF0)  # Continuous mode (0x80) for 112 scanlines.
        out += b"".join(entries[start:start + 112])
    return bytes(out + b"\x00")


def build_hdma_table(nonmono: bool) -> bytes:
    return build_hdma_blocks([
        (128 + 4 * (min(y, 225 - y) if nonmono else y)).to_bytes(2, "little") for y in range(1, 225)
    ])


def build_grad_win_tables() -> tuple[bytes, bytes]:
    col = build_hdma_blocks([
        bytes([0x80 | (16 + (tg if (tg := (y - 1) % 28) <= 14 else 28 - tg))]) for y in range(1, 225)
    ])
    win = build_hdma_blocks([
        bytes([40 + (off := tw if (tw := (y - 1) % 128) <= 64 else 128 - tw), 120 + off]) for y in range(1, 225)
    ])
    return col, win


def build_code(variant: str) -> bytes:
    is_hdma = variant in ("hdma", "hdma-nonmono")
    is_gw = variant == "hdma-grad-win"
    code = bytearray([0x78, 0x18, 0xFB])  # SEI; CLC; XCE (native 8-bit M=1, X=1)
    st(code, 0x2100, 0x80); st(code, 0x420C, 0x00)
    # DMA 16 KiB tilemap ($00:9000 -> VMDATAL) and 256 B tiles ($00:8200 -> VMDATAH).
    for vmain, bbus, src_hi, sz_hi in ((0x00, 0x18, 0x90, 0x40), (0x80, 0x19, 0x82, 0x01)):
        for reg, val in ((0x2115, vmain), (0x2116, 0), (0x2117, 0), (0x4300, 0), (0x4301, bbus),
                         (0x4302, 0), (0x4303, src_hi), (0x4304, 0), (0x4305, 0), (0x4306, sz_hi), (0x420B, 1)):
            st(code, reg, val)
    st(code, 0x2121, 0x00)
    colors = (0x0000, 0x0010, 0x0010, 0x0010, 0x0010) if is_gw else (0x0000, 0x001F, 0x03E0, 0x7C00, 0x03FF)
    for color in colors:
        st16(code, 0x2122, color)
    for reg, val in ((0x2105, 0x07), (0x2106, 0x31 if variant == "mosaic" else 0), (0x212C, 0x01),
                     (0x212D, 0), (0x2130, 0x10 if is_gw else 0), (0x2131, 0x21 if is_gw else 0),
                     (0x2133, 0), (0x211A, 0)):
        st(code, reg, val)
    for reg in (0x210D, 0x210E, 0x211F, 0x2120):
        st16(code, reg, 0)
    mat = ((0x0100, 0x0000, 0x0000, 0x0100) if is_gw
           else (0x0084, 0x0000, 0x0000, 0x0084) if is_hdma else (0x0180, 0x0080, 0xFF80, 0x0180))
    for reg, val in zip((0x211B, 0x211C, 0x211D, 0x211E), mat):
        st16(code, reg, val)
    if is_gw:
        for reg, val in ((0x2125, 0x20), (0x2126, 40), (0x2127, 120), (0x212B, 0x00), (0x2132, 0xE0)):
            st(code, reg, val)
    if is_hdma or is_gw:
        chans = ((0x4300, 0x00, 0x32, 0x84), (0x4310, 0x01, 0x26, 0x86)) if is_gw else (
            (0x4300, 0x02, 0x1B, 0x84), (0x4310, 0x02, 0x1E, 0x84))
        for base, mode, bbus, src_hi in chans:
            for off, val in ((0, mode), (1, bbus), (2, 0), (3, src_hi), (4, 0)):
                st(code, base + off, val)
        # Wait for VBlank before enabling HDMA so frame 2 initializes cleanly at V=0.
        code += bytes([0xAD, 0x12, 0x42, 0x29, 0x80, 0xF0, 0xF9])
        st(code, 0x420C, 0x03)
    st(code, 0x2100, 0x0F)
    code += bytes([0x80, 0xFE])  # BRA -2
    assert len(code) <= 0x200
    return bytes(code)


def build(variant: str) -> bytes:
    rom = bytearray(b"\xff" * 32768)
    code = build_code(variant)
    rom[0:len(code)] = code
    rom[0x0200:0x0300] = bytes([1] * 64 + [2] * 64 + [3] * 64 + [4] * 64)
    if variant in ("hdma", "hdma-nonmono"):
        table = build_hdma_table(variant == "hdma-nonmono")
        rom[0x0400:0x0400 + len(table)] = table
    elif variant == "hdma-grad-win":
        col_tbl, win_tbl = build_grad_win_tables()
        rom[0x0400:0x0400 + len(col_tbl)] = col_tbl
        rom[0x0600:0x0600 + len(win_tbl)] = win_tbl
    rom[0x1000:0x5000] = bytes((((ty & 1) << 1) | (tx & 1)) for ty in range(128) for tx in range(128))
    rom[0x7FC0:0x7FD5] = b"SNES2DHD MODE7 TEST".ljust(21, b" ")
    rom[0x7FD5:0x7FE0] = bytes([0x20, 0x00, 0x05, 0x00, 0x01, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00])
    rom[0x7FE0:0x8000] = b"\x00\x80" * 16
    checksum = sum(rom) & 0xFFFF
    rom[0x7FDC:0x7FE0] = (checksum ^ 0xFFFF).to_bytes(2, "little") + checksum.to_bytes(2, "little")
    return bytes(rom)


def main() -> int:
    if len(sys.argv) != 3 or sys.argv[2] not in VARIANTS:
        print("usage: make_mode7_rom.py <out path> <flat|hdma|hdma-nonmono|mosaic|hdma-grad-win>", file=sys.stderr)
        return 2
    Path(sys.argv[1]).write_bytes(build(sys.argv[2]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
