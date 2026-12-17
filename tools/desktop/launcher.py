#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Desktop launcher for the packaged Linux build."""
import hashlib
import json
import os
from pathlib import Path

import gi
gi.require_version("Gtk", "4.0")
gi.require_version("Gdk", "4.0")
from gi.repository import Gdk, GdkPixbuf, Gio, GLib, Gtk, Pango

ROOT = Path(__file__).resolve().parent
CONFIG = Path(GLib.get_user_config_dir()) / "snes2dhd" / "desktop.json"
ANISOTROPY = CONFIG.with_name("anisotropy")
ADAPTIVE = CONFIG.with_name("adaptive-resolution")
FILTER_LEVELS = (b"0", b"2", b"4", b"8")
PROFILES = {
    ROOT / "profile.json": "Terranigma PAL",
    ROOT / "chrono-trigger-us.json": "Chrono Trigger US",
}
APP_ID = "io.github.nissifield.snes2DHD"

CSS = b"""
window.launcher, .launcher > box { background: #101c2c; color: #f4f1e7; }
.launcher label { color: inherit; }
.launcher .name { font-size: 22px; font-weight: 700; }
.launcher .detail { color: #afc4d4; font-size: 13px; }
.launcher .caption { color: #7ce0c3; font-weight: 700; font-size: 11px; letter-spacing: 1.4px; }
.launcher .error { color: #ffc078; }
.launcher button { background: #21364b; color: #f4f1e7; border: 1px solid #38536b;
  padding: 9px 15px; border-radius: 8px; box-shadow: none; font-weight: 600; }
.launcher button:hover { background: #304c64; }
.launcher button.primary { background: #7ce0c3; border-color: #7ce0c3; color: #101c2c; }
.launcher button.primary:hover { background: #a5f1da; }
.launcher button:disabled, .launcher switch:disabled { opacity: 0.43; }
.launcher button:focus-visible, .launcher switch:focus-visible { outline: 2px solid #ffc078; outline-offset: 2px; }
.launcher separator { background: #30475e; min-height: 1px; }
.launcher switch:checked { background: #237b83; }
.launcher popover contents { background: #192c40; color: #f4f1e7; padding: 12px; }
.launcher popover button { border: none; padding: 7px; }
"""


def settings():
    try:
        prefs = json.loads(CONFIG.read_text())
        if isinstance(prefs, dict) and isinstance(prefs.get("recent"), list):
            return prefs
    except (OSError, ValueError):
        pass
    return {"recent": []}


def adaptive_enabled():
    try:
        with ADAPTIVE.open("rb") as f:
            return f.read(1) != b"0"
    except OSError:
        return True


def filter_index():
    try:
        with ANISOTROPY.open("rb") as f:
            return FILTER_LEVELS.index(f.read(1))
    except (OSError, ValueError):
        return 0


def game_args(path, profile, hd, fullscreen, resume):
    args = [str(ROOT / "snes2dhd")]
    if profile:
        args.extend(["--profile", str(profile)])
        if hd:
            args.append("--hd")
    if fullscreen:
        args.append("--fullscreen")
    if resume:
        args.append("--resume")
    return [*args, str(path)]


def row(spacing=12):
    return Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=spacing)


def column(spacing=6):
    return Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=spacing)


def label(text, style=None):
    widget = Gtk.Label(label=text, xalign=0)
    if style:
        widget.add_css_class(style)
    return widget


def button(text, clicked):
    widget = Gtk.Button(label=text, valign=Gtk.Align.CENTER)
    widget.connect("clicked", clicked)
    return widget


