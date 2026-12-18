![snes2DHD · original concept artwork](./assets/branding/banner.png)

# snes2DHD

**Press F2 to switch between Stock 2D and HD-2D in the same scene.** This open-source SNES emulator builds a lit 3D scene from the game’s own backgrounds and sprites. Switch views without restarting, patching your game or changing saves.

[**Desktop Preview 4**](https://github.com/nissifield/snes2DHD/releases/tag/desktop-preview-4) · [Download Linux x86-64](https://github.com/nissifield/snes2DHD/releases/download/desktop-preview-4/snes2dhd-desktop-linux-x86_64.tar.gz) · [Quick start](#quick-start) · [Report a visual issue](https://github.com/nissifield/snes2DHD/issues/new/choose)

## Choose your fullscreen resolution

Desktop Preview 4 lets you switch **Adaptive HD-2D resolution** on or off in the launcher or under **Esc → Adaptive resolution**. Leave it on for smoother play on demanding displays. Switch it off to restore native scene resolution. Both games remember the same choice. [Read the change notes](./docs/desktop-preview.md#what-changed).

## See the difference

Each pair shows one emulated frame rendered twice at 1440 × 1080. The banner is concept art. These screenshots show Desktop Preview 2, before the new scenery filter and automatic resolution changes.

### Chrono Trigger · Millennial Fair

Look at the fountain and the striped awnings. The camera tips the square into perspective while the characters stay upright and cast shadows across the paving.

| Stock 2D | HD-2D |
| :---: | :---: |
| ![Crono at the fountain in Leene Square in Stock 2D](https://github.com/nissifield/snes2DHD/releases/download/desktop-preview-2/view-fair-stock.png) | ![Crono at the fountain in Leene Square in HD-2D](https://github.com/nissifield/snes2DHD/releases/download/desktop-preview-2/view-fair-hd.png) |

### Chrono Trigger · Morning in Truce

The renderer locates the bedroom window in the live scene. Light falls across the floor and dust drifts through the sunbeams.

| Stock 2D | HD-2D |
| :---: | :---: |
| ![Window light in Crono’s bedroom in Stock 2D](https://github.com/nissifield/snes2DHD/releases/download/desktop-preview-2/view-window-stock.png) | ![Window light in Crono’s bedroom in HD-2D](https://github.com/nissifield/snes2DHD/releases/download/desktop-preview-2/view-window-hd.png) |

### Terranigma · Crysta

In the Elder’s house, selected wall and furniture tiles gain depth. Look at the table edges, the doorway and the shadows under the characters.

| Stock 2D | HD-2D |
| :---: | :---: |
| ![Ark beside the dining table in the Elder’s house in Stock 2D](https://github.com/nissifield/snes2DHD/releases/download/desktop-preview-2/view-hall-stock.png) | ![Ark beside the dining table in the Elder’s house in HD-2D](https://github.com/nissifield/snes2DHD/releases/download/desktop-preview-2/view-hall-hd.png) |

<details>
<summary>More HD-2D screenshots · Gato, Crysta village and the world map</summary>

**Gato at the fair.** The command window keeps its original lettering and shaded background. The camera faces the battlefield straight on while the window is open.

![Gato battle with Attack, Tech, Item and the HP and MP panel](https://github.com/nissifield/snes2DHD/releases/download/desktop-preview-2/view-gato-hd.png)

**Crysta village.** Ark stays sharp while the roof and distant grass soften outside the Elder’s house.

![Ark beside a cottage and autumn trees in Crysta](https://github.com/nissifield/snes2DHD/releases/download/desktop-preview-2/view-crysta-hd.png)

**Truce.** A gentler camera angle keeps paths and coastlines easy to follow.

![Chrono Trigger world map near Truce](https://github.com/nissifield/snes2DHD/releases/download/desktop-preview-2/view-truce-hd.png)

</details>

## Quick start

1. Extract the desktop archive and open the `snes2dhd` folder. Run `python3 launcher.py`.
2. Choose **Open ROM…**, select your own legally obtained `.sfc` or `.smc` in a writable folder, enable **HD-2D** and choose **Start game**.
3. Press **F2** during gameplay to compare views. **HD-2D on standby** means the current screen uses Stock 2D. The renderer switches back automatically.

The desktop build targets **Fedora 45** with SDL3, Python 3.11+, PyGObject and GTK 4.10+. HD-2D requires Vulkan. The launcher recognises specific file revisions. Other revisions use Stock 2D. No games or saves are included.

The [Chrono Trigger US profile](https://github.com/nissifield/snes2DHD/tree/desktop-preview-4/profiles/chrono-trigger-us) covers the opening, Truce and the fair, including the Gato battle. The launcher also recognises Schala Edition v2.2. The [Terranigma PAL/EU profile](https://github.com/nissifield/snes2DHD/tree/desktop-preview-4/profiles/terranigma-eu) includes Crysta and the Elder’s house, with support for Redux v1.9.3. Later areas use a mix of scene rules and general presets. Neither game has been tested end to end.

**Esc** or the controller **Guide** button opens the pause menu. **F11** switches fullscreen. **F5** replaces the quick save and **F9** restores it. Quick saves (`.state`) and in-game saves (`.srm`) live beside your ROM. Back up both before changing builds.

<details>
<summary>Keyboard and gamepad controls</summary>

| Key | Gamepad | Button |
| --- | --- | --- |
| Arrow keys | D-pad / Left stick | D-pad |
| Z / X | South / East | B / A |
| A / S | West / North | Y / X |
| Q / W | Left / Right shoulder | L / R |
| Enter | Start | Start |
| Right Shift | Back / Select | Select |

</details>

## Build and contribute

The showcase is a [tagged preview](https://github.com/nissifield/snes2DHD/tree/desktop-preview-4). For its exact sources and build instructions, see the [desktop guide](https://github.com/nissifield/snes2DHD/tree/desktop-preview-4/docs/desktop-preview.md). You can also try the [original demo scenes](./docs/m2-preview.md) without a commercial game.

Built on the [ares SNES core](https://github.com/ares-emulator/ares), snes2DHD reads live layers, sprite priorities and colour effects. A JSON profile selects camera angles, lighting and tiles to raise into geometry. The desktop frontend uses SDL3 and Vulkan. With no matching profile the game runs in Stock 2D.

[Playtesting guide](./docs/playtesting.md) · [Start a game profile](./docs/m3-profiling.md#try-a-new-game) · [Contribution guide](./CONTRIBUTE.md) · [Design](./docs/design.md) · [Roadmap](./ROADMAP.md)

## Licences and credits

Project-original code is **AGPL-3.0-or-later**; profiles and project-original assets are **CC BY-SA 4.0**. See [NOTICE](./NOTICE) for the licence map and third-party notices.

- **[ares](https://github.com/ares-emulator/ares) — ISC:** the SNES emulation core, developed by the ares team, Near and other contributors, vendored at a pinned commit. Its copyright and licence notices are preserved in [external/ares/LICENSE](./external/ares/LICENSE).
- **[bsnes-hd](https://github.com/DerKoun/bsnes-hd) — GPL-3.0-only:** Mode 7 HD components (`src/core/bsnes_hd_*`), Copyright (c) 2004–2021 Near and DerKoun, combined with snes2DHD's AGPL-3.0-or-later code under GPLv3 §13 / AGPLv3 §13. Its licence text is preserved in [LICENSES/GPL-3.0-only.txt](./LICENSES/GPL-3.0-only.txt); see [NOTICE](./NOTICE) for commit provenance.
- **ponytail — MIT:** the project's minimal-code contribution rules.
- **Inspiration:** 3dSen by Geod Studio and Octopath Traveler's HD-2D look.

snes2DHD is not affiliated with Nintendo, Square Enix or Quintet.

Gameplay screenshots show output from user-supplied games. The respective rights holders retain ownership of the game artwork.
