#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Run end-to-end HD Mode 7 analytic and invariant tests on synthetic LoROMs."""

import subprocess, sys, tempfile
from pathlib import Path

TIMEOUT = 120
EXPECTED = (
    "mode7_hd: stock_invariant=ok scale_1_2_4=ok analytic_match=ok "
    "hdma_perspective=ok supersample_2x=ok mosaic_modes=ok save_state_reload=ok hdma_grad_win=ok "
    "widescreen=ok markers=ok ignore_window=ok mode0_layers=ok mode0_interlace=ok mosaic_fallback_window=ok"
)


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_mode7_hd.py <test_mode7_hd binary>", file=sys.stderr)
        return 2
    binary, maker = Path(sys.argv[1]).resolve(), Path(__file__).with_name("make_mode7_rom.py")
    variants = (
        "flat", "hdma", "hdma-nonmono", "mosaic", "hdma-grad-win",
        "mode0-layers", "mode0-interlace", "mosaic-window",
    )
    with tempfile.TemporaryDirectory() as directory:
        roms = [str(Path(directory) / f"{v}.sfc") for v in variants]
        for path, variant in zip(roms, variants):
            subprocess.run([sys.executable, maker, path, variant], check=True, timeout=TIMEOUT)
        res = subprocess.run([binary, *roms], capture_output=True, text=True, timeout=TIMEOUT)
    if res.returncode != 0:
        print(f"mode7_hd harness failed ({res.returncode}): {res.stderr}", file=sys.stderr)
        return 1
    if EXPECTED not in res.stdout.splitlines():
        print(f"unexpected mode7_hd output: {res.stdout!r}", file=sys.stderr)
        return 1
    print(res.stdout.strip())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
