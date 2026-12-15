#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""D4-safe WRAM selector inspector wrapping snes2dhd-headless in a temporary directory."""

from __future__ import annotations

import argparse
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


def parse_s2fs_wram(path: Path) -> tuple[int, int, dict[int, int]]:
    data = path.read_bytes()
    if len(data) < 32 or data[:4] != b"S2FS":
        raise ValueError("invalid FrameState dump header")
    _ver, _frame_idx, width, height, reg_cnt, mem_cnt, _reserved = struct.unpack_from("<IQHHIII", data, 4)
    offset = 32 + reg_cnt * 4
    wram: dict[int, int] = {}
    for _ in range(mem_cnt):
        _scanline, space, value, addr = struct.unpack_from("<HBBI", data, offset)
        offset += 8
        if space == 3:
            wram[addr] = value
    return width, height, wram


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Inspect live SNES WRAM selector bytes without keeping .s2fs dumps in the repo."
    )
    parser.add_argument("rom", type=Path, help="Path to local legally obtained SNES ROM")
    parser.add_argument("--headless", type=Path, default=Path("build/snes2dhd-headless"), help="Path to snes2dhd-headless")
    parser.add_argument("--load-state", type=Path, help="Optional save state (.state) to load")
    parser.add_argument("--frames", type=int, default=1, help="Frames to run before sampling (default: 1)")
    parser.add_argument(
        "--wram",
        action="append",
        dest="wram_addrs",
        help="WRAM offset to sample (repeatable, e.g. 0x047E). Defaults to 0x047E and 0x06C4.",
    )
    args = parser.parse_args(argv)
    addrs = args.wram_addrs or ["0x047E", "0x06C4"]

    with TemporaryDirectory() as tmp:
        dump_path = Path(tmp) / "scene.s2fs"
        cmd = [str(args.headless), "--frames", str(args.frames)]
        if args.load_state is not None:
            cmd.extend(["--load-state", str(args.load_state)])
        cmd.extend(["--dump-frame-state", str(dump_path)])
        for addr in addrs:
            cmd.extend(["--wram", addr])
        cmd.append(str(args.rom))
        proc = subprocess.run(cmd, check=False)
        if proc.returncode != 0:
            return proc.returncode
        width, height, wram = parse_s2fs_wram(dump_path)

    print(f"FrameState: {width}x{height}")
    for addr_str in addrs:
        addr = int(addr_str, 0)
        val = wram.get(addr)
        if val is None:
            print(f"  0x{addr:04X} (dec {addr}): <missing>")
        else:
            print(f"  0x{addr:04X} (dec {addr}): {val} (0x{val:02X})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
