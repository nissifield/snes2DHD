#!/usr/bin/env python3
"""Run the headless runner on the synthetic test ROM and check its frame hash."""

import hashlib
import re
import runpy
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

FRAME = re.compile(r"frame 60 (\d+)x(\d+) sha256=([0-9a-f]{64})")
TIMEOUT = 120  # a hung emulator must fail instead of blocking CI.


def run(binary: Path, *args: str) -> subprocess.CompletedProcess:
    return subprocess.run(
        [binary, *args],
        capture_output=True,
        text=True,
        timeout=TIMEOUT,
    )


def check_authoring(binary: Path, state_helper: Path, directory: Path) -> None:
    # Both programs and every dump exist only in the temporary test directory.
    generator = runpy.run_path(str(Path(__file__).parents[1] / "frontend" / "make_m2_demo_rom.py"))
    rom = directory / "authoring.sfc"
    rom.write_bytes(generator["build_mode0_rom"]())
    original = rom.read_bytes()
    dump = directory / "frame.s2fs"
    args = ("--frames", "4", "--dump-frame-state", str(dump), "--wram", "0", "--wram", "0x7e0000", str(rom))
    stock = run(binary, "--frames", "4", str(rom))
    for frames in ("+4", " 4"):
        assert run(binary, "--frames", frames, str(rom)).stdout == stock.stdout
    hyphen_rom = directory / "-rom.sfc"
    hyphen_rom.write_bytes(original)
    legacy_path = subprocess.run([binary, "--frames", "4", hyphen_rom.name], cwd=directory,
                                 capture_output=True, text=True, timeout=TIMEOUT)
    assert legacy_path.returncode == 0 and legacy_path.stdout == stock.stdout
    captured = run(binary, *args)
    assert captured.returncode == 0, captured.stderr
    assert stock.returncode == 0 and captured.stdout == stock.stdout
    first_dump = dump.read_bytes()
    assert run(binary, *args).returncode == 0
    assert dump.read_bytes() == first_dump
    writers = [subprocess.Popen([binary, *args], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
               for _ in range(2)]
    for writer in writers:
        stdout, stderr = writer.communicate(timeout=TIMEOUT)
        assert writer.returncode == 0 and stdout == stock.stdout, stderr
    assert dump.read_bytes() == first_dump
    long_target = directory / ("f" * 245 + ".s2fs")
    result = run(binary, "--frames", "4", "--dump-frame-state", str(long_target), str(rom))
    assert result.returncode == 0, result.stderr
    magic, version, index, width, height, regs, count, reserved = struct.unpack_from("<4sIQHHIII", first_dump)
    stock_dimensions = re.fullmatch(r"frame 4 (\d+)x(\d+) sha256=[0-9a-f]{64}\n", stock.stdout)
    assert stock_dimensions
    assert (magic, version, index, width, height, reserved) == (
        b"S2FS", 1, 3, int(stock_dimensions[1]), int(stock_dimensions[2]), 0)
    assert count == 65536 + 544 + 512 + 2 and len(first_dump) == 32 + regs * 4 + count * 8
    memory = [struct.unpack_from("<HBBI", first_dump, 32 + regs * 4 + i * 8) for i in range(count)]
    assert all(scanline == 0 for scanline, _, _, _ in memory)
    vram = bytes(value for _, space, value, _ in memory if space == 0)
    assert vram[:160] == original[0x200:0x2a0]
    oam = bytes(value for _, space, value, _ in memory if space == 1)
    assert oam[:4] == bytes((124, 91, 4, 0x30))
    wram = [(value, addr) for _, space, value, addr in memory if space == 3]
    assert len(wram) == 2 and wram[0][0] == wram[1][0] and [addr for _, addr in wram] == [0, 0x7e0000]
    for bpp in (2, 4, 8):
        result = run(binary, "--tile-hashes", str(bpp), str(dump))
        assert result.returncode == 0, result.stderr
        expected = "vram_addr\tbpp\tsha256\n"
        size = bpp * 8
        for addr in range(0, 65536, size):
            tile = vram[addr:addr + size]
            if any(tile):
                expected += f"0x{addr:04x}\t{bpp}\t{hashlib.sha256(tile).hexdigest()}\n"
        assert result.stdout == expected

    # A local original Mode 7 fixture verifies paired decoded registers and fallback snapshots.
    mode7_rom = directory / "mode7.sfc"
    mode7_rom.write_bytes(generator["build_mode7_rom"](raster="a"))
    mode7_dump = directory / "mode7.s2fs"
    result = run(binary, "--frames", "5", "--dump-frame-state", str(mode7_dump), str(mode7_rom))
    assert result.returncode == 0, result.stderr
    mode7_bytes = mode7_dump.read_bytes()
    reg_count = struct.unpack_from("<I", mode7_bytes, 20)[0]
    reg_writes = [struct.unpack_from("<HBB", mode7_bytes, 32 + i * 4) for i in range(reg_count)]
    assert next(value for _, reg, value in reg_writes if reg == 5) & 7 == 7
    for reg in (0x0d, 0x0e, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20):
        assert sum(entry[1] == reg for entry in reg_writes) == 2

    motion_rom = directory / "motion.sfc"
    motion_rom.write_bytes(generator["build_mode7_rom"](motion=True))
    saved_state = directory / "motion.state"
    fixture = run(state_helper, "--state-fixture", str(motion_rom), str(saved_state))
    expected_wram = re.fullmatch(r"state_fixture: resumed_wram=(\d+)\n", fixture.stdout)
    assert fixture.returncode == 0 and expected_wram, fixture.stderr
    original_state = saved_state.read_bytes()
    resumed_dump = directory / "resumed.s2fs"
    resume = ("--frames", "4", "--load-state", str(saved_state))
    result = run(binary, *resume, "--dump-frame-state", str(resumed_dump), "--wram", "0", str(motion_rom))
    baseline = run(binary, *resume, str(motion_rom))
    fresh = run(binary, "--frames", "4", str(motion_rom))
    assert result.returncode == baseline.returncode == fresh.returncode == 0, result.stderr
    assert result.stdout == baseline.stdout and result.stdout != fresh.stdout
    resumed = resumed_dump.read_bytes()
    # The only selected WRAM byte is the last memory entry.
    assert struct.unpack_from("<HBBI", resumed, len(resumed) - 8) == (0, 3, int(expected_wram[1]), 0)
    assert saved_state.read_bytes() == original_state
    for alias in (saved_state, directory / "state-symlink", directory / "state-hardlink"):
        if alias.name == "state-symlink":
            alias.symlink_to(saved_state)
        elif alias.name == "state-hardlink":
            alias.hardlink_to(saved_state)
        result = run(binary, *resume, "--dump-frame-state", str(alias), str(motion_rom))
        assert result.returncode == 1 and saved_state.read_bytes() == original_state

    empty_state, invalid_state, huge_state = (directory / name for name in ("empty.state", "invalid.state", "huge.state"))
    empty_state.write_bytes(b"")
    invalid_state.write_bytes(b"invalid")
    with huge_state.open("wb") as file:
        file.truncate(64 * 1024 * 1024 + 1)
    for source in (empty_state, invalid_state, huge_state, directory / "missing.state", directory):
        protected_output = resumed_dump.read_bytes()
        result = run(binary, "--frames", "4", "--load-state", str(source),
                     "--dump-frame-state", str(resumed_dump), str(motion_rom))
        assert result.returncode == 1 and not result.stdout and resumed_dump.read_bytes() == protected_output
        assert saved_state.read_bytes() == original_state and motion_rom.read_bytes() == generator["build_mode7_rom"](motion=True)

    malformed = [(), ("--frames",), ("--frames", "0", str(rom)), ("--frames", "-1", str(rom)),
                 ("--frames", "99999999999999999999999999", str(rom)), ("--frames", "1junk", str(rom)),
                 ("--frames", "1", "--frames", "2", str(rom)), ("--frames", "1", "--unknown", str(rom)),
                 ("--dump-frame-state",), ("--frames", "1", "--wram", "0", str(rom)),
                 ("--frames", "1", "--dump-frame-state", str(dump), "--wram", "0x20000", str(rom)),
                 ("--frames", "1", "--dump-frame-state", str(dump), "--wram", "0x800000", str(rom)),
                 ("--frames", "1", "--dump-frame-state", str(dump), "--wram", "-1", str(rom)),
                 ("--frames", "1", "--dump-frame-state", str(dump), "--wram", "0x", str(rom)),
                 ("--frames", "1", "--dump-frame-state", str(dump), "--wram", "4294967296", str(rom)),
                 ("--frames", "1", "--load-state"), ("--frames", "1", "--load-state", "", str(rom)),
                 ("--frames", "1", "--load-state", str(saved_state), "--load-state", str(saved_state), str(rom)),
                 ("--tile-hashes", "3", str(dump)), ("--tile-hashes", "4"),
                 ("--tile-hashes", "4", str(dump), "extra")]
    for arguments in malformed:
        result = run(binary, *arguments)
        assert result.returncode == 2 and not result.stdout, (arguments, result)

    for alias in (rom, directory / "symlink.sfc", directory / "hardlink.sfc"):
        if alias.name == "symlink.sfc":
            alias.symlink_to(rom)
        elif alias.name == "hardlink.sfc":
            alias.hardlink_to(rom)
        result = run(binary, "--frames", "1", "--dump-frame-state", str(alias), str(rom))
        assert result.returncode == 1 and rom.read_bytes() == original
    # The former fixed temporary path may itself be the input ROM.
    temporary_rom = directory / "old.s2fs.tmp"
    temporary_rom.write_bytes(original)
    result = run(binary, "--frames", "4", "--dump-frame-state", str(directory / "old.s2fs"), str(temporary_rom))
    assert result.returncode == 0 and temporary_rom.read_bytes() == original
    occupied = directory / "occupied.s2fs.tmp.0"
    occupied.write_bytes(original)
    result = run(binary, "--frames", "4", "--dump-frame-state", str(directory / "occupied.s2fs"), str(occupied))
    assert result.returncode == 0 and occupied.read_bytes() == original

    for target in (directory / "missing" / "dump", directory):
        result = run(binary, "--frames", "1", "--dump-frame-state", str(target), str(rom))
        assert result.returncode == 1 and not result.stdout and rom.read_bytes() == original
    assert list(directory.glob("*.tmp.*")) == [occupied]
    assert not list(directory.glob(".s2fs-tmp-*"))
    corrupt = directory / "corrupt.s2fs"
    corrupt.write_bytes(b"invalid")
    for source in (corrupt, directory / "missing.s2fs", directory):
        result = run(binary, "--tile-hashes", "4", str(source))
        assert result.returncode == 1 and not result.stdout
    empty = directory / "empty.s2fs"
    empty.write_bytes(struct.pack("<4sIQHHIII", b"S2FS", 1, 0, 256, 224, 0, 0, 0))
    result = run(binary, "--tile-hashes", "4", str(empty))
    assert result.returncode == 0 and result.stdout == "vram_addr\tbpp\tsha256\n"
    if Path("/dev/full").exists():
        with Path("/dev/full").open("w") as full:
            result = subprocess.run([binary, "--tile-hashes", "4", str(empty)], stdout=full,
                                    stderr=subprocess.PIPE, text=True, timeout=TIMEOUT)
        assert result.returncode == 1 and "failed to write tile hashes" in result.stderr


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: test_headless.py <headless binary> <state helper>", file=sys.stderr)
        return 2
    binary = Path(sys.argv[1]).resolve()
    state_helper = Path(sys.argv[2]).resolve()

    with tempfile.TemporaryDirectory() as directory:
        rom = Path(directory) / "min.sfc"
        subprocess.run(
            [sys.executable, Path(__file__).with_name("make_min_rom.py"), rom],
            check=True,
            timeout=TIMEOUT,
        )
        ram_rom = Path(directory) / "ram.sfc"
        subprocess.run(
            [sys.executable, Path(__file__).with_name("make_min_rom.py"), ram_rom, "ram-sensitive"],
            check=True,
            timeout=TIMEOUT,
        )

        first = run(binary, "--frames", "60", str(rom))
        second = run(binary, "--frames", "60", str(rom))
        missing = run(binary, "--frames", "60", str(Path(directory) / "missing.sfc"))
        # The ROM draws work RAM bytes in colour 0, so clock-seeded power-on noise
        # would make these separate processes disagree.
        ram_runs = [run(binary, "--frames", "60", str(ram_rom)) for _ in range(6)]
        check_authoring(binary, state_helper, Path(directory))

    if first.returncode != 0:
        print(f"first run failed ({first.returncode}): {first.stderr}", file=sys.stderr)
        return 1
    if second.returncode != 0:
        print(f"second run failed ({second.returncode}): {second.stderr}", file=sys.stderr)
        return 1

    match = FRAME.fullmatch(first.stdout.strip())
    if not match:
        print(f"unexpected output: {first.stdout!r}", file=sys.stderr)
        return 1
    if first.stdout != second.stdout:
        print(f"runs differ: {first.stdout!r} != {second.stdout!r}", file=sys.stderr)
        return 1

    width, height, digest = int(match[1]), int(match[2]), match[3]
    black = hashlib.sha256(bytes(width * height * 4)).hexdigest()
    if digest == black:
        print("frame is entirely black", file=sys.stderr)
        return 1

    if missing.returncode != 1:
        print(f"missing ROM exit code was {missing.returncode}, expected 1", file=sys.stderr)
        return 1

    for index, result in enumerate(ram_runs):
        if result.returncode != 0:
            print(f"ram-sensitive run {index} failed ({result.returncode}): {result.stderr}", file=sys.stderr)
            return 1
        line = result.stdout
        if not line.endswith("\n") or "\n" in line[:-1] or not FRAME.fullmatch(line[:-1]):
            print(f"ram-sensitive run {index} returned unexpected output: {line!r}", file=sys.stderr)
            return 1
    outputs = {result.stdout for result in ram_runs}
    if len(outputs) != 1:
        print(f"ram-sensitive runs differ: {sorted(outputs)!r}", file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
