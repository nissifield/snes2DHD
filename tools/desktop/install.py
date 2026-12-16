#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Add this extracted folder to the current user's applications menu."""
import os
from pathlib import Path
import shutil

root = Path(__file__).resolve().parent
data = Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share"))
app_id = "io.github.nissifield.snes2DHD"
icon = data / "icons/hicolor/512x512/apps" / (app_id + ".png")
desktop = data / "applications" / (app_id + ".desktop")
if not (root / "snes2dhd").is_file():
    raise SystemExit("Run install.py from the extracted desktop package.")
icon.parent.mkdir(parents=True, exist_ok=True)
desktop.parent.mkdir(parents=True, exist_ok=True)
shutil.copyfile(root / "logo-512.png", icon)
command = str(root / "launcher.py").replace("%", "%%")
for char in ('\\', '"', '$', chr(96)):
    command = command.replace(char, '\\' + char)
command = command.replace('\\', '\\\\')
desktop.write_text(f"""[Desktop Entry]
Type=Application
Name=snes2DHD
Comment=Play SNES games in Stock 2D or HD-2D
Exec=python3 "{command}"
Icon={app_id}
Terminal=false
Categories=Game;Emulator;
Keywords=SNES;Terranigma;Chrono Trigger;HD-2D;
""")
print(desktop)
