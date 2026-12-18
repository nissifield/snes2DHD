// Synthetic HD-2D profile loader, schema validator, and ROM matching tests.

#include <profile/profile.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>

namespace {

int failures = 0;

auto check(const char* label, bool cond) -> void {
  if(cond) return;
  std::fprintf(stderr, "profile: %s failed\n", label);
  failures++;
}

auto approx(float a, float b) -> bool {
  return std::fabs(a - b) < 1e-4f;
}

const char* kHashLower = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
const char* kHashUpper = "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF";
const char* kHashAlt   = "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210";

}  // namespace

auto main() -> int {
  using namespace snes2dhd::profile;

  // 1. Valid multi-scene profile parsing with escapes, unicode, defaults, and SHA-256 normalization.
  {
    const std::string json = R"({
      "schema_version": 1,
      "game_id": "synthetic-demo\u002d01",
      "rom_sha256": [
        ")" + std::string(kHashUpper) + R"(",
        ")" + std::string(kHashAlt) + R"("
      ],
      "scenes": [
        {
          "id": "overworld",
          "wram_addr": 4660,
          "wram_value": 7,
          "camera": { "fov_deg": 42.5, "pitch_deg": 30.0, "distance": 14.5 },
          "light": { "ambient": 0.45, "dir_x": -0.2, "dir_y": -0.9, "dir_z": 0.4, "bloom": 0.35, "dof": 0.25 },
          "layers": [
            { "layer": 0, "mode": "flat", "depth": 0.0, "tilt_deg": 15.0, "overlay": false, "shadow_receiver": true },
            { "layer": 2, "mode": "voxel", "depth": -3.5, "tilt_deg": 0.0, "overlay": true, "shadow_receiver": false }
          ],
          "sprites": [
            { "tile_hash": "a1b2c3d4e5f60708", "mode": "voxel", "depth_bias": 0.25, "height_scale": 1.75 }
          ]
        },
        {
          "id": "fallback-default",
          "layers": [ { "layer": 1 } ],
          "sprites": [ { "tile_hash": "0011223344556677" } ]
        }
      ]
    })";

    const auto res = parse_profile_json(json);
    check("valid parse ok", res.profile.has_value());
    check("valid no error", res.error.empty());
    check("valid no warnings", res.warnings.empty());
    if(res.profile) {
      const Profile& p = *res.profile;
      auto edited = p;
      edited.game_id = "Test \"A\"\\B\n\té";
      edited.game_id.push_back('\0');
      edited.scenes[0].id = "Scene\r\b\f\x1f\"\\";
      edited.scenes[0].camera.distance = std::nextafter(1.0f, 2.0f);
      edited.scenes[0].layers[0].depth = std::numeric_limits<float>::max();
      edited.scenes[0].sprites[0].extrusion_depth = 0.125f;
      const auto serialized = serialize_profile_json(edited);
      const auto round_trip = parse_profile_json(serialized);
      check("escaped multi-scene round trip", round_trip.profile == edited && round_trip.warnings.empty());
      check("deterministic JSON", serialized == serialize_profile_json(edited));
      check("schema_version == 1", p.schema_version == 1);
      check("game_id unicode escape", p.game_id == "synthetic-demo-01");
      check("rom_sha256 count", p.rom_sha256.size() == 2);
      check("rom_sha256 normalized lowercase", p.rom_sha256[0] == kHashLower);
      check("matches_rom lowercase", p.matches_rom(kHashLower));
      check("matches_rom uppercase", p.matches_rom(kHashUpper));
      check("matches_rom alt hash", p.matches_rom(kHashAlt));
      check("matches_rom non-matching", !p.matches_rom(std::string(64, 'a')));
      check("matches_rom invalid short", !p.matches_rom("0123"));
      check("matches_rom invalid hex", !p.matches_rom(std::string(63, '0') + "g"));

      check("scenes count == 2", p.scenes.size() == 2);
      const auto& s0 = p.scenes[0];
      check("scene0 id", s0.id == "overworld");
      check("scene0 has_selector", s0.has_selector);
      check("scene0 wram_addr", s0.wram_addr == 4660);
      check("scene0 wram_value", s0.wram_value == 7);
      check("scene0 fov", approx(s0.camera.fov_deg, 42.5f));
      check("scene0 pitch", approx(s0.camera.pitch_deg, 30.0f));
      check("scene0 distance", approx(s0.camera.distance, 14.5f));
      check("scene0 ambient", approx(s0.light.ambient, 0.45f));
      check("scene0 bloom", approx(s0.light.bloom, 0.35f));
      check("scene0 dof", approx(s0.light.dof, 0.25f));
      check("scene0 layers count", s0.layers.size() == 2);
      check("scene0 layer0", s0.layers[0].layer == 0 && s0.layers[0].mode == RenderMode::Flat && approx(s0.layers[0].tilt_deg, 15.0f) && !s0.layers[0].overlay && s0.layers[0].shadow_receiver);
      check("scene0 layer2", s0.layers[1].layer == 2 && s0.layers[1].mode == RenderMode::Voxel && approx(s0.layers[1].depth, -3.5f) && s0.layers[1].overlay && !s0.layers[1].shadow_receiver);
      check("scene0 sprites count", s0.sprites.size() == 1);
      check("scene0 sprite mode", s0.sprites[0].mode == RenderMode::Voxel && approx(s0.sprites[0].height_scale, 1.75f));

      const auto& s1 = p.scenes[1];
      check("scene1 no selector", !s1.has_selector);
      check("scene1 default camera", approx(s1.camera.fov_deg, 35.0f) && approx(s1.camera.distance, 10.0f));
      check("scene1 default light", approx(s1.light.ambient, 0.65f));
      check("scene1 layer1 default mode Stock2D", s1.layers[0].mode == RenderMode::Stock2D && !s1.layers[0].overlay && s1.layers[0].shadow_receiver);
      check("scene1 sprite default mode Flat", s1.sprites[0].mode == RenderMode::Flat);
    }
  }

  // 2. Partial/unknown keys and invalid per-element modes fall back safely to Stock2D with warnings.
  {
    const std::string json = std::string(R"({
      "schema_version": 1,
      "game_id": "synthetic-fallback",
      "rom_sha256": [")") + kHashLower + R"("],
      "extra_root_key": "ignored",
      "scenes": [
        {
          "id": "warn-scene",
          "future_flag": true,
          "camera": { "fov_deg": 50.0, "shutter": 180 },
          "light": { "ambient": 0.5, "fog": 0.1 },
          "layers": [
            { "layer": 0, "mode": "raytraced", "extra_layer": 1 },
            { "layer": 3, "mode": 42 }
          ],
          "sprites": [
            { "tile_hash": "deadbeef", "mode": "hologram", "extra_sprite": "x" }
          ]
        }
      ]
    })";

    const auto res = parse_profile_json(json);
    check("fallback parse ok", res.profile.has_value());
    check("fallback no error", res.error.empty());
    check("fallback warnings recorded", res.warnings.size() >= 7);
    if(res.profile) {
      const auto& s = res.profile->scenes[0];
      check("layer invalid string mode -> Stock2D", s.layers[0].mode == RenderMode::Stock2D);
      check("layer invalid type mode -> Stock2D", s.layers[1].mode == RenderMode::Stock2D);
      check("sprite invalid mode -> Stock2D", s.sprites[0].mode == RenderMode::Stock2D);
    }
  }

  // 3. Trust-boundary rejections (schema, hashes, bounds, malformed JSON, trailing data, depth).
  auto expect_rejected = [](const char* label, std::string_view json) {
    const auto res = parse_profile_json(json);
    check(label, !res.profile.has_value() && !res.error.empty());
  };

  const std::string valid_prefix = std::string(R"({"schema_version":1,"game_id":"g","rom_sha256":[")") + kHashLower + R"("],)";

  expect_rejected("reject empty string", "");
  expect_rejected("reject malformed JSON", "{bad json");
  expect_rejected("reject trailing garbage", valid_prefix + R"("scenes":[]} trailing)");
  expect_rejected("reject non-object root array", "[]");
  expect_rejected("reject non-object root string", "\"hello\"");
  expect_rejected("reject unsupported schema_version", std::string(R"({"schema_version":2,"game_id":"g","rom_sha256":[")") + kHashLower + R"("]})");
  expect_rejected("reject float schema_version", std::string(R"({"schema_version":1.5,"game_id":"g","rom_sha256":[")") + kHashLower + R"("]})");
  expect_rejected("reject empty game_id", std::string(R"({"schema_version":1,"game_id":"  ","rom_sha256":[")") + kHashLower + R"("]})");
  expect_rejected("reject empty rom_sha256", R"({"schema_version":1,"game_id":"g","rom_sha256":[]})");
  expect_rejected("reject short rom_sha256", R"({"schema_version":1,"game_id":"g","rom_sha256":["0123"]})");
  expect_rejected("reject non-hex rom_sha256", std::string(R"({"schema_version":1,"game_id":"g","rom_sha256":[")") + std::string(63, '0') + R"(z"]})");
  expect_rejected("reject layer < 0", valid_prefix + R"("scenes":[{"id":"s","layers":[{"layer":-1}]}]})");
  expect_rejected("reject layer > 3", valid_prefix + R"("scenes":[{"id":"s","layers":[{"layer":4}]}]})");
  expect_rejected("reject non-boolean overlay string", valid_prefix + R"("scenes":[{"id":"s","layers":[{"layer":0,"overlay":"true"}]}]})");
  expect_rejected("reject non-boolean overlay int", valid_prefix + R"("scenes":[{"id":"s","layers":[{"layer":0,"overlay":1}]}]})");
  expect_rejected("reject non-boolean shadow_receiver string", valid_prefix + R"("scenes":[{"id":"s","layers":[{"layer":0,"shadow_receiver":"false"}]}]})");
  expect_rejected("reject non-boolean shadow_receiver int", valid_prefix + R"("scenes":[{"id":"s","layers":[{"layer":0,"shadow_receiver":0}]}]})");
  expect_rejected("reject non-boolean mode7_hdma_override string", valid_prefix + R"("scenes":[{"id":"s","mode7_hdma_override":"true"}]})");
  expect_rejected("reject non-boolean mode7_hdma_override int", valid_prefix + R"("scenes":[{"id":"s","mode7_hdma_override":1}]})");
  expect_rejected("reject non-boolean preset mode7_hdma_override", valid_prefix + R"("presets":{"ow":{"mode7_hdma_override":"yes"}},"scenes":[]})");
  expect_rejected("reject non-boolean allow_color_math string", valid_prefix + R"("scenes":[{"id":"s","allow_color_math":"true"}]})");
  expect_rejected("reject non-boolean allow_color_math int", valid_prefix + R"("scenes":[{"id":"s","allow_color_math":1}]})");
  expect_rejected("reject non-boolean preset allow_color_math", valid_prefix + R"("presets":{"ow":{"allow_color_math":"yes"}},"scenes":[]})");
  expect_rejected("reject fov_deg < 5", valid_prefix + R"("scenes":[{"id":"s","camera":{"fov_deg":4.9}}]})");
  expect_rejected("reject fov_deg > 120", valid_prefix + R"("scenes":[{"id":"s","camera":{"fov_deg":120.1}}]})");
  expect_rejected("reject distance <= 0", valid_prefix + R"("scenes":[{"id":"s","camera":{"distance":0.0}}]})");
  expect_rejected("reject ambient > 1", valid_prefix + R"("scenes":[{"id":"s","light":{"ambient":1.1}}]})");
  expect_rejected("reject float overflow inf", valid_prefix + R"("scenes":[{"id":"s","layers":[{"layer":0,"depth":1e40}]}]})");
  expect_rejected("reject wram_addr >= 0x20000", valid_prefix + R"("scenes":[{"id":"s","wram_addr":131072,"wram_value":1}]})");
  expect_rejected("reject wram_value > 255", valid_prefix + R"("scenes":[{"id":"s","wram_addr":0,"wram_value":256}]})");
  expect_rejected("reject partial wram selector", valid_prefix + R"("scenes":[{"id":"s","wram_addr":16}]})");
  expect_rejected("reject empty wram_match", valid_prefix + R"("scenes":[{"id":"s","wram_match":[]}]})");
  expect_rejected("reject wram_match addr >= 0x20000", valid_prefix + R"("scenes":[{"id":"s","wram_match":[{"addr":131072,"value":1}]}]})");
  expect_rejected("reject wram_match mask > 255", valid_prefix + R"("scenes":[{"id":"s","wram_match":[{"addr":1,"value":1,"mask":256}]}]})");
  expect_rejected("reject mixed wram_match and wram_addr", valid_prefix + R"("scenes":[{"id":"s","wram_addr":1,"wram_value":2,"wram_match":[{"addr":1,"value":2}]}]})");
  expect_rejected("reject unknown preset", valid_prefix + R"("scenes":[{"id":"s","preset":"missing"}]})");
  expect_rejected("reject empty preset ref", valid_prefix + R"("scenes":[{"id":"s","preset":""}]})");
  expect_rejected("reject height_scale <= 0", valid_prefix + R"("scenes":[{"id":"s","sprites":[{"tile_hash":"aa","height_scale":0.0}]}]})");
  expect_rejected("reject empty tile_hash", valid_prefix + R"("scenes":[{"id":"s","sprites":[{"tile_hash":""}]}]})");
  expect_rejected("reject deep JSON nesting", std::string(80, '[') + std::string(80, ']'));

  // 4. >1 MiB cap in parse_profile_json.
  {
    std::string huge = valid_prefix + R"("scenes":[]})";
    huge.append(MaxProfileBytes + 1 - huge.size(), ' ');
    expect_rejected("reject >1 MiB in-memory JSON", huge);
  }

  // 5. File loading: missing, empty, valid file, and >1 MiB file cap.
  {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = std::filesystem::temp_directory_path() / ("snes2dhd-profile-test-" + std::to_string(now));
    std::filesystem::create_directories(dir);

    const auto missing_res = load_profile_file((dir / "missing.json").string());
    check("reject missing file", !missing_res.profile.has_value() && !missing_res.error.empty());

    const auto empty_path = dir / "empty.json";
    { std::ofstream f(empty_path, std::ios::binary); }
    const auto empty_res = load_profile_file(empty_path.string());
    check("reject empty file", !empty_res.profile.has_value() && !empty_res.error.empty());

    const auto valid_path = dir / "valid.json";
    {
      std::ofstream f(valid_path, std::ios::binary);
      f << valid_prefix << R"("scenes":[]})";
    }
    const auto valid_file_res = load_profile_file(valid_path.string());
    check("load valid file", valid_file_res.profile.has_value() && valid_file_res.profile->matches_rom(kHashUpper));

    Profile edited;
    edited.game_id = "edited";
    edited.rom_sha256 = {kHashLower};
    auto& scene = edited.scenes.emplace_back();
    scene.id = "default";
    scene.sprites.push_back({kHashUpper, RenderMode::Voxel, -0.125f, 1.25f, 0.5f});
    const auto original = dir / "original.json";
    std::filesystem::create_hard_link(valid_path, original);
    check("save profile", save_profile_file(valid_path.string(), edited).empty());
    check("saved file round trip", load_profile_file(valid_path.string()).profile == edited);
    check("atomic replacement leaves old inode intact", load_profile_file(original.string()).profile == valid_file_res.profile);

    auto invalid = edited;
    invalid.rom_sha256.clear();
    check("cannot save missing hashes", !save_profile_file(valid_path.string(), invalid).empty());
    invalid = edited;
    invalid.schema_version++;
    check("cannot save wrong version", !save_profile_file(valid_path.string(), invalid).empty());
    invalid = edited;
    invalid.scenes[0].camera.distance = std::numeric_limits<float>::infinity();
    check("cannot save infinity", !save_profile_file(valid_path.string(), invalid).empty());
    invalid = edited;
    invalid.scenes[0].sprites[0].tile_hash = "a1b2";
    check("cannot author legacy sprite IDs", !save_profile_file(valid_path.string(), invalid).empty());
    invalid = edited;
    invalid.scenes[0].id.clear();
    check("cannot save blank scene ID", !save_profile_file(valid_path.string(), invalid).empty());
    invalid = edited;
    invalid.game_id = "\xff";
    check("cannot save malformed UTF-8", !save_profile_file(valid_path.string(), invalid).empty());
    invalid = edited;
    invalid.scenes[0].wram_match = {{1, 2}};
    check("cannot silently enable a selector", !save_profile_file(valid_path.string(), invalid).empty());
    check("rejected edits preserve last save", load_profile_file(valid_path.string()).profile == edited);

    const auto blocked = dir / "blocked" / "profile.json";
    std::filesystem::create_directories(blocked);
    check("rename failure reported", !save_profile_file(blocked.string(), edited).empty());
    std::filesystem::remove(blocked);
    check("rename failure cleaned up", std::filesystem::is_empty(blocked.parent_path()));
    std::filesystem::create_hard_link(original, valid_path.string() + ".tmp");
    edited.game_id = "recovered";
    check("can save alongside stale temporary file", save_profile_file(valid_path.string(), edited).empty()
        && load_profile_file(valid_path.string()).profile == edited);
    check("stale temporary file untouched", load_profile_file(valid_path.string() + ".tmp").profile == valid_file_res.profile);

    const auto oversized_path = dir / "oversized.json";
    {
      std::ofstream f(oversized_path, std::ios::binary);
      std::string chunk(MaxProfileBytes + 16, ' ');
      f.write(chunk.data(), static_cast<std::streamsize>(chunk.size()));
    }
    const auto oversized_res = load_profile_file(oversized_path.string());
    check("reject >1 MiB file", !oversized_res.profile.has_value() && !oversized_res.error.empty());

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
  }

  // 6. Presets inheritance + scene-level overrides (independent of key order) + compound wram_match + mode7_hdma_override + allow_color_math.
  {
    const std::string json = valid_prefix
        + R"("scenes":[{"id":"return-to-crysta","camera":{"fov_deg":48.0},"light":{"bloom":0.4},)"
        + R"("layers":[{"layer":0,"mode":"voxel","depth":-1.0}],"mode7_hdma_override":false,"allow_color_math":false,"preset":"biome_town",)"
        + R"("wram_match":[{"addr":1150,"value":10},{"addr":1732,"value":64,"mask":64}]},)"
        + R"({"id":"crysta-base","preset":"biome_town","wram_addr":1150,"wram_value":10}],)"
        + R"("presets":{"biome_town":{"camera":{"fov_deg":38.0,"pitch_deg":28.0,"distance":13.0},)"
        + R"("light":{"ambient":0.55,"bloom":0.15,"dof":0.2},"layers":[{"layer":0,"mode":"flat","depth":0.0}],)"
        + R"("sprites":[{"tile_hash":"a1b2c3d4e5f60708","mode":"voxel"}],"mode7_hdma_override":true,"allow_color_math":true}}})";
    const auto res = parse_profile_json(json);
    check("preset+wram_match parse ok", res.profile.has_value() && res.error.empty() && res.warnings.empty());
    if(res.profile && res.profile->scenes.size() == 2) {
      check("resolved presets and masks round trip", parse_profile_json(serialize_profile_json(*res.profile)).profile == res.profile);
      const auto& s0 = res.profile->scenes[0];
      check("preset override camera", approx(s0.camera.fov_deg, 48.0f) && approx(s0.camera.pitch_deg, 28.0f) && approx(s0.camera.distance, 13.0f));
      check("preset override light", approx(s0.light.ambient, 0.55f) && approx(s0.light.bloom, 0.4f) && approx(s0.light.dof, 0.2f));
      check("preset override layers replaces", s0.layers.size() == 1 && s0.layers[0].mode == RenderMode::Voxel);
      check("preset inherited sprites", s0.sprites.size() == 1 && s0.sprites[0].mode == RenderMode::Voxel);
      check("preset override mode7_hdma_override false", !s0.mode7_hdma_override);
      check("preset override allow_color_math false", !s0.allow_color_math);
      check("wram_match parsed", s0.has_selector && s0.wram_match.size() == 2
          && s0.wram_match[0] == WramCondition{1150u, 10u, 255u}
          && s0.wram_match[1] == WramCondition{1732u, 64u, 64u});
      const auto& s1 = res.profile->scenes[1];
      check("preset inherited camera+layers", approx(s1.camera.fov_deg, 38.0f) && s1.layers.size() == 1 && s1.layers[0].mode == RenderMode::Flat);
      check("preset inherited mode7_hdma_override true", s1.mode7_hdma_override);
      check("preset inherited allow_color_math true", s1.allow_color_math);
    }
  }

  // 7. Authored Terranigma (PAL/EU) profile loads cleanly with zero warnings and resolved presets.
  {
    const auto terranigma_path = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path()
        / "profiles/terranigma-eu/profile.json";
    const auto res = load_profile_file(terranigma_path.string());
    check("terranigma profile loads ok", res.profile.has_value() && res.error.empty());
    check("terranigma profile zero warnings", res.warnings.empty());
    if(res.profile) {
      const Profile& p = *res.profile;
      check("terranigma game_id", p.game_id == "terranigma-eu");
      check("terranigma scenes count >= 7", p.scenes.size() >= 7);
      if(p.scenes.size() >= 7) {
        check("terranigma crysta_exterior_frozen compound selector + lighting",
            p.scenes[0].id == "crysta_exterior_frozen"
            && p.scenes[0].wram_match == std::vector<WramCondition>{{1150, 10}, {1151, 0}, {1732, 64, 64}}
            && p.scenes[0].allow_color_math && p.scenes[0].light.dir_y < 0.0f && p.scenes[0].light.dir_z < 0.0f
            && p.scenes[0].layers.size() == 3 && p.scenes[0].layers[2].overlay
            && p.scenes[0].layers[0].tilt_deg > p.scenes[0].camera.pitch_deg
            && p.scenes[0].layers[1].depth >= 0.0f && p.scenes[0].layers[1].shadow_receiver);
        check("terranigma crysta_exterior inherited lighting",
            p.scenes[1].id == "crysta_exterior"
            && p.scenes[1].wram_match == std::vector<WramCondition>{{1150, 10}, {1151, 0}}
            && p.scenes[1].camera.fov_deg > 40.0f && p.scenes[1].layers[0].tilt_deg > p.scenes[1].camera.pitch_deg
            && p.scenes[1].light.dir_y < 0.0f && p.scenes[1].light.dir_z < 0.0f);
        check("terranigma crysta_elders_hall interior preset",
            p.scenes[4].id == "crysta_elders_hall"
            && p.scenes[4].wram_match == std::vector<WramCondition>{{1150, 13}, {1151, 0}}
            && p.scenes[4].layers[0].tilt_deg > p.scenes[4].camera.pitch_deg
            && p.scenes[4].light.dir_y < 0.0f && p.scenes[4].light.dir_z < 0.0f);
      }
    }
  }

  // 8. Sprite extrusion_depth parsing and validation.
  {
    const auto ok = parse_profile_json(
        R"({"schema_version":1,"game_id":"v","rom_sha256":["aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"],)"
        R"("scenes":[{"id":"s","sprites":[{"tile_hash":"01","mode":"voxel","extrusion_depth":0.15},{"tile_hash":"02","mode":"voxel"}]}]})");
    check("extrusion_depth valid parse", ok.profile && ok.warnings.empty() && ok.profile->scenes[0].sprites.size() == 2
        && approx(ok.profile->scenes[0].sprites[0].extrusion_depth, 0.15f)
        && approx(ok.profile->scenes[0].sprites[1].extrusion_depth, 0.0f));
    for(const char* bad : {"0", "-0.1", "10.01", "\"0.1\""}) {
      const std::string j = std::string(R"({"schema_version":1,"game_id":"x","rom_sha256":["aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"],"scenes":[{"id":"s","sprites":[{"tile_hash":"01","extrusion_depth":)") + bad + "}]}]}";
      check("extrusion_depth invalid rejected", !parse_profile_json(j).profile.has_value());
    }
  }

  // 9. BG tile rules (tiles[]): parsing, preset inheritance/override, and strict rejections.
  {
    const std::string json = valid_prefix
        + R"("presets":{"town":{"tiles":[{"tile_hash":")" + kHashLower + R"(","mode":"voxel","depth_bias":-0.25,"extrusion_depth":0.6}]}},)"
        + R"("scenes":[{"id":"inherited","preset":"town"},)"
        + R"({"id":"overridden","preset":"town","tiles":[{"tile_hash":")" + kHashAlt + R"(","mode":"stock2d"}]}]})";
    const auto res = parse_profile_json(json);
    check("tiles: preset inherit+override ok", res.profile && res.error.empty() && res.warnings.empty());
    if(res.profile && res.profile->scenes.size() == 2) {
      check("tile rules round trip", parse_profile_json(serialize_profile_json(*res.profile)).profile == res.profile);
      const auto& t0 = res.profile->scenes[0].tiles;
      const auto& t1 = res.profile->scenes[1].tiles;
      check("tiles: inherited from preset", t0.size() == 1 && t0[0].tile_hash == kHashLower
          && t0[0].mode == RenderMode::Voxel && approx(t0[0].depth_bias, -0.25f) && approx(t0[0].extrusion_depth, 0.6f));
      check("tiles: overridden by scene", t1.size() == 1 && t1[0].tile_hash == kHashAlt
          && t1[0].mode == RenderMode::Stock2D && approx(t1[0].depth_bias, 0.0f) && approx(t1[0].extrusion_depth, 0.0f));
    }
    expect_rejected("tiles: uppercase hash rejected", valid_prefix + R"("scenes":[{"id":"s","tiles":[{"tile_hash":")" + kHashUpper + R"(","mode":"voxel"}]}]})");
    expect_rejected("tiles: short hash rejected", valid_prefix + R"("scenes":[{"id":"s","tiles":[{"tile_hash":"0123","mode":"voxel"}]}]})");
    expect_rejected("tiles: missing mode rejected", valid_prefix + R"("scenes":[{"id":"s","tiles":[{"tile_hash":")" + kHashLower + R"("}]}]})");
    expect_rejected("tiles: invalid mode rejected", valid_prefix + R"("scenes":[{"id":"s","tiles":[{"tile_hash":")" + kHashLower + R"(","mode":"Voxel"}]}]})");
    expect_rejected("tiles: extrusion_depth <= 0 rejected", valid_prefix + R"("scenes":[{"id":"s","tiles":[{"tile_hash":")" + kHashLower + R"(","mode":"voxel","extrusion_depth":0}]}]})");
    expect_rejected("tiles: extrusion_depth > 10 rejected", valid_prefix + R"("scenes":[{"id":"s","tiles":[{"tile_hash":")" + kHashLower + R"(","mode":"voxel","extrusion_depth":10.5}]}]})");
  }

  // 10. Rule edits preserve ordering and reject bad inputs before changing the scene.
  {
    SceneRule scene;
    const LayerRule overlay{3, RenderMode::Flat, 0.125f, 30, true, false};
    check("insert layers", upsert_layer_rule(scene, {3}) && upsert_layer_rule(scene, {0}));
    check("update layer", upsert_layer_rule(scene, overlay)
        && scene.layers == std::vector<LayerRule>{{0}, overlay});
    const SpriteRule sprite{kHashUpper, RenderMode::Voxel, -0.5f, 1.5f, 0.2f};
    check("insert sprites", upsert_sprite_rule(scene, {kHashLower}) && upsert_sprite_rule(scene, {kHashAlt}));
    check("update sprite ignoring case", upsert_sprite_rule(scene, sprite)
        && scene.sprites == std::vector<SpriteRule>{sprite, {kHashAlt}});

    const auto before = scene;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    check("reject invalid layers", !upsert_layer_rule(scene, {-1}) && !upsert_layer_rule(scene, {4})
        && !upsert_layer_rule(scene, {0, RenderMode::Flat, inf})
        && !upsert_layer_rule(scene, {0, RenderMode::Flat, 0, nan})
        && !upsert_layer_rule(scene, {0, RenderMode::Flat, 0, 91}));
    check("reject invalid sprites", !upsert_sprite_rule(scene, {}) && !upsert_sprite_rule(scene, {"  "})
        && !upsert_sprite_rule(scene, {kHashLower, RenderMode::Flat, nan})
        && !upsert_sprite_rule(scene, {kHashLower, RenderMode::Flat, 0, inf})
        && !upsert_sprite_rule(scene, {kHashLower, RenderMode::Flat, 0, 0})
        && !upsert_sprite_rule(scene, {kHashLower, RenderMode::Flat, 0, -1})
        && !upsert_sprite_rule(scene, {kHashLower, RenderMode::Flat, 0, 1, nan})
        && !upsert_sprite_rule(scene, {kHashLower, RenderMode::Flat, 0, 1, 11}));
    check("invalid edits leave scene unchanged", scene == before);
  }

  if(failures) {
    std::fprintf(stderr, "profile: %d failure(s)\n", failures);
    return 1;
  }
  std::printf("profile: all checks ok\n");
  return 0;
}
