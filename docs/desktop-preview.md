# Desktop Preview 4 · Adaptive resolution controls

[Download the release](https://github.com/nissifield/snes2DHD/releases/tag/desktop-preview-4) · [Compare with Desktop Preview 3](https://github.com/nissifield/snes2DHD/compare/desktop-preview-3...desktop-preview-4)

## What changed

- **Choose adaptive or native HD-2D resolution.** The launcher’s **Adaptive HD-2D resolution** switch and **Esc → Adaptive resolution** share one saved setting across both games. It starts **On**. Turn it **Off** to restore native scene resolution on the next displayed frame. A busy GPU may display fewer frames to keep audio and emulation on time.
- **Compare scenery in motion.** The [terrain playtest](./playtesting.md#terrain-filtering-playtest-75) found little benefit from two alternative filters. Preview 4 keeps the Preview 3 filter. Anisotropy remains independent and defaults to **Off**. Press **F3** in HD-2D to cycle supported levels.
- **For profile authors**, the C++ library now supports editing layer and sprite rules and saving validated profile JSON atomically. The [authoring guide](./m3-profiling.md#try-a-new-game) covers testing a new game and preserving shared presets. This build has no in-game profile editor.

## How adaptive resolution works

HD-2D starts at the window’s pixel resolution. After at least four missed presentations in 60 attempts, a large scene can step down to 1440p and then 1080p. Smaller scenes stay at their original size. Resizing the window or turning adaptive resolution back on starts a fresh measurement. Stock 2D, menus and separate text overlays keep their output resolution.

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
