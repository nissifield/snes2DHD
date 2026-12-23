# SPDX-License-Identifier: AGPL-3.0-or-later
"""Exercise an extracted desktop bundle or installed Flatpak on a virtual display."""
import ctypes as c
import sys
import tempfile
import time
import shutil
from unittest.mock import Mock, patch
from pathlib import Path

sys.path.insert(0, sys.argv[1])
import launcher as m

def spin(ms=90):
    until = time.monotonic() + ms / 1000
    while time.monotonic() < until:
        m.GLib.MainContext.default().iteration(False)
        time.sleep(.002)

def attach():
    pad = helper.attach()
    assert pad
    spin()
    return c.c_void_p(pad)

def press(button, ms=80):
    assert helper.SDL_SetJoystickVirtualButton(pad, button, 1)
    spin(ms)
    if app.listening:
        assert helper.SDL_SetJoystickVirtualButton(pad, button, 0)
        spin()

def visible():
    focus = app.window.get_focus()
    box = focus.get_allocation()
    adj = app.listing.get_vadjustment()
    assert box.y >= adj.get_value() - 1 and box.y + box.height <= adj.get_value() + adj.get_page_size() + 1
    assert app.title.get_text() == focus.get_label()

def limited(*args):
    cmd = original(*args)
    return cmd[:1] + ['--quit-after', '25'] + cmd[1:]

tmp = tempfile.TemporaryDirectory()
m.GAMES = Path(tmp.name)
m.CONFIG = m.GAMES / 'desktop.json'
m.ANISOTROPY = m.GAMES / 'anisotropy'
m.ADAPTIVE = m.GAMES / 'adaptive-resolution'
helper = c.CDLL(sys.argv[2])
helper.attach.restype = c.c_void_p
app = m.Launcher()
assert app.register(None)
# A missing image service must not prevent the launcher from opening.
with patch.object(m.Gdk.Texture, 'new_from_filename', side_effect=m.GLib.Error("image unavailable")) as load:
    app.activate()
    load.assert_called_once_with(str(m.ROOT / "banner.png"))
for _ in range(50):
    spin(100)
    if app.window.is_active() and app.window.get_frame_clock().get_frame_counter() > 0:
        break
assert app.window.is_active() and app.listening
assert app.window.is_fullscreen() == app.big
assert not app.start.get_sensitive()
first = attach()
pad = attach()
assert app.pad_count == 2
for i in range(30):
    shutil.copyfile(sys.argv[3], m.GAMES / f"Demo {i:02}.sfc")
press(3)
assert app.window.get_focus() == app.entries[0]
assert "View + Menu" in app.status.get_text() and "top left" in app.status.get_text()
press(7)  # L3 only reports input in the launcher.
assert app.window.get_focus() == app.entries[0]
press(10)
press(10)
assert app.window.get_focus() == app.entries[12]
visible()
press(12, 720)
spin(220)
visible()
assert app.selected_game >= 15
assert helper.SDL_SetJoystickVirtualAxis(pad, 1, -24000)
spin()
assert helper.SDL_SetJoystickVirtualAxis(pad, 1, 0)
spin()
visible()
print('Library navigation OK', app.window.get_width(), app.window.get_height(), app.hint.get_text())
press(0)
assert app.window.get_focus() == app.start
press(2)
assert app.stack.get_visible_child_name() == 'settings'
before = app.fullscreen
press(14)
assert app.fullscreen != before
press(13)
assert app.fullscreen == before
press(1)
press(14)
press(0)
assert app.stack.get_visible_child_name() == 'help'
app.pointer_input(Mock(get_current_button=lambda: 1), 1, 10, 10)
assert app.input_device.get_text().startswith("Pointer button 1")
assert app.key(None, m.Gdk.KEY_Down, 0, 0)
assert app.input_device.get_text() == "Keyboard  ·  Down"
assert "Gamepad" in app.hint.get_text()
press(12)
assert app.input_device.get_text().startswith("Down  ·  ")
assert app.pad.pad_name().decode() in app.input_device.get_text()
for button in (4, 6):
    assert helper.SDL_SetJoystickVirtualButton(pad, button, 1)
spin(850)
assert app.input_device.get_text().startswith("Menu  ·  ")
assert app.stack.get_visible_child_name() == 'help' and not app.game
for button in (4, 6):
    assert helper.SDL_SetJoystickVirtualButton(pad, button, 0)
press(12)
assert app.input_device.get_text().startswith("Down  ·  ")
for value in (32767, -32768):
    for axis in (4, 5):
        assert helper.SDL_SetJoystickVirtualAxis(pad, axis, value)
    spin()
assert app.input_device.get_text().startswith("Menu  ·  ")
assert app.stack.get_visible_child_name() == 'help'
press(1)
print('Settings and help OK')
original = m.game_args
m.game_args = limited
press(6)
assert app.game and not app.listening
for i in range(100):
    if not app.game:
        break
    spin(100)
spin(300)
assert app.listening and not app.game and app.window.is_active()
assert not app.status.has_css_class("error"), app.status.get_text()
pad = attach()
press(1)
assert app.highlight == app.exit_button
press(0)
assert not app.window.is_visible()
print('Controller launch, return, reconnect and exit OK')
