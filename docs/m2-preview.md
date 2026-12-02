# Linux M2 experimental preview

The preview starts in stock 2D. In the focused emulator window, press **F2** to switch to the matching HD-2D profile and press it again to return to stock. The window title shows the mode that was presented.

## Try the packaged build

Download `snes2dhd-linux-x86_64.tar.gz`, `snes2dhd-source.tar.gz`, and `SHA256SUMS` from the same preview release. The binary needs a compatible Linux x86-64 runtime and SDL3 (`libSDL3.so.0`). HD-2D presentation also needs a working Vulkan driver. [Preview releases](https://github.com/nissifield/snes2DHD/releases)

From the directory containing the downloads, verify both archives.

```sh
sha256sum -c SHA256SUMS
```

Once both files report `OK`, extract them and run the fixture generator from the source archive. It creates an original test ROM and profile locally. The release archives contain the generator source.

```sh
tar -xzf snes2dhd-linux-x86_64.tar.gz
tar -xzf snes2dhd-source.tar.gz
mkdir -p preview
python3 snes2dhd-source/tests/frontend/make_m2_demo_rom.py preview/m2-demo.sfc preview/m2-demo.json
./snes2dhd/snes2dhd --profile preview/m2-demo.json preview/m2-demo.sfc
```

The generated scene has warm tiles with transparent edges over a teal background and a small pale sprite near the center. Compare how the layers sit in the frame before and after pressing **F2**. The generator writes a profile with the exact hash of the generated ROM.

Generate the Mode 7 floor variant to try the same toggle on a tiled ground plane.

```sh
python3 snes2dhd-source/tests/frontend/make_m2_demo_rom.py --mode7 preview/m2-mode7.sfc preview/m2-mode7.json
./snes2dhd/snes2dhd --profile preview/m2-mode7.json preview/m2-mode7.sfc
```

If your distribution cannot run the packaged binary, build from the matching source archive with a C++20 compiler, CMake, Python 3 and SDL3 development files. If SDL3 is installed in a custom prefix, pass `-DSDL3_DIR=/path/to/lib/cmake/SDL3` at configure time.

```sh
cmake -S snes2dhd-source -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
./build/snes2dhd --profile preview/m2-demo.json preview/m2-demo.sfc
```

## Try controller input

The pinned test ROM fetcher can download Coin Dash for a stock 2D controller trial. The game starts at its level. Use the **arrow keys** to move and **X** or **S** to jump. [Coin Dash documentation](https://github.com/loic-laopane/Snes-game/blob/25dbf61b90d432a3e5d93c50bd06d4bd40b635a2/README.md) · [MIT license](https://raw.githubusercontent.com/loic-laopane/Snes-game/25dbf61b90d432a3e5d93c50bd06d4bd40b635a2/LICENSE)

```sh
python3 snes2dhd-source/tools/roms/fetch_test_roms.py --dest "$PWD/preview/roms"
./snes2dhd/snes2dhd preview/roms/coindash.sfc
```

## Preview limits

The HD path targets progressive frames with standard main-screen layers and a matching profile. Active color math, high-resolution modes and interlace select stock 2D. Mode 7 also falls back for features such as EXTBG, direct color, mosaic, nonwrapping tile maps and windows that mask the ground plane. Changes to Mode 7 matrix, scroll or center values during visible scanlines select stock 2D. Changes between frames remain supported. A missing or mismatched profile and an unavailable Vulkan backend also select stock 2D.

Any visible background marked `stock2d`, including an enabled background omitted from the profile, selects stock 2D for the whole frame. The shared HD camera and effects cannot yet preserve stock backgrounds independently. This also applies to Mode 7 and mixed flat/stock scenes. Hidden or fully transparent stock backgrounds allow supported HD output. Flat Mode 7 ground projection remains supported.

The preview sorts full layers by profile depth and uses offset sprite shadows. Shadows darken exposed backgrounds and leave visible sprite pixels unchanged. It has been tested with Vulkan software rendering. The roadmap's 1080p at 60 fps target still needs a mid-range hardware GPU test.
