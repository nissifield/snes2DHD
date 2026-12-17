# Desktop Preview 2 · Pixel Focus

[Release and screenshots](https://github.com/nissifield/snes2DHD/releases/tag/desktop-preview-2) · [Source tree](https://github.com/nissifield/snes2DHD/tree/desktop-preview-2)

## What changed

- **Character detail.** Crono’s hair and clothing keep their square steps at fractional display scales. A narrow filter blends colours only within the same sprite. It leaves transparent gaps and neighbouring characters alone.
- **Depth and focus.** Distant scenery softens first, with a lighter blur at the bottom of the frame. The focus stays fixed as characters move through the scene. Background blur excludes sprite colours to prevent halos.
- **Two game profiles.** Chrono Trigger brings tilt-shift back to the fair and uses a gentler setting on the map. Terranigma uses the same focus effect with its own lighting, strongest in Crysta and lighter in interiors.
- **Text and menus.** Stock 2D and UI overlays retain nearest-neighbour sampling. Gato’s command window still uses the original battle panel.

See the [pixel focus reference](./pixel-focus.md) for tuning and test instructions. [Compare the source with Desktop Preview 1](https://github.com/nissifield/snes2DHD/compare/desktop-preview-1...desktop-preview-2).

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

The screenshot pairs were captured from one frame per scene using the Vulkan snapshot tool. No ROMs, saved games, emulator memory dumps or screenshots are bundled in either archive.
