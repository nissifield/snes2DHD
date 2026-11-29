![snes2DHD — original HD-2D concept art](./assets/branding/banner.png)

# snes2DHD

An open-source SNES emulator being built to present unmodified games in an HD-2D style.

**Built on [ares](https://github.com/ares-emulator/ares).** snes2DHD uses the ares SNES emulation core, developed by the ares team, Near and other contributors. Our work builds on their emulator rather than reimplementing SNES emulation.

**Pre-alpha — experimental Linux builds.**

The SDL3 frontend plays supported cartridges in stock 2D with audio, controller input and save states. The [M2 Linux preview](./docs/m2-preview.md) adds an experimental Vulkan renderer and original demos for flat layers, sprites and Mode 7.

The banner is original concept art, not emulator output.

## What HD-2D means here

The planned renderer combines **flat**, Octopath-like pixel sprites and layers in lit 3D scenes with **voxel**, 3dSen-like extruded tiles and sprites. Per-game profiles will choose and mix both styles within a game, tuning geometry, lighting and camera placement. **No profile = stock 2D.**

Our first showcase targets are **Terranigma (PAL/EU)** and **Chrono Trigger (US)** — comparison shots coming in M3.

## Play

Bring your own legally obtained ROM or generate the original test scenes from the [M2 preview guide](./docs/m2-preview.md). Linux previews are on the [releases page](https://github.com/nissifield/snes2DHD/releases) with a binary tarball, the matching source tarball and `SHA256SUMS`.

The Linux x86-64 binary needs a Fedora 44-era runtime and SDL3 from your distribution. The M2 preview uses Vulkan for HD-2D. Press **F2** with a matching profile to switch modes, **F5** to save and **F9** to load.

Controller 1 uses the keyboard or the first connected standard gamepad while the window has focus:

| Key | Gamepad | Button |
| --- | --- | --- |
| Arrow keys | D-pad / Left stick | D-pad |
| Z / X | South / East | B / A |
| A / S | West / North | Y / X |
| Q / W | Left / Right shoulder | L / R |
| Enter | Start | Start |
| Right Shift | Back / Select | Select |

Follow the [playtesting guide](./docs/playtesting.md) to compare profile output with stock 2D and report problems.

## Contribute in 2 minutes

Pick a small task card, paste its prompt into your AI tool, and open a PR. Coding agents and browser chats are both welcome: [start here](./CONTRIBUTE.md).

## Planned architecture

```mermaid
flowchart TD
    ROM[Your ROM] --> Core["ares SNES core — pinned, small tap patch set"]
    Core -->|"PPU register and VRAM/OAM/CGRAM writes with scanlines; selected WRAM bytes"| Tap[Tap adapter]
    Tap --> Frame["FrameState — plain, serialisable data"]
    Frame --> Builder[Scene builder]
    Profile[JSON profile] --> Builder
    Builder --> Scene["Scene — planes, billboards, voxel meshes, lights, camera"]
    Scene --> GPU["SDL3 GPU renderer — Vulkan / D3D12 / Metal"]
    GPU --> FX["Post FX — depth of field, bloom, tilt-shift, shadows"]
    FX --> Window[SDL3 window]
    Input[SDL3 input] --> Core
    Core -->|Audio directly| Audio[SDL3 audio]
```

Real-game FrameState dumps stay local. Repository test fixtures will use synthetic data only.

## Roadmap

| Milestone | Planned outcome |
| --- | --- |
| M0 — Repo & agent team | Contribution docs, task cards, review and CI setup |
| M1 — It plays | ares core, stock 2D frontend, Linux technical previews |
| M2 — Flat HD-2D | Planes, billboards, lighting and post effects |
| M3 — Showcase profiles v1 | Terranigma and Chrono Trigger opening areas; comparison shots |
| M4 — Voxel mode | Voxel geometry mixed with flat elements |
| M5 — Profile inspector | In-app profile editing |

See [ROADMAP.md](./ROADMAP.md) for milestone outcomes and [docs/design.md](./docs/design.md) for the full design.

## Licences and credits

Project-original code is **AGPL-3.0-or-later**; profiles and project-original assets are **CC BY-SA 4.0**. See [NOTICE](./NOTICE) for the licence map and third-party notices.

- **[ares](https://github.com/ares-emulator/ares) — ISC:** the SNES emulation core, developed by the ares team, Near and other contributors, vendored at a pinned commit. Its copyright and licence notices are preserved in [external/ares/LICENSE](./external/ares/LICENSE).
- **[bsnes-hd](https://github.com/DerKoun/bsnes-hd) — GPL-3.0-only:** Mode 7 HD components (`src/core/bsnes_hd_*`), Copyright (c) 2004–2021 Near and DerKoun, combined with snes2DHD's AGPL-3.0-or-later code under GPLv3 §13 / AGPLv3 §13. Its licence text is preserved in [LICENSES/GPL-3.0-only.txt](./LICENSES/GPL-3.0-only.txt); see [NOTICE](./NOTICE) for commit provenance.
- **ponytail — MIT:** the project's minimal-code contribution rules.
- **Inspiration:** 3dSen by Geod Studio and Octopath Traveler's HD-2D look.

snes2DHD is not affiliated with Nintendo, Square Enix or Quintet.
