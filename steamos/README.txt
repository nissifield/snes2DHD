snes2DHD · Desktop Preview 4 for SteamOS x86-64
Handheld pause controls (r6) · 23 December 2026

In Desktop Mode, save the .flatpak file to Downloads. Open Konsole and run

    cd ~/Downloads
    flatpak install --user --or-update ./snes2DHD-Preview4-SteamOS-r6-x86_64.flatpak
    flatpak run io.github.nissifield.snes2DHD

Allow the GNOME 50 runtime download from Flathub if prompted. The app runs
natively. Leave Steam's compatibility tool unchecked. This preview is
unsigned and does not update through Steam.

The first launch creates Games/snes2DHD in your home folder. In Dolphin,
copy your own uncompressed .sfc or .smc files directly into that folder.
Press the top face button to refresh the list or choose Refresh. Hold up
or down to scroll. Bumpers jump six games. Start plays or resumes the
highlighted entry. Choose Start game for a fresh boot. The fullscreen
launcher remembers your last game. For a window in Desktop Mode, run
    flatpak run io.github.nissifield.snes2DHD --windowed
HD-2D requires Vulkan and a supported file revision. The two included
profiles cover parts of Chrono Trigger US and Terranigma PAL. Other files
use Stock 2D. Some screens temporarily show Stock 2D even with HD enabled.

In desktop Steam choose Games > Add a Non-Steam Game, select snes2DHD
and add it. Return to Gaming Mode and launch it from Library > Non-Steam.
If the app is missing from the list, add /usr/bin/flatpak and set the
shortcut's Launch Options to  run io.github.nissifield.snes2DHD

For Legion Go S or Steam Deck built-in controls, use the Gamepad template
in Steam Input. For a GameSir, PS5 DualSense or Nintendo Switch Pro
controller, connect it to SteamOS and choose Gamepad for that controller
as well. If your GameSir offers XInput mode, try it if detection fails.
The launcher shows how many SDL gamepads it sees. All pads share player
one. You can connect or disconnect a controller while playing.

Use the D-pad or left stick to move. With a standard positional layout,
the face buttons in the launcher and pause menu are:

                         Select      Back       Games (launcher)
Legion Go S / Steam Deck    A          B          Y
GameSir (Xbox layout)       A          B          Y
DualSense                   Cross      Circle     Triangle
Switch Pro                  B          A          X

Steam Input remapping, including Nintendo button layout, can change the
labels. Select uses the bottom button, Back the right, Games the top.
The left face button opens Settings. Use up/down to move and left/right
to change an option. Back returns to the main controls, then highlights
Exit. Press Select to quit. Prompts follow the layout reported by SDL.

In gameplay, bottom/right/left/top map to SNES B/A/Y/X. Bumpers are L/R.
Menu/View, Options/Create or +/− are SNES Start/Select.

OPEN THE SNES2DHD MENU DURING PLAY

Look for r6 in the launcher footer. With a game running, hold View + Menu
(SNES Select + Start) together for one second on the same pad. Release
both before using the shortcut again. These buttons work individually
as before. The emulator reserves the simultaneous press for its menu.

You can also tap or click the top left corner of the screen during play.
Tap a menu row or use the D-pad and bottom face button. Choose Resume
to continue. L3, both triggers together and Esc still work.

To test a shortcut before playing, open Controls and try it there.
For controller shortcuts, look for Menu next to the controller name.

Click the right stick (R3) to switch views with a supported profile.
Choose Close game and confirm to return to the launcher.
Keyboard alternatives are Esc for pause, Enter to select and F2 for views.

If you see no gamepad, check Steam Input for this shortcut and use
Flatpak 1.15.6 or newer for input device access. This preview was tested
with virtual SDL controllers. Physical devices and firmware vary.

Back up .srm and .state files next to your game before replacing a build.
A quick save replaces the previous .state. Exit via the pause menu to
allow in-game saves to flush. No games, saves or keys are included.
The app requests display, audio, GPU, input devices, read-only udev data
and the games folder. It has no network permission.

Remove the Steam shortcut separately and uninstall with
    flatpak uninstall --user io.github.nissifield.snes2DHD
Your Games/snes2DHD folder stays in place.

Based on https://github.com/nissifield/snes2DHD/tree/desktop-preview-4
Commit 4b2f97860a29195df5ae49f463488919e8ccb091
Changes cover the launcher, fullscreen default, controllers, Terranigma
inventory and Flatpak packaging. See LICENSE, NOTICE and the bundled licence files.

TERRANIGMA INVENTORY

Use SNES Select (View on a standard Steam Input layout) to enter the
box once unlocked. The center, weapon, armor and item rooms automatically
use Stock 2D so equipment and the cursor stay aligned. Your HD-2D setting
is preserved. HD-2D resumes on supported gameplay screens when you leave.

STEAM INPUT ON STEAM DECK AND LEGION GO S

Launch the installed build from its Steam shortcut in Gaming Mode. Select
the Gamepad template for this shortcut. Open Controls and press the D-pad.
The last direction and controller name should appear. Steam Input may
show the built-in controls as an Xbox or virtual pad. If you see No gamepad,
check the template and reopen the shortcut. Desktop controls can act as
a mouse or keyboard when launched outside Steam.
