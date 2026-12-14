# Rendering & Voxel Invariants

Concise technical checklist for **snes2DHD** rendering, scene building, shaders, and voxel extrusion (`src/scene/`, `src/renderer/`, `src/profile/`). Referenced by the PM, Reviewer, and on-demand HD-2D & Voxel Specialist.

## 1. Coordinate space & matrices
- **Right-handed world space**: `+X` right, `+Y` up, `+Z` toward the viewer.
- **Screen-to-NDC mapping**: SNES pixel `(0, 0)` is top-left (`x = -1, y = +1`); `(scene.width, scene.height)` is bottom-right (`x = +1, y = -1`). Default dimensions fall back to `256×224` when zero.
- **Depth sign**: positive `depth` pushes geometry away from the camera (`z = -depth`).
- **Tilt sign**: positive `tilt_deg` pitches the top edge away (`-Z`) so ground planes face an overhead camera (`+Y`), giving normal `(0, sin(tilt), cos(tilt))`.
- **SDL3 GPU clip-space Z**: `[0, 1]` (not `[-1, 1]`). Matrices in `Mat4` are column-major.
- **Sanitisation**: clamp/replace non-finite (`NaN`/`Inf`) floats before matrix or vertex generation; normalise `-0.0f` to `+0.0f` so deterministic batch/mesh equality tests stay bit-stable.

## 2. Winding, normals & UV rules
- **Front-face winding**: counter-clockwise (CCW) when viewed from the outward normal direction (matches `append_quad` and `extrude_voxel_grid`).
- **Unit normals**: every emitted vertex normal must be finite and unit-length; directional light uniforms must normalise safely without float-square overflow on large inputs.
- **Pixel-art UVs**: `u` increases left-to-right (`0 → 1`), `v` increases top-to-bottom (`0 → 1`).
  - Voxel cell faces sample texel centers `(x + 0.5) / width`, `(y + 0.5) / height` to avoid nearest-neighbour seam bleeding.
  - Repeating Mode 7 / tiled surfaces must opt in explicitly (`repeat` / `fract(texcoord)`) so non-repeating sprites never wrap across edges.

## 3. Stock 2D parity & fallback safety
- **No profile or `is_stock_2d == true`**: output must match stock 2D — orthographic projection, `bypass_post_fx == true`, no lighting attenuation (`flags.z == 0`), and no voxel extrusion.
- **Instant A/B toggle (F2)**: toggling HD off/on must leave emulation state untouched and never require reloading the ROM.
- **Safe fallback**: any unmatched tile hash, invalid profile field, or Mode 7 mid-frame raster change that cannot be represented cleanly falls back to stock rendering for that element — never a crash, never corrupted geometry.

## 4. Flat HD-2D + Voxel mixing
- **Shared scene contract**: flat billboards/planes and extruded voxel meshes share the same camera, `LightingUniforms`, depth buffer, and post-FX pipeline.
- **Depth & clipping**: extruded voxel thickness (`[-half_z, +half_z]` around `z_center`) must account for adjacent flat layers and upright sprite billboards so characters do not z-fight or clip into raised walls/floors.
- **Shadow receivers**: sprite shadows land only on designated background receivers (never on UI/HUD layers or floating in empty space) with sufficient depth bias (`shadow_bias`) to avoid shadow acne.

## 5. Voxel mesh & performance budgets
- **Target**: **60 fps at 1080p** on a mid-range GPU from the last ~6 years (`docs/design.md` §3).
- **Face culling & bounds**: interior faces between adjacent opaque cells must be culled (`extrude_voxel_grid` caps grid dimensions at `64×64` and returns an empty mesh on invalid/empty input).
- **Batching**: keep draw calls bounded; prefer merged/batched geometry or greedy meshing over per-voxel draw calls when scaling M4 beyond single sprites.
- **Deterministic output**: voxel mesh generation must be deterministic for identical masks and parameters so headless unit tests remain reproducible.

## 6. Shaders, colour & headless verification
- **Palette fidelity**: lighting, bloom, DoF, and tilt-shift must preserve SNES colour readability; avoid washing out dark scenes or blurring crisp in-focus foreground sprites.
- **Compiled SPIR-V parity**: any edit to GLSL sources in `src/renderer/shaders/*.{vert,frag}` must regenerate `src/renderer/shaders/preview_spirv.hpp` via `generate_spirv.py` in the same change.
- **Headless VM discipline**: CI and `claude-ubuntu` have no hardware GPU (`SDL_VIDEO_DRIVER=offscreen`). Renderer code must fail/degrade cleanly when no GPU device exists (`Renderer::init` returns `false`), and every non-trivial geometry/batch/post-FX invariant must have a deterministic CPU-side CTest. Visual quality ("beats Super ZSNES", "never looks worse than stock") is verified only on real GPU hardware with owner-supplied ROMs.
