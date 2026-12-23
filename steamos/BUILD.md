# Rebuild the SteamOS and Linux controller packages

Use this source directory, which includes the handheld changes to
`src/frontend/main.cpp` and `tools/desktop/launcher.py` from Desktop Preview 4.
See `steamos/README.txt` for install, controls and removal.

On an x86-64 Linux build machine with GCC 16, CMake, Ninja, SDL3 development
files, Python 3, binutils and Flatpak, run these commands from the source root.
Install the GNOME 50 platform from Flathub on the build machine first.
The section flags let the linker drop unused profile editing functions that
depend on a newer libstdc++ than the target runtime provides.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_FLAGS="-ffunction-sections -fdata-sections" \
    -DCMAKE_EXE_LINKER_FLAGS=-Wl,--gc-sections
cmake --build build -j3 --target snes2dhd
c++ -std=c++20 -Isrc steamos/test-gamepads.cpp -lSDL3 -o build/test-gamepads
build/test-gamepads
python3 -B tools/desktop/bundle.py build/snes2dhd dist/snes2DHD-Preview4-Linux-r7-x86_64.tar.gz
steamos/package.sh build/snes2dhd dist
```

The virtual controller test expects no physical pads connected. Leave
`liblauncher_pad.so` next to the built executable for packaging.
The packaging script reuses the desktop bundler, checks dynamic symbols
and runs the library test inside the target runtime before export.
It does not install or publish the app.

For a manual test, start with an empty games folder. Start game should
be disabled. Add an uncompressed game, choose Refresh and select the file.
Check fullscreen, movement and audio. Look for r7 in the footer.
Hold View + Menu on one controller for a second. Confirm the menu opens
once, then release both and repeat to resume. Check that View and Menu
still work individually. Tap the upper left corner and choose Resume.
In Controls, squeeze both triggers
and check the Menu readout. During play, hold both triggers to open the
menu once. Release both and squeeze again to resume. Test L3, save and quit.
On a supported profile, try R3 during a gameplay scene. Check that the game
returns to the launcher on quit and that Exit returns to Steam.

## Launcher check

With no physical controllers attached, run on an isolated display with
the test window focused and the desktop dependencies installed. The test
uses two SDL virtual controllers and a generated test cartridge.

```sh
mkdir -p build/extracted
tar -xf dist/snes2DHD-Preview4-Linux-r7-x86_64.tar.gz -C build/extracted
cc -shared -fPIC steamos/virtual-pad.c -lSDL3 -o build/virtual-pad.so
python3 tests/frontend/make_m2_demo_rom.py build/m2-demo.sfc build/m2-demo.json
SDL_AUDIO_DRIVER=dummy python3 -B steamos/test-launcher.py build/extracted/snes2dhd ./build/virtual-pad.so build/m2-demo.sfc
```
