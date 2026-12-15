# Terranigma (PAL/EU) 2D-HD Profile

Licensed under **CC BY-SA 4.0**. Contains no ROM data or game art.

## What's Tuned Today

- **11 Biome Presets** covering every chapter biome (`biome_underworld_village`, `biome_underworld_tower`, `biome_mode7_overworld`, `biome_lush_forest`, `biome_desert_ruins`, `biome_snow_mountain`, `biome_town_city`, `biome_castle_mansion`, `biome_scifi_lab`, `biome_boss_arena`, `biome_interior_house`) with true diorama perspective tilt (`tilt_deg > pitch_deg`) and non-occluding ground layer depths.
- **8 Verified Chapter 1 Crysta & Elder's Hall Scenes** (verified on Intel Iris Xe Vulkan GPU):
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
- Unmapped rooms intentionally have no default scene rule and stay in stock 2D until their WRAM map IDs are verified on owner hardware.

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
