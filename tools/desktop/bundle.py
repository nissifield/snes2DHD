#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Build the desktop archive from an existing Linux executable."""
import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "tools/nightly"))
from package import archive_members, write_archive


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.binary.name != "snes2dhd" or not str(args.output).endswith(".tar.gz"):
        parser.error("expected a snes2dhd executable and a .tar.gz destination")
    branding = ROOT / "assets/branding"
    files = [args.binary, args.binary.with_name("liblauncher_pad.so"), HERE / "launcher.py", HERE / "install.py", HERE / "README.txt",
             ROOT / "profiles/terranigma-eu/profile.json", branding / "banner.png",
             branding / "logo-512.png", branding / "README-branding.md",
             ROOT / "LICENSES/CC-BY-SA-4.0.txt", ROOT / "LICENSES/GPL-3.0-only.txt"]
    members = archive_members(files, ROOT)
    members.append((ROOT / "profiles/chrono-trigger-us/profile.json", "snes2dhd/chrono-trigger-us.json"))
    members.append((ROOT / "external/ares/thirdparty/sljit/LICENSE", "snes2dhd/licenses/sljit-LICENSE"))
    write_archive(args.output, members)


if __name__ == "__main__":
    main()
