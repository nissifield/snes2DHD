# Terranigma (PAL/EU) 2D-HD Profile

Licensed under **CC BY-SA 4.0**. Contains no ROM data or game art.

## Playing in HD-2D

Load the profile with the matching PAL ROM. Press **F2** to enable HD-2D and **F11** to toggle fullscreen. When the title says **HD-2D on standby**, the current screen uses stock rendering. HD-2D resumes automatically on supported gameplay screens. **F9** reloads your last **F5** save state.

Stock and HD-2D share a 4:3 display area. The PAL presentation removes the emulator's border padding and retains the game's own masks. The [HD-2D pixel focus reference](../../docs/pixel-focus.md) keeps Ark and NPCs sharp. Distant rooflines soften more than the foreground. Focus stays fixed at the camera target as characters move. The HUD and dialogue render after the lighting and blur passes.

## What's Tuned Today

- **11 Biome Presets** covering every chapter biome (`biome_underworld_village`, `biome_underworld_tower`, `biome_mode7_overworld`, `biome_lush_forest`, `biome_desert_ruins`, `biome_snow_mountain`, `biome_town_city`, `biome_castle_mansion`, `biome_scifi_lab`, `biome_boss_arena`, `biome_interior_house`) with true diorama perspective tilt (`tilt_deg > pitch_deg`) and non-occluding ground layer depths.
- **8 Verified Chapter 1 Crysta & Elder's Hall Scenes** (all require `$7E047F = 0`) (verified on Intel Iris Xe Vulkan GPU):
  - `crysta_exterior_frozen` (`$7E047E = 10` and `$7E06C4 & 0x40 = 0x40` — flipped in Chapter 1 inside the Forbidden Basement)
  - `crysta_exterior` (`$7E047E = 10`)
  - `crysta_forbidden_basement` (`$7E047E = 11`)
  - `crysta_elders_house_room` (`$7E047E = 12`)
  - `crysta_elders_hall` (`$7E047E = 13`)
  - `crysta_elders_hall_main` (`$7E047E = 15`)
  - `crysta_elders_hall_side` (`$7E047E = 17`)
  - `crysta_village_interior` (`$7E047E = 30`)
- **M4 3D Architecture (`tiles[]`):**
  - `biome_interior_house`: 121 verified 4bpp BG tile SHA-256 hashes extrude Elder's Hall / Crysta house wooden walls, pillar bases, cornice crowns, cutaway outer walls, doors, dining tables, kitchen hearth/crates/cupboards, and stools into real Z-buffered 3D geometry.
  - `biome_underworld_village`: 104 verified 4bpp BG tile SHA-256 hashes extrude Crysta's thatch cottage roofs/gables, wooden walls/doors/windows, golden autumn trees, and wooden river bridges into real 3D geometry while subscreen rainbow Underworld clouds float above the village on `BG1`.
- **Whole-Game Coverage (`world_gameplay_default` + Stock 2D System Exclusions):**
  - Pressing Select opens the inventory while retaining the current map ID. The profile uses Stock 2D when `$7E048B & 0x04 = 0x04` and `$7E049A`, `$7E06BE` and `$7E06BF` are all `1`. Masking the inventory bit allows the Tower flag (`0x80`) to remain set. This preserves the original layer order for weapon, armor and item icons. HD-2D resumes on exit.
  - The first visit to the box uses separate maps for the center (`0x0041`), weapons (`0x0042`), armor (`0x0043`) and items (`0x0044`). These also use Stock 2D.
  - System screens (`0x0000` boot, `0x0001` Enix intro/title, `0x0004` File Select, `0x0006`–`0x0009` system menus) are explicitly excluded to Stock 2D via 16-bit WRAM selectors (`$7E047E` + `$7E047F = 0`).
  - Overworlds (`0x0002` Surface, `0x0003` Underworld, `0x0005` Airship) use `biome_mode7_overworld` (`mode7_hdma_override: false` so Terranigma's curved HDMA planet horizon stays glitch-free).
  - Remaining Crysta interiors (`0x000E`, `0x0013`, `0x0014`, `0x001B`, `0x001D`, `0x001F`) map to `biome_interior_house`.
  - All other gameplay maps across Chapters 1–4 (Towers 1–5, Surface dungeons, towns, castles, labs, and bosses) fall through to `world_gameplay_default` (`biome_world_default`) for automatic HD-2D rendering with tilted diorama perspective, Sobel normals, HDR bloom, grounded shadows, BG-over-OBJ occlusion, and sharp `BG3` HUD/dialogue overlays.

## Supported ROM Revisions (`rom_sha256`)

- `4a7d02eb...` — PAL/EU Redux v1.9.3 (unheadered)
- `02d8cead...` — PAL/EU `TERRANIGMA P` (`country=0x02`, headered `.smc`)

To test another revision, compute its SHA-256 (`sha256sum "$ROM"`) and append the 64-character hex string to `rom_sha256` in `profile.json`.

## Local D4-Safe Profile Authoring & GPU Verification Tools

Inspect live WRAM map ID (`$7E047E`) and story flags (`$7E06C4`) without keeping `.s2fs` dumps in the repo:

```sh
python3 -I tools/profiles/inspect_wram.py --headless ./build/snes2dhd-headless --load-state "$STATE" "$ROM"
```

Capture offscreen Vulkan Stock 2D vs HD-2D snapshots and inspect BG tile SHA-256 hashes (keep outputs outside the repo!):

```sh
./build/snes2dhd-gpu-snap --profile profiles/terranigma-eu/profile.json --load-state "$STATE" \
  --stock /tmp/stock.ppm --hd /tmp/hd.ppm --dump-tiles 1 "$ROM"
```

Or enable live diagnostic WRAM logging during interactive playtesting:

```sh
SNES2DHD_DIAG=1 ./build/snes2dhd --profile profiles/terranigma-eu/profile.json "$ROM"
```

Validate any edits before opening a PR:

```sh
python3 -I tools/profiles/validate.py profiles/terranigma-eu/profile.json
```
