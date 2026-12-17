# Chrono Trigger HD-2D

This CC BY-SA 4.0 profile matches the US game with or without the tested
512-byte copier header, and Schala Edition v2.2. The desktop launcher
selects a profile by hashing the entire file. For a direct launch, use
`build/snes2dhd --profile profiles/chrono-trigger-us/profile.json --hd "$ROM"`.

Press F2 to compare views. HD-2D waits on the title, battle speed selection,
naming and inventory screens, then resumes automatically. If a later scene
looks wrong, F2 returns to stock graphics without resetting the game.

The desktop build uses the display's pixel density and keeps the game at
4:3. At 1440p the game area is 1920×1440. At 4K it is 2880×2160.
Characters keep their square pixels under the shared [HD-2D focus settings](../../docs/pixel-focus.md). A narrow cosine filter blends colours
only where a display pixel straddles an edge within the same sprite.
The angled scenery softens into the distance with a lighter tilt-shift
effect along the bottom edge. Text overlays and Stock 2D keep nearest sampling.
Exposure follows the Stock 2D palette with a soft roll-off for highlights.

The location word at $7E0100 selects Crono's bedroom ($0002), the ground
floor ($0001), the 1000 AD world map ($01F0) and Leene Square's market
($0005). The house and market use tile hashes to raise selected details.
The map has a gentler camera angle. The fair market and the bell plaza
($01B7) use moving sunlight with no bloom, haze or rim light.
The desktop renderer interpolates the fountain and flag tiles over
eight emulated frames. These tiles stay at a fixed depth as the art changes.
In Crono's house the renderer finds the bright window beneath the light
layer and projects rays and drifting dust from it.
The standard 60-line dialogue text bands at rows 18 and 141 also bring
their BG1 panels forward. Battle command and message windows use the
finished Stock 2D rows, including their borders, gradients and lettering.
While they are visible, an orthographic camera aligns the HD battlefield
with the windows at either edge of the screen.

Other locations use scene-specific lighting for forests, hearths, caves,
moonlight, snow and metal surfaces.
Unsupported frames fall back to stock.

The lighting choices are tied to this profile's game and scene IDs in
`src/scene/scene_builder.cpp`. They require the matching desktop build.

In the tested menus $7E001B, $7E0012 and $7E1C00 were all zero. The
three-part match takes priority over the location retained under a menu.
This is a heuristic. The standard US game was checked through the opening
and the fair. The Gato fight was checked with the command panel at either
edge, the Tech and Item menus, the opening animation and the reward message.
Schala Edition was checked in the opening bedroom. Coverage of later eras,
other battles and endings is unverified.
