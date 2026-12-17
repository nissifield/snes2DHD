# Desktop Preview 3 · Audio and fullscreen performance

[Download the release](https://github.com/nissifield/snes2DHD/releases/tag/desktop-preview-3) · [Compare with Desktop Preview 2](https://github.com/nissifield/snes2DHD/compare/desktop-preview-2...desktop-preview-3)

## What changed

- **Audio timing** — The desktop player buffers audio before playback and refills it after loading a state. If the GPU is busy, the player can skip a display update while the game and sound continue. The ares core and its audio sample generation are unchanged.
- **Adaptive resolution** — HD-2D starts at the window’s pixel resolution. If the GPU misses at least four presentations in a group of 60 attempts, the renderer lowers the scene height to 1440p, then to 1080p if needed. It never increases a smaller scene to reach those limits. Resizing the window resets the limit. Stock 2D, menus and separate text overlays keep their output resolution.
- **Rendering performance** — Solid backdrops use a single colour texel. Sprite and background capture share a VRAM snapshot. The renderer avoids redundant sampling during lighting and blur.
- **Scenery filtering** — Adaptive filtering softens repeating patterns on tilted surfaces. Optional anisotropic filtering starts at **Off**. Choose **2×**, **4×** or **8×** in the launcher, or cycle through supported levels with **F3** or the pause menu in HD-2D. Both games share the saved setting. Some fine patterns can still shimmer.

See the [filtering notes](./pixel-focus.md) and [playtesting guide](./playtesting.md) for details.

## Adaptive resolution control in development builds

The launcher’s **Adaptive HD-2D resolution** switch and **Esc → Adaptive resolution** share one saved setting for both games. It defaults to **On**. Choose **Off** to restore native scene resolution immediately. A busy GPU may display fewer frames to keep audio on time. Switching back on starts a fresh measurement window. This control is available in builds after Desktop Preview 3 and works independently of F3 filtering.

## Install on Fedora 45

Download `snes2dhd-desktop-linux-x86_64.tar.gz` and `SHA256SUMS` into the same directory. The archive targets Linux x86-64. You need SDL3, Python 3.11+, GTK 4.10+ and PyGObject. HD-2D also needs a Vulkan driver for your GPU.

```sh
sudo dnf install SDL3 gtk4 python3-gobject vulkan-loader
sha256sum --check --ignore-missing SHA256SUMS
```

Check that the desktop archive reports `OK`. Extract it in a fresh directory. Keep the folder together.

```sh
tar -xzf snes2dhd-desktop-linux-x86_64.tar.gz
cd snes2dhd
python3 launcher.py
```

To add a shortcut to your applications menu, run `python3 install.py` after moving the extracted folder to its final location. The shortcut points to that folder.

## Try both views

Choose **Open ROM…** and select your own legally obtained game in a writable folder. The launcher recognises [Chrono Trigger US](../profiles/chrono-trigger-us/README.md) and [Terranigma PAL/EU](../profiles/terranigma-eu/README.md) by file hash. Enable **HD-2D**, choose **Start game**, then press **F2** during gameplay. Stock 2D remains available throughout.

| If you see | What to do |
| --- | --- |
| HD-2D on standby | Continue past the title, setup or menu screen. Supported gameplay returns to HD-2D automatically. |
| Stock 2D in the launcher | Check the file revision against the profile. A filename change does not change the match. |
| HD-2D unavailable | Check your Vulkan driver. Stock 2D can run without the Vulkan renderer. |
| A misplaced layer or unreadable text | Compare with F2 and [report the scene](./playtesting.md). Include only the first eight characters of your ROM hash. |

Use **Esc** or **Guide** to pause, **F11** for fullscreen, **F5** to overwrite the quick save and **F9** to load it. **Resume state** opens the last quick save. Back up the `.state` and `.srm` files beside your ROM before upgrading.

## Build the tagged preview

Download the matching `snes2dhd-source.tar.gz` and verify it with the same checksum command. From the download directory run the following commands.

```sh
sudo dnf install gcc-c++ cmake ninja-build SDL3-devel python3-jsonschema libX11-devel
tar -xzf snes2dhd-source.tar.gz
cd snes2dhd-source
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
python3 -I tools/profiles/validate.py profiles/chrono-trigger-us/profile.json profiles/terranigma-eu/profile.json
python3 tools/desktop/bundle.py build/snes2dhd snes2dhd-desktop-linux-x86_64.tar.gz
```

The optional test suite downloads two pinned homebrew test ROMs. Run the GPU test on an X11 or XWayland desktop with Vulkan. It can skip on headless systems.

```sh
python3 -I tools/roms/fetch_test_roms.py --dest build/test-roms
ctest --test-dir build --output-on-failure
```

Neither archive includes game ROMs, saved games or emulator memory dumps.
