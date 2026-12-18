#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace snes2dhd::profile {

inline constexpr std::uint32_t ProfileSchemaVersion = 1;
inline constexpr std::size_t MaxProfileBytes = 1024 * 1024;

enum class RenderMode { Stock2D, Flat, Voxel };

struct LayerRule {
  int layer = 0;  // 0..3 for BG1..BG4
  RenderMode mode = RenderMode::Stock2D;
  float depth = 0.0f;
  float tilt_deg = 0.0f;
  bool overlay = false;
  bool shadow_receiver = true;

  bool operator==(const LayerRule&) const = default;
};

struct SpriteRule {
  std::string tile_hash;
  RenderMode mode = RenderMode::Flat;
  float depth_bias = 0.0f;
  float height_scale = 1.0f;
  float extrusion_depth = 0.0f;

  bool operator==(const SpriteRule&) const = default;
};

struct TileRule {
  std::string tile_hash;
  RenderMode mode = RenderMode::Flat;
  float depth_bias = 0.0f;
  float extrusion_depth = 0.0f;

  bool operator==(const TileRule&) const = default;
};

struct CameraPreset {
  float fov_deg = 35.0f;
  float pitch_deg = 25.0f;
  float distance = 10.0f;

  bool operator==(const CameraPreset&) const = default;
};

struct LightPreset {
  float ambient = 0.65f;
  float dir_x = 0.3f, dir_y = -0.8f, dir_z = 0.5f;
  float bloom = 0.0f;
  float dof = 0.0f;

  bool operator==(const LightPreset&) const = default;
};

struct WramCondition {
  std::uint32_t addr = 0;
  std::uint8_t value = 0;
  std::uint8_t mask = 255;

  bool operator==(const WramCondition&) const = default;
};

struct SceneRule {
  std::string id;
  std::uint32_t wram_addr = 0;
  std::uint8_t wram_value = 0;
  bool has_selector = false;
  std::vector<WramCondition> wram_match;
  CameraPreset camera;
  LightPreset light;
  std::vector<LayerRule> layers;
  std::vector<SpriteRule> sprites;
  std::vector<TileRule> tiles;
  bool mode7_hdma_override = false;
  bool allow_color_math = false;

  bool operator==(const SceneRule&) const = default;
};

struct Profile {
  std::uint32_t schema_version = ProfileSchemaVersion;
  std::string game_id;
  std::vector<std::string> rom_sha256;
  std::vector<SceneRule> scenes;

  bool matches_rom(std::string_view sha256) const;
  bool operator==(const Profile&) const = default;
};

struct LoadResult {
  std::optional<Profile> profile;
  std::vector<std::string> warnings;
  std::string error;
};

LoadResult parse_profile_json(std::string_view json_text);
LoadResult load_profile_file(const std::string& path);

// Writes resolved scenes inline. Throws std::invalid_argument for unrepresentable values.
std::string serialize_profile_json(const Profile& profile);
// Returns an empty string on success, or an error without replacing the file.
std::string save_profile_file(const std::string& path, const Profile& profile);
bool upsert_layer_rule(SceneRule& scene, const LayerRule& rule);
bool upsert_sprite_rule(SceneRule& scene, const SpriteRule& rule);

}  // namespace snes2dhd::profile
