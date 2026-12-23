snes2DHD  /  Desktop Preview 4  /  Gaming Mode startup and controls (r7)
Chrono Trigger US and Terranigma PAL/EU
Linux x86-64  ·  Fedora 45  ·  SDL3 + Vulkan

BIG PICTURE AND GAMEPADS

Run python3 launcher.py --big-picture to start the fullscreen library.
Steam shortcuts with SteamGameId or SteamAppId use this layout automatically.
Use --windowed to override it, or F11 in the launcher to toggle fullscreen.
Windowed desktop mode includes Open ROM… and remembers up to six recent
files. Both modes list .sfc and .smc games in ~/Games/snes2DHD and show
recent games from other folders. Keep liblauncher_pad.so beside the player.

Use Steam Input's Gamepad layout when launching through Steam. The built-in
pad and external SDL gamepads share player one and can reconnect during play.
Use the D-pad or left stick to move. Hold up/down to scroll, or press the
bumpers to skip six games. Press Start to play or resume the highlighted game.
Choose Start game for a fresh boot. Hold View + Menu (Select + Start)
together on one pad for one second to pause. Release both before repeating.
The simultaneous press is reserved for the emulator. Alternatively, tap
or click the top left corner during play, click L3 or squeeze both triggers.
Try controller shortcuts in Controls to see Menu. R3 switches views.

Face buttons by position:
  Bottom   Select     Right   Back      Top   Games     Left   Settings
  Xbox     A / B / Y / X       DualSense   Cross / Circle / Triangle / Square
  Switch   B / A / X / Y       Steam Input can change the reported layout.

Press left/right in Settings to change values. From the main controls,
Back highlights Exit. Select it to return to Steam. If no pad is detected,
check the shortcut's Steam Input layout and the controller connection.

ADAPTIVE RESOLUTION

You can now turn adaptive HD-2D resolution on or off in the launcher
or pause menu. Both games share the setting. Leave it on to let the
scene step down to 1440p or 1080p under heavy GPU load. Turn it off
to restore native resolution. The player may skip late video frames
to keep the music and game running on time.

Upgrading from a previous build? Back up your .state and .srm files and
extract this build into a fresh folder. Use its profiles and launcher.

FIRST RUN

Keep the extracted folder together. Open a terminal in it and run

    python3 launcher.py

The launcher needs Python 3.11+, PyGObject and GTK 4.10+. The emulator
needs SDL3. HD-2D needs a Vulkan driver. On Fedora 45 the desktop packages
are SDL3, python3-gobject, gtk4 and vulkan-loader. Install the Vulkan
driver for your GPU if needed.

For an applications menu shortcut, run python3 install.py after moving
the folder to its permanent location. The shortcut points to this copy.

PLAY

Choose Open ROM… and select your own .sfc or .smc in a writable folder.
The launcher matches the file to a profile, including supported revisions
of Schala Edition v2.2 and Terranigma Redux v1.9.3. Other revisions can
play in Stock 2D. This package contains no games or saves.

Enable HD-2D and choose Start game. Some title, setup and menu screens
use Stock 2D automatically. Try F2 in the sunlit bedroom in Chrono Trigger
or outside the Elder's house in Crysta. Both views share the same game.

    F2              Switch between HD-2D and Stock 2D
    F3              Cycle HD-2D anisotropy (Off, 2x, 4x, 8x)
    F11             Toggle fullscreen
    Esc             Open the pause menu
    F5 / F9         Replace the quick save / load it

Adaptive HD-2D resolution defaults to On. Use the launcher switch or
Esc → Adaptive resolution to turn it off and restore native resolution.
The GPU may then skip more video frames to keep audio on time. Turning
it back on restarts measurement. Both games share the saved setting.

Anisotropy starts at Off, including when upgrading from the old On/Off
switch. Choose Off, 2x, 4x or 8x in the launcher. In HD-2D, press F3 or
select Anisotropy in the pause menu to cycle through supported levels.
Both games share the saved level in the anisotropy file next to desktop.json.
Adaptive filtering on angled scenery stays active at every level.

See Controls in the launcher for the keyboard and gamepad layout.
Close the game to return to the launcher.

SAVES AND UPGRADES

Resume state opens your last quick save. Quick saves use .state next to
the ROM. In-game saves use a separate .srm file. Back up both before
changing builds. Save states may be incompatible across preview versions.
Recent files and preferences live in $XDG_CONFIG_HOME/snes2dhd/desktop.json
or ~/.config/snes2dhd/desktop.json.

FEEDBACK AND SOURCE

https://github.com/nissifield/snes2DHD/releases/tag/desktop-preview-4
https://github.com/nissifield/snes2DHD/issues/new/choose

For visual issues, include the scene, your GPU, whether F2 helps and the
first eight characters of the ROM's SHA-256. Keep ROMs and saves private.
See NOTICE for credits and licences.

TERRANIGMA INVENTORY

Use SNES Select (View on a standard Steam Input layout) to enter the
box once unlocked. The center, weapon, armor and item rooms automatically
use Stock 2D so equipment and the cursor stay aligned. Your HD-2D setting
is preserved. HD-2D resumes on supported gameplay screens when you leave.

STEAM INPUT ON STEAM DECK AND LEGION GO S

Use the same Steam Library shortcut in Desktop and Gaming Mode. Apply the
Gamepad template for that shortcut. Opening the launcher outside Steam
can leave handheld controls in the desktop keyboard and mouse layout.
In Controls, press D-pad Down. Look for Down and the controller name.
If you see Keyboard or Pointer while using the built-in controls, check
the shortcut's template and reopen it through Steam.
