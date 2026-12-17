# HD-2D pixel focus

**Keep character pixels square and crisp. Let angled scenery soften gradually with distance.** Use this as the visual baseline for new snes2DHD profiles, shader changes and release captures. The approved reference is Chrono Trigger at the Leene Square fountain, rendered at 1440 × 1080 on 17 December 2026.

## What to preserve

| Layer | What a good frame shows | What to watch for |
| --- | --- | --- |
| Characters | One-pixel steps in hair, clothing and dark outlines survive fractional scaling. Distant NPCs stay crisp too. | Rounded corners, colours leaking across sprite parts, blurred feet or shimmering outlines in motion |
| Angled scenery | The ground at the character’s feet stays in focus. Far rooflines soften first. A lighter blur along the lower edge suggests a miniature. | Uniform softness, a hard horizontal boundary, or focus shifting when a character crosses the centre |
| Text and UI | Dialogue, HUD and battle panels retain their borders, gradients and native lettering. | Bloom, perspective, blur or missing rows on an overlay |
| Stock 2D | The same frame remains available with F2 as the palette and layout reference. | Any change to the Stock 2D output from an HD effect |

## Scenery filtering

**Anisotropy** starts at **Off**. The launcher offers **Off, 2×, 4× and 8×**. Press **F3** in HD-2D or select **Esc → Anisotropy** to cycle through supported levels. Both games share the saved choice. The former On/Off switch resets to Off on upgrade.

Adaptive edges remain active at every level. On angled scenery the shader widens texel transitions along the compressed axis. It also checks each colour channel for local peaks and troughs, limiting the correction to the smaller difference on either side. This reduces contrast in repeating patterns while preserving steps, ramps and transparent holes. Sprites, orthographic battles, interface layers and Stock 2D bypass this pass.

Compare the grass in Crysta and the cobbles in Leene Square at the same resolution and frame. Some repetition remains in the grass. Anisotropy can make little visible difference at 1080p because most source pixels are magnified. Compare two frames at the same anisotropy level to evaluate changes to adaptive filtering.

## How to reproduce it

1. In the [scene shader](../src/renderer/shaders/preview_scene.frag), use the projected pixel footprint and a compact cosine filter. The radius is half a display pixel on sprites and 0.85 on lit scenery, capped at half a source texel. Reject samples with a different alpha tag, including holes. Keep square steps even when two neighbours have the same colour.
2. In the [post shader](../src/renderer/shaders/preview_post.frag), keep focus fixed at the camera target. Skip negative depth on characters. Reject a blur sample if any of its four source texels belongs to a sprite. This keeps sharp outlines out of the background blur. Set the focus independently of the lighting mode.
3. Tune `light.dof` per scene. Perspective views derive tilt-shift strength from it. Keep menus and protected overlays outside that pass. Preserve each game's lighting and use Stock 2D to check the colour balance.

| Starting point | `light.dof` |
| --- | ---: |
| Chrono Trigger · Leene Square and the bell plaza | 0.44 |
| Terranigma · Crysta village, including the frozen scene | 0.42 |
| Terranigma · interiors and general gameplay | 0.34 |
| Terranigma · Underworld tower and Forbidden Basement | 0.32 |
| Both profiles · world map presets | 0.24 |

## Before accepting a change

Run `test_gpu_shadow_receivers` on a Vulkan system with X11. Its synthetic patterns check fractional edges, ownership, tilt-shift, sprite sharpness and Stock 2D. A skipped GPU test still needs a hardware run.

Capture a local frame from the same state and input on both builds. Keep the game, states and captures outside the repository.

```sh
build/snes2dhd-gpu-snap --profile "$PROFILE" --load-state "$STATE" \
  --frames 1 --size 1440x1080 --stock "$OUT/stock.ppm" --hd "$OUT/hd.ppm" "$ROM"
```

- Inspect at native size and with nearest-neighbour zoom. Compare Crono’s hair and the far awnings, then Ark’s boots, Crysta’s grass and the Elder’s dining room.
- Walk across the frame at 720p, 1080p and 1440p. Check the outline against bright and dark tiles. Keep the focus band steady.
- Check the Gato command panel and a dialogue transition. Compare the same Stock 2D frames byte for byte.
- After changing GLSL, run `python3 src/renderer/shaders/generate_spirv.py` and rebuild. The desktop binary uses the generated header.
