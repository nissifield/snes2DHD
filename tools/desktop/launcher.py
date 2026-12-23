#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Desktop launcher for the packaged Linux build."""
import ctypes
import hashlib
import json
import os
from pathlib import Path

# Steam shortcuts may omit the flag SDL needs to see the virtual Xbox pad.
os.environ.setdefault("SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD", "1")

import gi
gi.require_version("Gtk", "4.0")
gi.require_version("Gdk", "4.0")
from gi.repository import Gdk, Gio, GLib, Gtk, Pango

ROOT = Path(__file__).resolve().parent
GAMES = Path.home() / "Games" / "snes2DHD"
CONFIG = Path(GLib.get_user_config_dir()) / "snes2dhd" / "desktop.json"
ANISOTROPY = CONFIG.with_name("anisotropy")
ADAPTIVE = CONFIG.with_name("adaptive-resolution")
FILTER_LEVELS = (b"0", b"2", b"4", b"8")
PROFILES = {
    ROOT / "profile.json": "Terranigma PAL",
    ROOT / "chrono-trigger-us.json": "Chrono Trigger US",
}
APP_ID = "io.github.nissifield.snes2DHD"

FLATPAK = Path("/.flatpak-info").exists()

CSS = b"""
window.launcher { background: #101c2c; color: #f4f1e7; font-size: SIZEpx; }
.launcher label { color: inherit; }
.launcher .library { padding: 1.4em; background: #0b1624; }
.launcher .panel { padding: 1.4em; }
.launcher .footer { padding: .85em 1.4em; background: #172c41; }
.launcher .name { font-size: 1.38em; font-weight: 750; }
.launcher .detail { color: #c1d3e1; font-size: .91em; }
.launcher .caption { color: #7ce0c3; font-weight: 700; font-size: .93em; }
.launcher .error { color: #ffc078; }
.launcher button { background: #21364b; color: #f4f1e7; border: 2px solid transparent;
  padding: .55em .7em; border-radius: .55em; box-shadow: none; font-size: 1em; font-weight: 600; min-height: 1.5em; }
.launcher button:hover { background: #304c64; }
.launcher button.selected { background: #184644; color: #a1f3dc; }
.launcher button.primary { background: #7ce0c3; color: #101c2c; }
.launcher button:disabled { opacity: .46; }
.launcher button:focus-visible, .launcher button.pad-focus { background: #ffc078; color: #101c2c; border-color: #fff1cf; outline: none; }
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
    def __init__(self, big_picture=None):
        super().__init__(application_id=APP_ID)
        self.window = self.game = self.highlight = None
        self.listening = self.picking = False
        self.preview_timer = 0
        self.recent = []
        self.big = (FLATPAK or bool(os.getenv("SteamGameId") or os.getenv("SteamAppId"))) if big_picture is None else big_picture

    def do_activate(self):
        if self.window:
            if not self.game:
                self.window.present()
            return
        self.prefs = settings()
        self.recent = [Path(p) for p in self.prefs["recent"] if isinstance(p, str) and Path(p).is_absolute()][:6]
        self.profiles = {digest: profile for profile in PROFILES
                         for digest in json.loads(profile.read_text())["rom_sha256"]}
        self.window = Gtk.ApplicationWindow(application=self, title="snes2DHD")
        self.window.set_default_size(1024, 640)
        self.window.add_css_class("launcher")
        self.window.set_icon_name(APP_ID)
        self.window.connect("close-request", self.close)
        self.window.connect("notify::focus-widget", self.clear_highlight)
        keys = Gtk.EventControllerKey()
        keys.connect("key-pressed", self.key)
        self.window.add_controller(keys)
        self.css = Gtk.CssProvider()
        Gtk.StyleContext.add_provider_for_display(Gdk.Display.get_default(), self.css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        self.scale = None
        self.resize_ui(1024, 640)

        root = column(0)
        self.window.set_child(root)
        panels = row(0)
        panels.set_vexpand(True)
        panels.set_homogeneous(True)
        root.append(panels)
        library = column(12)
        library.add_css_class("library")
        panels.append(library)
        head = row()
        self.count = label("Games", "name")
        self.count.set_hexpand(True)
        head.append(self.count)
        self.refresh_button = button("Refresh", lambda _: self.refresh())
        head.append(self.refresh_button)
        if not FLATPAK and not self.big:
            head.append(button("Open ROM…", self.open_rom))
        library.append(head)
        self.listing = Gtk.ScrolledWindow(vexpand=True)
        self.listing.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        library.append(self.listing)

        self.stack = Gtk.Stack()
        panels.append(self.stack)
        home = column(12)
        home.add_css_class("panel")
        self.stack.add_named(home, "home")
        art = Gtk.Overlay(vexpand=True)
        art.set_child(Gtk.Box())
        # The bundled PNG must load even when Gaming Mode has no desktop image portal.
        try:
            image = Gdk.Texture.new_from_filename(str(ROOT / "banner.png"))
            banner = Gtk.Picture.new_for_paintable(image)
            banner.set_can_shrink(True)
            art.add_overlay(banner)
        except GLib.Error:
            art.add_overlay(label("snes2DHD", "name"))
        home.append(art)
        self.title = label("", "name")
        self.title.set_ellipsize(Pango.EllipsizeMode.MIDDLE)
        home.append(self.title)
        self.detail = label("", "caption")
        self.detail.set_wrap(True)
        home.append(self.detail)
        self.status = label("", "detail")
        self.status.set_wrap(True)
        self.status.set_lines(2)
        self.status.set_ellipsize(Pango.EllipsizeMode.END)
        home.append(self.status)
        play = row()
        play.set_homogeneous(True)
        self.start = button("Start game", lambda _: self.launch(False))
        self.resume = button("Resume", lambda _: self.launch(True))
        play.append(self.resume)
        play.append(self.start)
        home.append(play)
        actions = row()
        actions.set_homogeneous(True)
        self.settings_button = button("Settings", lambda _: self.page("settings"))
        self.help_button = button("Controls", lambda _: self.page("help"))
        self.exit_button = button("Exit", lambda _: self.window.close())
        for widget in (self.settings_button, self.help_button, self.exit_button):
            actions.append(widget)
        home.append(actions)

        options = column(12)
        options.add_css_class("panel")
        options.set_valign(Gtk.Align.CENTER)
        self.stack.add_named(options, "settings")
        options.append(label("Settings", "name"))
        self.hd = self.prefs.get("hd", True) is True
        self.screen_key = "big_fullscreen" if self.big and not FLATPAK else "fullscreen"
        self.fullscreen = self.prefs.get(self.screen_key, self.big) is True
        self.settings_buttons = []
        for i in range(4):
            item = button("", lambda _, index=i: self.adjust(index, 1))
            self.settings_buttons.append(item)
            options.append(item)
        self.settings_hint = label("", "detail")
        self.settings_hint.set_wrap(True)
        options.append(self.settings_hint)
        self.settings_buttons.append(button("Back", lambda _: self.page("home")))
        options.append(self.settings_buttons[-1])

        help_page = column(12)
        help_page.set_valign(Gtk.Align.CENTER)
        help_page.add_css_class("panel")
        self.stack.add_named(help_page, "help")
        help_page.append(label("Controls", "name"))
        self.input_device = label("", "detail")
        self.input_device.set_ellipsize(Pango.EllipsizeMode.END)
        help_page.append(self.input_device)
        clicks = Gtk.GestureClick()
        clicks.set_button(0)
        clicks.set_propagation_phase(Gtk.PropagationPhase.CAPTURE)
        clicks.connect("pressed", self.pointer_input)
        self.window.add_controller(clicks)
        for title, value in (("Move", "D-pad / stick · Arrows"), ("Pause menu", "Hold View + Menu · Esc"),
                             ("Also pause", "Both triggers · L3 · Tap top left"),
                             ("Change view", "R3 · F2"), ("B / A", "Bottom / right · Z / X"),
                             ("Y / X", "Left / top · A / S"), ("L / R", "Bumpers · Q / W"),
                             ("Start / Select", "Menu / View · Enter / Right Shift"),
                             ("Save / load", "Pause menu · F5 / F9"), ("Fullscreen", "F11")):
            line = row()
            line.append(label(title, "caption"))
            text = label(value, "detail")
            text.set_hexpand(True)
            text.set_xalign(1)
            line.append(text)
            help_page.append(line)
        self.help_back = button("Back", lambda _: self.page("home"))
        help_page.append(self.help_back)

        footer = row(16)
        footer.add_css_class("footer")
        self.hint = label("", "detail")
        self.hint.set_hexpand(True)
        self.hint.set_wrap(True)
        footer.append(self.hint)
        self.pad_status = label("", "caption")
        footer.append(self.pad_status)
        footer.append(label("r7", "caption"))
        root.append(footer)
        self.pad = ctypes.CDLL(str(ROOT / "liblauncher_pad.so"))
        self.pad.pad_poll.restype = ctypes.c_char_p
        self.pad.pad_layout.restype = ctypes.c_char_p
        self.pad.pad_name.restype = ctypes.c_char_p
        self.layout = b"position"
        self.pad.pad_stop.restype = None
        self.path = self.profile = None
        self.pad_count = -1
        self.refresh(initial=True)
        if self.big:
            self.window.fullscreen()
        self.window.present()
        self.start_input()
        GLib.timeout_add(16, self.poll_input)

    def resize_ui(self, width, height):
        scale = max(14, min(width // 54, height // 35, 60))
        if self.scale != scale:
            self.scale = scale
            self.css.load_from_data(CSS.replace(b"SIZE", str(scale).encode()))

    def start_input(self):
        self.listening = bool(self.pad.pad_start())
        self.pad_count = -1
        self.repeat = 0
        if not self.listening:
            self.pad_status.set_text("Gamepad unavailable")
            self.input_device.set_text("Controller input could not start.")

    def stop_input(self):
        if self.listening:
            self.pad.pad_stop()
            self.listening = False

    def poll_input(self):
        if self.game:
            return True
        self.resize_ui(self.window.get_width(), self.window.get_height())
        active = self.window.is_active() and not self.picking
        now = GLib.get_monotonic_time()
        while self.listening and (command := self.pad.pad_poll()):
            if active:
                self.layout = self.pad.pad_layout()
                self.show_device(command.decode())
                if command != b"menu":
                    self.navigate(command.decode())
                self.repeat = now + 360000 if command in (b"up", b"down") else 0
        if not self.listening:
            return True
        if self.repeat:
            vertical = self.pad.pad_vertical()
            if not active or not vertical or self.window.get_focus() not in self.entries:
                self.repeat = 0
            elif now >= self.repeat:
                self.move_list(vertical, wrap=False)
                self.repeat = now + 95000
        count = self.pad.pad_count()
        if self.pad_count != count:
            self.pad_count = count
            self.show_device()
            self.layout = self.pad.pad_layout()
            self.pad_status.set_text("1 gamepad" if count == 1 else f"{count} gamepads" if count else "No gamepad")
            self.update_hint()
        return True

    def show_device(self, action=None):
        name = self.pad.pad_name()
        text = name.decode(errors="replace") if name else "No controller detected"
        if action:
            text = f"{action.capitalize()}  ·  {text}"
        self.input_device.set_text(text)

    def update_hint(self):
        ok, back, games, settings = {
            b"xbox": ("A", "B", "Y", "X"),
            b"nintendo": ("B", "A", "X", "Y"),
            b"ps": ("Cross", "Circle", "Triangle", "Square"),
        }.get(self.layout, ("Bottom", "Right face", "Top", "Left face"))
        if self.stack.get_visible_child_name() == "help":
            hint = f"{back} / Esc   Back     Keyboard or pointer input? Use Steam’s Gamepad layout."
        elif self.pad_count <= 0:
            hint = ("Launch through Steam with the Gamepad layout. Tap Controls to check input." if self.big else
                    "Arrows   Move     Enter   Select     Esc   Back     F11   Fullscreen")
        elif self.stack.get_visible_child_name() == "settings":
            hint = f"Up / down   Move     Left / right   Change     {back}   Back"
        elif self.window.get_focus() in self.entries:
            hint = f"Bumpers   Page      {ok}   Choose      {back}   Back      {settings}   Settings      Start   Play"
        else:
            hint = f"{games}   Games      {ok}   Select      {back}   Back      {settings}   Settings      Start   Play"
        self.hint.set_text(hint)

    def clear_highlight(self, *_):
        if self.highlight:
            self.highlight.remove_css_class("pad-focus")
            self.highlight = None

    def focus_pad(self, widget):
        self.clear_highlight()
        widget.grab_focus()
        widget.add_css_class("pad-focus")
        self.highlight = widget
        if widget in self.entries:
            self.listing.add_tick_callback(self.reveal, widget)
            if self.preview_timer:
                GLib.source_remove(self.preview_timer)
            # Wait for scrolling to settle before hashing the highlighted ROM.
            self.preview_timer = GLib.timeout_add(130, self.preview, widget)
        self.update_hint()

    def preview(self, item):
        self.preview_timer = 0
        if self.window.get_focus() == item and item in self.entries and not self.game:
            path = self.paths[self.entries.index(item)]
            if path != self.path:
                self.select(path, browsing=True)
        return False

    def reveal(self, listing, clock, item):
        if self.window.get_focus() != item:
            return False
        box = item.get_allocation()
        if item.get_width() <= 0 or box.y < 0:
            return True
        listing.get_vadjustment().clamp_page(box.y, box.y + box.height)
        return False

    def page(self, name):
        old = self.stack.get_visible_child_name()
        self.stack.set_visible_child_name(name)
        if name == "settings":
            self.show_settings()
            self.focus_pad(next(w for w in self.settings_buttons if w.get_sensitive()))
        elif name == "help":
            self.focus_pad(self.help_back)
        else:
            self.focus_pad(self.help_button if old == "help" else self.settings_button)

    def show_settings(self):
        values = (("Game fullscreen", self.fullscreen), ("HD-2D", self.hd and bool(self.profile)),
                  ("Adaptive resolution", adaptive_enabled()), ("Anisotropy", ["Off", "2×", "4×", "8×"][filter_index()]))
        for i, (name, value) in enumerate(values):
            item = self.settings_buttons[i]
            item.set_sensitive(i == 0 or bool(self.profile))
            state = value if isinstance(value, str) else "On" if value else "Off"
            item.set_label(f"{name}   ·   {state}")
        self.settings_hint.set_text("Adaptive resolution reduces GPU load." if self.profile else
                                    "Choose a game with an HD-2D profile to adjust graphics.")

    def adjust(self, index, step):
        if index and not self.profile:
            return
        try:
            if index == 0:
                self.fullscreen = not self.fullscreen
            elif index == 1:
                self.hd = not self.hd
            else:
                CONFIG.parent.mkdir(parents=True, exist_ok=True)
                if index == 2:
                    GLib.file_set_contents(str(ADAPTIVE), b"0" if adaptive_enabled() else b"1")
                else:
                    GLib.file_set_contents(str(ANISOTROPY), FILTER_LEVELS[(filter_index() + step) % len(FILTER_LEVELS)])
            self.show_settings()
        except (GLib.Error, OSError) as error:
            self.settings_hint.set_text(str(error)[:100])

    def pointer_input(self, gesture, count, x, y):
        if self.stack.get_visible_child_name() == "help":
            self.input_device.set_text(f"Pointer button {gesture.get_current_button()}  ·  Mouse or touch")

    def key(self, _, key, code, state):
        if self.stack.get_visible_child_name() == "help":
            self.input_device.set_text(f"Keyboard  ·  {Gdk.keyval_name(key) or code}")
        if key == Gdk.KEY_F11:
            if self.window.is_fullscreen():
                self.window.unfullscreen()
            else:
                self.window.fullscreen()
            return True
        command = {Gdk.KEY_Up: "up", Gdk.KEY_Down: "down", Gdk.KEY_Left: "left",
                   Gdk.KEY_Right: "right", Gdk.KEY_Escape: "back", Gdk.KEY_Page_Up: "page-up",
                   Gdk.KEY_Page_Down: "page-down"}.get(key)
        if command:
            self.navigate(command)
            return True
        return False

    def move_list(self, step, wrap=True):
        if not self.entries:
            self.focus_pad(self.refresh_button)
            return
        focus = self.window.get_focus()
        index = self.entries.index(focus) if focus in self.entries else self.selected_game
        target = index + step
        target = target % len(self.entries) if wrap else max(0, min(len(self.entries) - 1, target))
        self.focus_pad(self.entries[target])

    def navigate(self, command):
        focus = self.window.get_focus()
        page = self.stack.get_visible_child_name()
        if page != "home":
            if command in ("back", "settings") or (page == "help" and command == "select"):
                self.page("home")
            elif page == "settings":
                items = [w for w in self.settings_buttons if w.get_sensitive()]
                index = items.index(focus) if focus in items else 0
                if command in ("up", "down"):
                    self.focus_pad(items[(index + (1 if command == "down" else -1)) % len(items)])
                elif command == "select":
                    items[index].emit("clicked")
                elif command in ("left", "right") and items[index] != items[-1]:
                    self.adjust(self.settings_buttons.index(items[index]), 1 if command == "right" else -1)
            return
        in_list = focus in self.entries
        if command == "games":
            self.refresh()
        elif command == "settings":
            if in_list:
                focus.emit("clicked")
            self.page("settings")
        elif command == "back":
            if in_list or focus == self.refresh_button:
                self.focus_pad(self.primary() if self.start.get_sensitive() else self.exit_button)
            else:
                self.focus_pad(self.exit_button)
        elif command == "start":
            if in_list:
                focus.emit("clicked")
            if self.start.get_sensitive():
                self.primary().emit("clicked")
        elif command == "select":
            if isinstance(focus, Gtk.Button) and focus.get_sensitive():
                focus.emit("clicked")
        elif command in ("page-up", "page-down"):
            self.move_list(-6 if command == "page-up" else 6, wrap=False)
        elif in_list or focus == self.refresh_button:
            if command == "right" and in_list:
                focus.emit("clicked")
            elif command == "right":
                self.focus_pad(self.primary() if self.start.get_sensitive() else self.settings_button)
            elif command == "left":
                self.focus_pad(self.refresh_button)
            elif in_list:
                self.move_list(1 if command == "down" else -1)
            else:
                self.move_list(0)
        else:
            play = [w for w in (self.resume, self.start) if w.get_visible() and w.get_sensitive()]
            actions = [self.settings_button, self.help_button, self.exit_button]
            row = play if focus in play else actions
            index = row.index(focus) if focus in row else 0
            if command == "left" and index == 0:
                self.move_list(0)
            elif command in ("left", "right"):
                self.focus_pad(row[(index + (1 if command == "right" else -1)) % len(row)])
            elif command in ("up", "down"):
                other = actions if row is play else play
                if other:
                    self.focus_pad(other[min(index, len(other) - 1)])
                else:
                    self.move_list(0)

    def primary(self):
        return self.resume if self.resume.get_visible() else self.start

    def games(self):
        try:
            files = sorted((p for p in GAMES.iterdir() if p.suffix.lower() in (".sfc", ".smc")
                            and not p.is_symlink() and p.is_file()), key=lambda p: p.name.casefold()) if GAMES.is_dir() else []
            external = [] if FLATPAK else [p for p in self.recent if p.parent != GAMES and p.is_file()]
            return external + files
        except OSError as error:
            self.error(str(error))
            return []

    def refresh(self, initial=False):
        self.stack.set_visible_child_name("home")
        games = self.games()
        self.count.set_text(f"Games  ·  {len(games)}")
        self.entries = []
        rows = column(6)
        for path in games:
            item = button(path.stem, lambda _, p=path: self.select(p))
            item.get_child().set_ellipsize(Pango.EllipsizeMode.MIDDLE)
            item.get_child().set_xalign(0)
            item.set_tooltip_text(str(path))
            rows.append(item)
            self.entries.append(item)
        if not games:
            empty = label("Add .sfc or .smc files to ~/Games/snes2DHD, then refresh the library.", "detail")
            empty.set_wrap(True)
            rows.append(empty)
        self.listing.set_child(Gtk.Viewport(child=rows, scroll_to_focus=False))
        self.paths = games
        current = self.path or next(iter(self.recent), None)
        self.select(current if current in games else games[0] if games else None)
        if not initial:
            self.move_list(0)

    def close(self, *_):
        self.stop_input()
        self.persist()
        return False

    def persist(self):
        data = {**self.prefs, "recent": list(map(str, self.recent)), "hd": self.hd, self.screen_key: self.fullscreen}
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

    def select(self, path, browsing=False):
        self.stack.set_visible_child_name("home")
        self.path = path
        self.profile = None
        self.status.remove_css_class("error")
        self.status.set_text("")
        valid = False
        if path:
            try:
                if not path.is_file() or not 0 < path.stat().st_size <= 16 * 1024 * 1024 + 512:
                    raise ValueError("File missing or invalid size. Choose a different ROM.")
                if not os.access(path.parent, os.W_OK):
                    raise ValueError("Games folder is read-only. Saves need write access.")
                with path.open("rb") as src:
                    self.profile = self.profiles.get(hashlib.file_digest(src, "sha256").hexdigest())
                valid = True
            except (OSError, ValueError) as error:
                self.error(str(error))
        self.selected_game = self.paths.index(path) if path in self.paths else 0
        for i, item in enumerate(self.entries):
            if i == self.selected_game:
                item.add_css_class("selected")
            else:
                item.remove_css_class("selected")
        self.title.set_text(path.stem if path else "Choose a game")
        self.title.set_tooltip_text(str(path) if path else None)
        self.detail.set_text((f"{PROFILES[self.profile]}  ·  HD-2D available" if self.profile else "Stock 2D") if path else "Library empty")
        self.start.set_sensitive(valid)
        saved = valid and Path(str(path) + ".state").is_file()
        self.resume.set_visible(saved)
        self.start.remove_css_class("primary")
        self.primary().add_css_class("primary")
        if valid:
            hint = "Pause game · Hold View + Menu for 1 s or tap the top left."
            if saved:
                hint += " Resume loads your quick save."
            elif self.profile:
                hint += " R3 switches views."
            self.status.set_text(hint)
            if not browsing:
                self.remember()
        if not browsing:
            self.focus_pad(self.primary() if valid else self.refresh_button)

    def remember(self):
        self.recent = [self.path] + [p for p in self.recent if p != self.path][:5]

    def open_rom(self, *_):
        self.picking = True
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
            self.picking = False
            try:
                path = picker.open_finish(result).get_path()
                if path:
                    self.path = Path(path)
                    self.recent = [self.path] + [p for p in self.recent if p != self.path][:5]
                    self.refresh(initial=True)
                else:
                    self.error("Select a local file.")
            except GLib.Error as error:
                if not error.matches(Gtk.dialog_error_quark(), Gtk.DialogError.DISMISSED):
                    self.error(error.message)
        dialog.open(self.window, None, chosen)

    def launch(self, resume):
        if self.game or not self.path:
            return
        self.remember()
        self.persist()
        args = game_args(self.path, self.profile, self.hd, self.fullscreen, resume)
        self.stop_input()
        try:
            self.game = Gio.Subprocess.new(args, Gio.SubprocessFlags.STDERR_PIPE)
        except GLib.Error as error:
            self.start_input()
            self.error(error.message)
            return
        self.window.hide()
        self.game.communicate_utf8_async(None, None, self.finished)

    def finished(self, game, result):
        self.game = None
        self.window.present()
        self.select(self.path)
        self.start_input()
        try:
            _, _, log = game.communicate_utf8_finish(result)
            if not game.get_successful() or "sram save:" in log or "HD-2D unavailable" in log:
                self.error(log.strip() or "Game closed unexpectedly.")
        except GLib.Error as error:
            self.error(error.message)


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--big-picture", dest="big", action="store_true", default=None)
    mode.add_argument("--windowed", dest="big", action="store_false")
    raise SystemExit(Launcher(parser.parse_args().big).run([]))
