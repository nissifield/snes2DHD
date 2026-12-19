# SPDX-License-Identifier: AGPL-3.0-or-later
"""Check the packaged launcher in the target runtime without a display."""
import json
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, "/app/lib/snes2dhd")
import launcher

with tempfile.TemporaryDirectory() as tmp:
    launcher.GAMES = folder = Path(tmp)
    app = launcher.Launcher()
    assert not app.games()
    for name in ("Z game.sfc", "a.SMC", "not-a-game.sfc.state", "save.srm"):
        (folder / name).touch()
    (folder / "link.sfc").symlink_to("a.SMC")
    (folder / "dir.sfc").mkdir()
    assert app.games() == [folder / "a.SMC", folder / "Z game.sfc"]
    for profile in launcher.PROFILES:
        assert json.loads(profile.read_text())["rom_sha256"]
        args = launcher.game_args(app.games()[1], profile, True, True, False)
        assert args[1:] == ["--profile", str(profile), "--hd", "--fullscreen", str(folder / "Z game.sfc")]
