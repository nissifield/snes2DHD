import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[2]
VALIDATE = ROOT / "tools/profiles/validate.py"


def validate(*paths):
    return subprocess.run([sys.executable, "-I", VALIDATE, *paths],
                          capture_output=True, text=True, check=False)


def main():
    if importlib.util.find_spec("jsonschema") is None:
        print("SKIP: install the Python jsonschema package to validate profiles")
        return 77

    generated = [Path(path) for path in sys.argv[1:]]
    authored = sorted((ROOT / "profiles").glob("*/profile.json"))
    profile = json.loads(generated[0].read_text(encoding="utf-8"))
    synthetic_hash = profile["rom_sha256"][0]

    def with_scene(**fields):
        return {**profile, "scenes": [{"id": "synthetic", **fields}]}

    valid_scene = {
        **profile,
        "presets": {"town": {"camera": {"fov_deg": 40}, "light": {"ambient": 0.6},
                             "layers": [{"layer": 0, "mode": "flat"}],
                             "tiles": [{"tile_hash": synthetic_hash.lower(), "mode": "voxel", "depth_bias": -0.2, "extrusion_depth": 0.5}],
                             "mode7_hdma_override": True, "allow_color_math": True}},
        "scenes": [
            {"id": "synthetic", "wram_addr": 131071, "wram_value": 255, "mode7_hdma_override": False,
             "allow_color_math": False,
             "layers": [{"layer": 0, "mode": "flat", "shadow_receiver": True},
                        {"layer": 1, "mode": "flat", "shadow_receiver": False},
                        {"layer": 2, "mode": "stock2d", "overlay": True}],
             "sprites": [{"tile_hash": synthetic_hash.upper(), "mode": "voxel", "extrusion_depth": 0.12}],
             "tiles": [{"tile_hash": synthetic_hash.lower(), "mode": "flat"}]},
            {"id": "compound-preset", "preset": "town",
             "wram_match": [{"addr": 1150, "value": 10}, {"addr": 1732, "value": 64, "mask": 64}]},
        ],
    }
    invalid_cases = {
        "wrong-version": ({**profile, "schema_version": 2}, "$.schema_version"),
        "float-version": ({**profile, "schema_version": 1.0}, "$.schema_version"),
        "blank-game-id": ({**profile, "game_id": " \t\r\n"}, "$.game_id"),
        "wrong-rom-hash": ({**profile, "rom_sha256": [synthetic_hash + "\n"]}, "$.rom_sha256[0]"),
        "selector-no-value": (with_scene(wram_addr=0), "'wram_value' is a dependency"),
        "selector-no-address": (with_scene(wram_value=0), "'wram_addr' is a dependency"),
        "selector-address-range": (with_scene(wram_addr=131072, wram_value=0), "$.scenes[0].wram_addr"),
        "selector-value-range": (with_scene(wram_addr=0, wram_value=256), "$.scenes[0].wram_value"),
        "wram-match-empty": (with_scene(wram_match=[]), "$.scenes[0].wram_match"),
        "wram-match-mask-range": (with_scene(wram_match=[{"addr": 0, "value": 1, "mask": 256}]), "$.scenes[0].wram_match[0].mask"),
        "wram-match-mixed": (with_scene(wram_addr=1, wram_value=2, wram_match=[{"addr": 1, "value": 2}]), "$.scenes[0]"),
        "preset-empty-ref": (with_scene(preset=""), "$.scenes[0].preset"),
        "preset-unknown-ref": (with_scene(preset="missing"), "$.scenes[0].preset: unknown preset 'missing'"),
        "preset-unknown-key": ({**profile, "presets": {"bad": {"id": "x"}}}, "Additional properties are not allowed"),
        "scene-no-id": ({**profile, "scenes": [{}]}, "'id' is a required property"),
        "layer-range": (with_scene(layers=[{"layer": 4}]), "$.scenes[0].layers[0].layer"),
        "layer-exponent": (json.dumps(with_scene(layers=[{"layer": 0}])).replace('"layer": 0', '"layer": 0e0'),
                           "$.scenes[0].layers[0].layer"),
        "unknown-mode": (with_scene(layers=[{"layer": 0, "mode": "Flat"}]), "$.scenes[0].layers[0].mode"),
        "overlay-non-boolean": (with_scene(layers=[{"layer": 0, "overlay": "yes"}]), "$.scenes[0].layers[0].overlay"),
        "shadow-receiver-non-boolean": (with_scene(layers=[{"layer": 0, "shadow_receiver": "no"}]), "$.scenes[0].layers[0].shadow_receiver"),
        "mode7-hdma-override-scene-non-boolean": (with_scene(mode7_hdma_override="yes"), "$.scenes[0].mode7_hdma_override"),
        "mode7-hdma-override-preset-non-boolean": ({**profile, "presets": {"bad": {"mode7_hdma_override": 1}}}, "$.presets.bad.mode7_hdma_override"),
        "allow-color-math-scene-non-boolean": (with_scene(allow_color_math="yes"), "$.scenes[0].allow_color_math"),
        "allow-color-math-preset-non-boolean": ({**profile, "presets": {"bad": {"allow_color_math": 1}}}, "$.presets.bad.allow_color_math"),
        "unknown-key": (with_scene(camera={"fov": 45}), "Additional properties are not allowed"),
        "camera-range": (with_scene(camera={"fov_deg": 121}), "$.scenes[0].camera.fov_deg"),
        "camera-distance-rounds-to-zero": (with_scene(camera={"distance": 1e-50}), "$.scenes[0].camera.distance"),
        "light-float-range": (with_scene(light={"bloom": 1e39}), "$.scenes[0].light.bloom"),
        "bad-sprite-hash": (with_scene(sprites=[{"tile_hash": "a1"}]), "$.scenes[0].sprites[0].tile_hash"),
        "sprite-extrusion-zero": (with_scene(sprites=[{"tile_hash": synthetic_hash, "extrusion_depth": 0}]), "$.scenes[0].sprites[0].extrusion_depth"),
        "sprite-extrusion-too-large": (with_scene(sprites=[{"tile_hash": synthetic_hash, "extrusion_depth": 10.1}]), "$.scenes[0].sprites[0].extrusion_depth"),
        "sprite-extrusion-string": (with_scene(sprites=[{"tile_hash": synthetic_hash, "extrusion_depth": "0.1"}]), "$.scenes[0].sprites[0].extrusion_depth"),
        "tile-hash-upper": (with_scene(tiles=[{"tile_hash": synthetic_hash.upper(), "mode": "voxel"}]), "$.scenes[0].tiles[0].tile_hash"),
        "tile-hash-short": (with_scene(tiles=[{"tile_hash": "abcd", "mode": "voxel"}]), "$.scenes[0].tiles[0].tile_hash"),
        "tile-missing-mode": (with_scene(tiles=[{"tile_hash": synthetic_hash.lower()}]), "'mode' is a required property"),
        "tile-extrusion-zero": (with_scene(tiles=[{"tile_hash": synthetic_hash.lower(), "mode": "voxel", "extrusion_depth": 0}]), "$.scenes[0].tiles[0].extrusion_depth"),
        "tile-extrusion-too-large": (with_scene(tiles=[{"tile_hash": synthetic_hash.lower(), "mode": "voxel", "extrusion_depth": 10.1}]), "$.scenes[0].tiles[0].extrusion_depth"),
        "tile-unknown-key": (with_scene(tiles=[{"tile_hash": synthetic_hash.lower(), "mode": "voxel", "extra": 1}]), "Additional properties are not allowed"),
        "duplicate-key": ('{"game_id":"first","game_id":"second"}', "duplicate JSON key"),
        "nonfinite-number": (with_scene(light={"ambient": float("nan")}), "non-finite JSON number"),
        "overflowing-number": (json.dumps(with_scene(camera={"distance": 10})).replace('"distance": 10', '"distance": 1e999'),
                               "JSON number out of finite double range"),
        "unpaired-surrogate": ({**profile, "game_id": "\ud800"}, "surrogates not allowed"),
        "oversize": (' ' * (1024 * 1024 + 1), "profile exceeds 1 MiB limit"),
    }

    with tempfile.TemporaryDirectory() as directory:
        temp = Path(directory)
        accepted = temp / "valid-selector-and-sprite.json"
        accepted.write_text(json.dumps(valid_scene), encoding="utf-8")
        good_paths = [*generated, *authored, accepted]
        result = validate(*good_paths)
        expected = [f"{path}: valid profile v1" for path in good_paths]
        assert result.returncode == 0 and result.stdout.splitlines() == expected, result

        bad_paths = {}
        for name, (contents, diagnostic) in invalid_cases.items():
            path = temp / f"{name}.json"
            path.write_text(contents if isinstance(contents, str) else json.dumps(contents), encoding="utf-8")
            bad_paths[path] = diagnostic
        result = validate(*bad_paths, accepted)
        assert result.returncode == 1 and result.stdout.splitlines() == [f"{accepted}: valid profile v1"], result
        failures = result.stderr.splitlines()
        for path, diagnostic in bad_paths.items():
            assert any(line.startswith(f"{path}: ") and diagnostic in line for line in failures), (path, result)

    print(f"profile schema: {len(generated)} generated and {len(authored)} authored profiles valid")
    return 0


if __name__ == "__main__":
    sys.exit(main())
