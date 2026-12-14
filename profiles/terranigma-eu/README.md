# Terranigma (PAL/EU) 2D-HD Profile

Licensed under **CC BY-SA 4.0**. Contains no ROM data or game art.

## What's Tuned Today

- **11 Biome Presets** covering every chapter biome (`biome_underworld_village`, `biome_underworld_tower`, `biome_mode7_overworld`, `biome_lush_forest`, `biome_desert_ruins`, `biome_snow_mountain`, `biome_town_city`, `biome_castle_mansion`, `biome_scifi_lab`, `biome_boss_arena`, `biome_interior_house`).
- **3 Verified D6 Anchor Scenes:**
  - `crysta_return` (`$7E047E = 10` and `$7E06C4 & 0x40 = 0x40`)
  - `crysta_exterior` (`$7E047E = 10`)
  - `crysta_elders_hall` (`$7E047E = 13`)
- Unmapped rooms intentionally have no default scene rule and stay in stock 2D until their WRAM map IDs are verified on owner hardware.

## Adding Your ROM's SHA-256

`rom_sha256` currently lists the documented PAL/EU Redux v1.9.3 hash. To use an unpatched PAL/EU ROM or another tested revision, compute its SHA-256 and append the 64-character hex string to `rom_sha256` in `profile.json`:

```sh
sha256sum "$ROM"
```

## Capturing Remaining Map IDs (D4-Safe)

Inspect live WRAM map ID (`$7E047E`, decimal `1150`) and story variant flags (`$7E06C4`, decimal `1732`); keep the local `.s2fs` dump uncommitted:

```sh
snes2dhd-headless --frames 1 --load-state "$STATE" --dump-frame-state framestate-dumps/scene.s2fs --wram 0x047E --wram 0x06C4 "$ROM"
```

Validate any edits before opening a PR:

```sh
python3 -I tools/profiles/validate.py profiles/terranigma-eu/profile.json
```

## Known Playtest Items

- **PAL 239-line framing:** verify top/bottom overscan margins do not expose unauthored void.
- **Mode 7 flight & overworld:** verify HDMA horizon split and camera tilt (`mode7_hdma_override: true`).
- **Selective color math:** verify crystal glow, forest canopy/mist, and water/lava translucency (`allow_color_math: true`).
