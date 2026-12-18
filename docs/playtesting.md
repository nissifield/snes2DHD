# Playtesting

The Linux build supports stock 2D playback, audio, save states and Controller 1 keyboard and gamepad input. The [M2 preview guide](./m2-preview.md) explains how to reproduce both original HD-2D test scenes.

## Get the desktop preview

Download [Desktop Preview 4](https://github.com/nissifield/snes2DHD/releases/tag/desktop-preview-4) for Fedora 45 on Linux x86-64. Extract the desktop archive and run `python3 launcher.py` in the extracted folder. Select your own legally obtained ROM and enable HD-2D. The launcher recognises supported revisions by file hash. A matching source archive and SHA256SUMS are on the same release page.

## Check playback timing

Try the same area in a window and in fullscreen. Listen for interruptions in the music while walking, opening the pause menu and resuming. Compare Stock 2D and HD-2D with **F2**. If the sound stutters, report the game revision, scene, display resolution, graphics mode, adaptive resolution setting, **F3** setting, GPU and audio device. Keep your saves and ROM private.

## Check your ROM revision

Calculate the ROM file's SHA-256 locally. Replace the example path with your own file.

Linux (`sha256sum`):

```sh
sha256sum "/path/to/your-game.sfc"
```

Windows PowerShell (`Get-FileHash`):

```powershell
Get-FileHash -Algorithm SHA256 "C:\Games\your-game.sfc"
```

Compare the full hash locally with the profile's supported ROM hashes to check the revision. For a public report, use **only the first 8 hex characters** of the SHA-256 as the revision hash prefix.

## Compare profile on and off

In gameplay, press **F2** to switch between stock 2D and HD-2D in the same scene. Look for missing tiles, misplaced sprites, distracting lighting or depth, and anything that makes the game harder to read. Note the profile and preview version you used. In Chrono Trigger, try the fountain at Leene Square and the command window in the Gato fight. In Terranigma, compare the rooflines and doorways in Crysta.

## File a Playtest report

Open the repository's [issue forms](https://github.com/nissifield/snes2DHD/issues/new/choose) and choose **Playtest**. Include:

- **Game**, including region (for example, Terranigma PAL/EU or Chrono Trigger US).
- **Revision hash prefix:** the first 8 hex characters of your ROM's SHA-256 only.
- **Profile version** tested.
- **What looked wrong:** where it happened, how to reach it, and whether toggling the profile off fixed it.
- **Screenshot of the emulator output** showing the problem; attach it to the report, not the repository.

Never attach ROMs or save files. Keep real-game FrameState dumps local too.

## Terrain filtering playtest (#75)

**Keep the Desktop Preview 3 filter.** The wider 2×2 transition slightly softened edge motion and stationary detail together. Adding the 4×4 pass mostly affected narrow strips along scenery edges. It cost more at 1440p without consistently improving motion.

### Set-up

Tested 18 December 2026 on Fedora 45, Intel Core i7-1195G7 with Iris Xe, Vulkan, SDL3 and PipeWire at 48 kHz. All three Release builds included the shared adaptive switch. The reference used the Desktop Preview 3 shader unchanged.

| Build | Local commit | Terrain treatment |
| --- | --- | --- |
| Reference | `13512a7` | Preview 3, radius 0.85 |
| Projected 2×2 | `358b31a` | Radius 1.0 with the same cap, compression and reversal correction |
| Hybrid | `62a1d31` | Projected 2×2 plus four bilinear reads over a 4×4 area between 0.5 and 1.5 texels |

Each scene started from the same local state across builds. Input alternated 30 frames right and 30 left. Fixed-size runs used three neutral frames first. Fullscreen playback used normal audio pacing from resume. Results below are short local comparisons. Small timing differences can reflect system load.

### Fixed render size

Values are median / 95th percentile in milliseconds with anisotropy off. A local offscreen probe timed the renderer from texture upload through GPU completion, excluding emulation, scene construction and readback. Each row uses the last 60 of 72 frames. These runs measure render cost without a presentation deadline.

| Scene | Render size | Reference | Projected 2×2 | Hybrid |
| --- | --- | --- | --- | --- |
| Leene Square | 1440 × 1080 | 7.16 / 9.82 | 6.82 / 11.25 | 6.79 / 11.79 |
| Leene Square | 1920 × 1440 | 7.47 / 10.18 | 6.82 / 11.14 | 8.15 / 11.27 |
| Truce map | 1440 × 1080 | 6.99 / 11.36 | 6.42 / 10.47 | 6.72 / 9.08 |
| Truce map | 1920 × 1440 | 7.01 / 9.41 | 7.28 / 10.29 | 7.90 / 10.85 |
| Crysta | 1440 × 1080 | 6.39 / 10.17 | 6.46 / 11.95 | 6.25 / 9.87 |
| Crysta | 1920 × 1440 | 7.49 / 10.76 | 7.44 / 9.86 | 7.88 / 10.96 |
| Elder’s hall | 1440 × 1080 | 7.14 / 11.77 | 6.96 / 9.72 | 7.21 / 11.01 |
| Elder’s hall | 1920 × 1440 | 7.38 / 10.43 | 7.33 / 9.29 | 8.07 / 11.32 |

All four anisotropy settings were available. These median / p95 times in milliseconds pool all four scenes at each size. The 2×, 4× and 8× checks used the last 24 of 36 frames per scene.

| Render size | Anisotropy | Reference | Projected 2×2 | Hybrid |
| --- | --- | --- | --- | --- |
| 1440 × 1080 | Off | 7.03 / 11.31 | 6.66 / 11.14 | 6.73 / 11.01 |
| 1440 × 1080 | 2× | 6.92 / 9.78 | 7.13 / 10.55 | 7.18 / 10.92 |
| 1440 × 1080 | 4× | 6.98 / 10.58 | 7.19 / 12.07 | 6.96 / 12.15 |
| 1440 × 1080 | 8× | 6.90 / 10.29 | 6.78 / 11.28 | 6.75 / 10.83 |
| 1920 × 1440 | Off | 7.30 / 10.55 | 7.24 / 10.29 | 7.96 / 11.06 |
| 1920 × 1440 | 2× | 7.23 / 10.50 | 7.21 / 10.03 | 7.90 / 11.07 |
| 1920 × 1440 | 4× | 6.97 / 9.30 | 7.68 / 10.75 | 8.13 / 10.45 |
| 1920 × 1440 | 8× | 7.25 / 10.69 | 7.34 / 10.73 | 8.21 / 12.62 |

### Fullscreen with adaptive resolution on

Anisotropy was off. The probes counted unavailable swapchain images and presentations skipped to refill audio. They logged emulated frames per second after the first 30 frames, with misses counted from startup. The PipeWire stream ran at zero gain with a 1024-frame buffer. SDL requested no missing audio data in any of the 24 runs. This checks stream starvation only. It cannot detect audible distortion.

On XWayland all scenes ran at 1423 × 1067 in a 1707 × 1067 fullscreen window. There were zero misses and no adaptive steps across 210 frames per run. Native Wayland enabled the Chrono Trigger profile’s high-density mode. Its scene started at 3201 × 2401 in a 3841 × 2401 window and dropped to 1920 × 1440 after about 60 attempts in every run. Terranigma stayed at 1423 × 1067. Wayland runs lasted 180 frames each.

| Scene | Build | XWayland fps | Wayland fps | Wayland misses | Of those, after step |
| --- | --- | --- | --- | --- | --- |
| Leene Square | Reference | 60.00 | 60.10 | 32 | 4 |
| | Projected 2×2 | 60.10 | 60.10 | 34 | 6 |
| | Hybrid | 60.00 | 60.10 | 34 | 4 |
| Truce map | Reference | 60.10 | 60.10 | 29 | 1 |
| | Projected 2×2 | 60.10 | 60.10 | 31 | 3 |
| | Hybrid | 60.10 | 60.10 | 31 | 2 |
| Crysta | Reference | 50.01 | 49.89 | 0 | — |
| | Projected 2×2 | 49.92 | 50.01 | 0 | — |
| | Hybrid | 49.89 | 49.90 | 0 | — |
| Elder’s hall | Reference | 50.01 | 50.01 | 1 | — |
| | Projected 2×2 | 49.93 | 50.01 | 0 | — |
| | Hybrid | 50.01 | 50.01 | 1 | — |

Emulation stayed within 0.12 fps of 60.10 NTSC and 50.01 PAL. Native-resolution Chrono Trigger dropped many visible frames in its first second on this GPU. Leave adaptive resolution on by default.

In a separate Leene Square run, switching adaptive resolution off after the first drop restored 3201 × 2401 on the next displayed frame. It remained there for more than 80 frames under load. Switching it back on started a fresh measurement window and the scene returned to 1920 × 1440.

### Motion and UI checks

The [pixel focus comparison](pixel-focus.md#terrain-motion-comparison-75) covers detail and motion. Stock 2D captures matched byte for byte across all three builds in the four scenes at both sizes. At 1440 × 1080 the Gato dialogue panel and the entire battle command frame also matched across builds. Injected F2 key events in the reference build switched both profiles to Stock 2D and back. The hardware tests covered square sprite steps, transparent gaps and near and far tilt-shift. Lighting inputs and the post-processing shader were unchanged.