class Launcher(Gtk.Application):
    def __init__(self):
        super().__init__(application_id=APP_ID)
        self.window = None
        self.game = None

    def do_activate(self):
        if self.window:
            if not self.game:
                self.window.present()
            return
        self.prefs = settings()
        self.recent = [Path(p) for p in self.prefs["recent"] if isinstance(p, str) and Path(p).is_absolute()][:6]
        self.profiles = {digest: profile for profile in PROFILES
                         for digest in json.loads(profile.read_text())["rom_sha256"]}
        self.window = Gtk.ApplicationWindow(application=self, title="snes2DHD", resizable=False)
        self.window.add_css_class("launcher")
        self.window.set_icon_name(APP_ID)
        self.window.connect("close-request", self.close)
        css = Gtk.CssProvider()
        css.load_from_data(CSS)
        Gtk.StyleContext.add_provider_for_display(Gdk.Display.get_default(), css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        root = column(0)
        self.window.set_child(root)
        image = GdkPixbuf.Pixbuf.new_from_file_at_scale(str(ROOT / "banner.png"), 736, 230, True)
        banner = Gtk.Picture.new_for_paintable(Gdk.Texture.new_for_pixbuf(image))
        banner.set_size_request(736, 230)
        banner.set_can_shrink(True)
        root.append(banner)
        body = column(17)
        body.set_margin_start(28)
        body.set_margin_end(28)
        body.set_margin_bottom(24)
        body.set_margin_top(18)
        root.append(body)

        game = row()
        info = column(4)
        info.set_hexpand(True)
        info.append(label("CARTRIDGE", "caption"))
        self.title = label("", "name")
        self.detail = label("", "detail")
        for widget in (self.title, self.detail):
            widget.set_ellipsize(Pango.EllipsizeMode.MIDDLE)
            widget.set_max_width_chars(34)
            info.append(widget)
        game.append(info)
        self.history = Gtk.MenuButton(label="Recent", valign=Gtk.Align.CENTER)
        game.append(self.history)
        game.append(button("Open ROM…", self.choose))
        body.append(game)
        body.append(Gtk.Separator())
        options = row(16)
        self.hd = Gtk.Switch(active=self.prefs.get("hd", True) is True, valign=Gtk.Align.CENTER)
        self.fullscreen = Gtk.Switch(active=self.prefs.get("fullscreen") is True, valign=Gtk.Align.CENTER)
        self.anisotropy = Gtk.DropDown.new_from_strings(["Off", "2×", "4×", "8×"])
        self.anisotropy.set_selected(filter_index())
        self.anisotropy.set_tooltip_text("F3 cycles anisotropy for HD-2D scenery. Adaptive edges stay active at every level.")
        self.anisotropy.connect("notify::selected", self.filter_changed)
        for name, control in (("HD-2D", self.hd), ("Anisotropy", self.anisotropy), ("Fullscreen", self.fullscreen)):
            item = row(10)
            caption = label(name)
            caption.set_mnemonic_widget(control)
            item.append(caption)
            item.append(control)
            options.append(item)
        help_button = Gtk.MenuButton(label="Controls", halign=Gtk.Align.END, hexpand=True)
        controls = column(9)
        controls.append(label("KEYBOARD  /  GAMEPAD", "caption"))
        for action, keys in (("Menu", "Esc  /  Guide"), ("Move", "Arrows  /  D-pad"),
                             ("B, A", "Z, X  /  South, East"), ("Y, X", "A, S  /  West, North"),
                             ("L, R", "Q, W  /  Shoulders"), ("Start, Select", "Enter, Right Shift"),
                             ("Graphics, fullscreen", "F2, F11"), ("Anisotropy", "F3"), ("Save, load state", "F5, F9")):
            line = row(24)
            line.append(label(action, "detail"))
            value = label(keys)
            value.set_hexpand(True)
            value.set_xalign(1)
            line.append(value)
            controls.append(line)
        help_button.set_popover(Gtk.Popover(child=controls))
        options.append(help_button)
        body.append(options)
        adaptive = row(10)
        self.adaptive = Gtk.Switch(active=adaptive_enabled(), valign=Gtk.Align.CENTER)
        self.adaptive.connect("notify::active", self.adaptive_changed)
        caption = label("Adaptive HD-2D resolution")
        caption.set_mnemonic_widget(self.adaptive)
        adaptive.append(caption)
        adaptive.append(self.adaptive)
        adaptive.append(label("Off keeps native resolution but may skip frames.", "detail"))
        body.append(adaptive)
        body.append(Gtk.Separator())
        footer = row()
        self.status = label("", "detail")
        self.status.set_wrap(True)
        self.status.set_max_width_chars(38)
        self.status.set_hexpand(True)
        footer.append(self.status)
        self.start = button("Start game", lambda _: self.launch(False))
        self.resume = button("Resume state", lambda _: self.launch(True))
        footer.append(self.start)
        footer.append(self.resume)
        body.append(footer)
        self.select(self.recent[0] if self.recent else None)
        self.window.present()

    def adaptive_changed(self, switch, *_):
        if switch.get_active() == adaptive_enabled():
            return
        try:
            ADAPTIVE.parent.mkdir(parents=True, exist_ok=True)
            GLib.file_set_contents(str(ADAPTIVE), b"1" if switch.get_active() else b"0")
        except (GLib.Error, OSError) as error:
            switch.set_active(adaptive_enabled())
            self.error(str(error))

    def filter_changed(self, dropdown, *_):
        index = dropdown.get_selected()
        if index >= len(FILTER_LEVELS) or index == filter_index():
            return
        try:
            ANISOTROPY.parent.mkdir(parents=True, exist_ok=True)
            GLib.file_set_contents(str(ANISOTROPY), FILTER_LEVELS[index])
        except (GLib.Error, OSError) as error:
            dropdown.set_selected(filter_index())
            self.error(str(error))

    def close(self, *_):
        if self.profile:
            self.prefs["hd"] = self.hd.get_active()
        self.persist()
        return False

    def persist(self):
        data = {"recent": list(map(str, self.recent)), "hd": self.prefs.get("hd", True),
                "fullscreen": self.fullscreen.get_active()}
        try:
            CONFIG.parent.mkdir(parents=True, exist_ok=True)
            tmp = CONFIG.with_suffix(".tmp")
            tmp.write_text(json.dumps(data))
            tmp.replace(CONFIG)
        except OSError as error:
            self.error(str(error))

    def error(self, message):
        self.status.add_css_class("error")
        self.status.set_text(message[:240])

    def select(self, path):
        if getattr(self, "profile", None):
            self.prefs["hd"] = self.hd.get_active()
        self.path = path
        self.profile = None
        self.status.remove_css_class("error")
        valid = False
        if path:
            try:
                if not path.is_file() or not 0 < path.stat().st_size <= 16 * 1024 * 1024 + 512:
                    raise ValueError("File missing or invalid size. Choose a different ROM.")
                with path.open("rb") as src:
                    self.profile = self.profiles.get(hashlib.file_digest(src, "sha256").hexdigest())
                valid = True
            except (OSError, ValueError) as error:
                self.error(str(error))
        self.title.set_text(path.stem if path else "Choose a game")
        self.title.set_tooltip_text(str(path) if path else None)
        self.detail.set_text((f"{PROFILES[self.profile]}  ·  HD-2D available" if self.profile else "Stock 2D") if path
                             else "Open a Super Nintendo .sfc or .smc file")
        self.hd.set_sensitive(bool(self.profile))
        self.anisotropy.set_sensitive(bool(self.profile))
        self.adaptive.set_sensitive(bool(self.profile))
        self.hd.set_active(bool(self.profile) and self.prefs.get("hd", True) is True)
        self.start.set_sensitive(valid)
        saved = valid and Path(str(path) + ".state").is_file()
        self.resume.set_visible(saved)
        self.start.remove_css_class("primary")
        primary = self.resume if saved else self.start
        primary.add_css_class("primary")
        if valid:
            primary.grab_focus()
            self.status.set_text("Resume loads your last F5 save." if saved else "Esc opens the in-game menu.")
            self.recent = [path] + [p for p in self.recent if p != path][:5]
        elif not path:
            self.status.set_text("Your games and saves stay in their original folder.")
        recent = column(4)
        popup = Gtk.Popover(child=recent)
        for entry in self.recent:
            def select_recent(_, item=entry):
                popup.popdown()
                self.select(item)
            item = button(entry.name[:48], select_recent)
            item.set_tooltip_text(str(entry))
            recent.append(item)
        self.history.set_popover(popup)
        self.history.set_sensitive(bool(self.recent))

    def choose(self, *_):
        dialog = Gtk.FileDialog(title="Open a Super Nintendo ROM")
        types = Gio.ListStore.new(Gtk.FileFilter)
        rom = Gtk.FileFilter(name="SNES ROMs")
        for ext in ("smc", "sfc"):
            rom.add_suffix(ext)
        types.append(rom)
        dialog.set_filters(types)
        if self.path and self.path.parent.is_dir():
            dialog.set_initial_folder(Gio.File.new_for_path(str(self.path.parent)))

        def chosen(picker, result):
            try:
                path = picker.open_finish(result).get_path()
                if path:
                    self.select(Path(path))
                else:
                    self.error("Select a local file.")
            except GLib.Error as error:
                if not error.matches(Gtk.dialog_error_quark(), Gtk.DialogError.DISMISSED):
                    self.error(error.message)
        dialog.open(self.window, None, chosen)

    def launch(self, resume):
        if self.game or not self.path:
            return
        if self.profile:
            self.prefs["hd"] = self.hd.get_active()
        self.persist()
        args = game_args(self.path, self.profile, self.hd.get_active(), self.fullscreen.get_active(), resume)
        try:
            self.game = Gio.Subprocess.new(args, Gio.SubprocessFlags.STDERR_PIPE)
        except GLib.Error as error:
            self.error(error.message)
            return
        self.window.hide()
        self.game.communicate_utf8_async(None, None, self.finished)

    def finished(self, game, result):
        self.game = None
        self.anisotropy.set_selected(filter_index())
        self.adaptive.set_active(adaptive_enabled())
        self.window.present()
        self.select(self.path)
        try:
            _, _, log = game.communicate_utf8_finish(result)
            if not game.get_successful() or "sram save:" in log or "HD-2D unavailable" in log:
                self.error(log.strip() or "Game closed unexpectedly.")
        except GLib.Error as error:
            self.error(error.message)


if __name__ == "__main__":
    raise SystemExit(Launcher().run())
