# Local profile-authoring snapshots

The headless tool can capture completed-frame state and list graphics hashes for M3 profile work. All captures and save states stay local. Use the ignored `framestate-dumps/` directory for captures.

## Capture from boot

```sh
mkdir -p framestate-dumps
./build/snes2dhd-headless --frames 300 --dump-frame-state framestate-dumps/opening.s2fs "$ROM"
./build/snes2dhd-headless --tile-hashes 4 framestate-dumps/opening.s2fs > framestate-dumps/opening-tiles.tsv
```

The summary line reports the rendered frame's hash. Compute the ROM's profile identity separately with `sha256sum "$ROM"`.

Repeat `--wram ADDR` to sample bytes under investigation. Decimal and `0x` hexadecimal values are accepted. Offsets are 0 through 131071. The capture API also accepts banked addresses from `0x7e0000` through `0x7fffff`, preserving the supplied address in the dump. Profile JSON uses offsets, so subtract `0x7e0000` from a banked debugger address when authoring a selector.

For example, sample offset zero and read the captured WRAM records with Python's standard library. Zero is illustrative; it is not a verified game selector.

```sh
./build/snes2dhd-headless --frames 300 --wram 0 --dump-frame-state framestate-dumps/sample.s2fs "$ROM"
python3 - framestate-dumps/sample.s2fs <<'PY'
import struct
import sys
from pathlib import Path

raw = Path(sys.argv[1]).read_bytes()
magic, version, index, width, height, regs, memory, reserved = struct.unpack_from("<4sIQHHIII", raw)
assert (magic, version, reserved) == (b"S2FS", 1, 0)
start = 32 + 4 * regs
assert len(raw) == start + 8 * memory
for scanline, space, value, address in struct.iter_unpack("<HBBI", raw[start:]):
    if space == 3:
        print(f"WRAM {address:#08x} = {value:#04x}")
PY
```

## Capture a saved scene

In the SDL frontend, reach the scene and press **F5** to write `<rom>.state`. Use the same ROM file and a compatible snes2DHD build when restoring it.

```sh
./build/snes2dhd-headless --frames 1 --load-state "$ROM.state" --dump-frame-state framestate-dumps/scene.s2fs "$ROM"
./build/snes2dhd-headless --tile-hashes 4 framestate-dumps/scene.s2fs
```

The frame count starts after restoration. Snapshot indices count completed frames in the current headless session. The save-state decoder checks format and compatibility fields. It relies on the caller to supply the matching ROM.

## Snapshot contents

The existing S2FS binary format stores the emitted frame's dimensions and zero-based index, 65,536 VRAM bytes, 544 OAM bytes, 512 CGRAM bytes and the requested WRAM bytes. Dimensions include the core's output borders. Memory coordinates retain their native SNES meaning.

Entries carry scanline zero and describe boundary state. Reconstructed registers are `$2100`, `$2101`, `$2105`, `$212C`, `$212D` and `$2133`. In Mode 7, the snapshot also records the decoded `$210D–$210E` offsets, `$211A` settings and `$211B–$2120` matrix/center values. This inventory defines the available register data.

Capture runs independently of HD rendering, including video states that select the stock renderer. The C++ `snapshot_frame_state` API runs on the emulation thread immediately after `run_frame`. State synchronization invalidates readiness until another frame completes.

## Tile hash output

The TSV columns are `vram_addr`, `bpp` and `sha256`. Addresses are ascending hexadecimal byte offsets. Choose 2, 4 or 8 bits per pixel. The tool hashes aligned planar chunks of 16, 32 or 64 bytes and omits all-zero chunks.

The existing sprite matcher uses the first 4-bpp OBJ tile's graphics hash. The VRAM list also contains background tiles and tile-map data, so verify which address belongs to the intended sprite. Mode 7 linear graphics use a different layout.

For scene selectors, compare samples during movement, dialogue, exits and return visits. Verify candidate bytes on the exact ROM revision before adding them to a profile. Keep game-derived dumps, saves and ROMs local. Profile files may contain verified graphics hashes and WRAM selectors.

## Try a new game

Start with two contrasting playable scenes and a third location that should remain in Stock 2D. For example, walk through a scrolling street into a furnished room, open dialogue, then visit the unhandled area and return. Repeat after loading a compatible state. Record what you actually played separately from the rules in the profile.

1. **Identify the exact revision.** Hash the whole file including any copier header. Use a new game ID and a lowercase ROM digest. The packaged launcher lists specific profiles. For a new one, run `build/snes2dhd --profile "$PROFILE" --hd "$ROM"` directly.
2. **Check the selector.** Sample both bytes of a location word during movement, menu transitions and return visits. Pass your own offsets to `tools/profiles/inspect_wram.py` with repeated `--wram` arguments. The defaults are for Terranigma. A story flag distinguishes frozen Crysta, while Chrono Trigger needs a menu check because the map number can persist. Verify each condition on your own game. More conditions win, with declaration order breaking ties. Omit a selectorless default until the third location reliably falls back.
3. **Check every visible layer.** Start flat. Keep text readable as panels appear and disappear. A scene’s layer list replaces the preset list. An omitted active background can trigger whole-frame fallback. Check overlapping characters, doorways and shadows before raising a few stable architectural tiles. Chrono Trigger’s lighting and battle handling depend on game-specific code.
4. **Verify the capture.** The snapshot tool warns on a mismatched ROM and can continue. Discard that run. A matched scene can still produce zero HD draws. Use a fresh output directory per attempt so old images cannot be mistaken for new ones.

```sh
python3 -I tools/profiles/validate.py "$PROFILE" || exit 1
out=$(mktemp -d) || exit 1
build/snes2dhd-gpu-snap --profile "$PROFILE" --load-state "$STATE" \
  --frames 1 --size 1440x1080 --stock "$out/stock.ppm" --hd "$out/hd.ppm" "$ROM"
printf 'Local captures in %s\n' "$out"
```

For an HD scene require the expected scene ID, `valid=1`, positive `draws` and two new nonempty images. For the unhandled location expect `scene=(none)`, zero draws and only a stock capture. Check automatic recovery, animation and audio during [normal playback](playtesting.md). A still image cannot verify pacing.

### Saving profiles from C++

The [profile library](../src/profile/profile.hpp) provides `upsert_layer_rule`, `upsert_sprite_rule`, `serialize_profile_json` and `save_profile_file`. Save to a working copy first. Saving writes resolved scenes inline, so shared presets expand and unused definitions disappear. The writer checks the result before replacing a file and returns an empty string on success. Review the diff and run the [schema validator](profile-format.md) before submitting a profile.
