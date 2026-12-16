#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace snes2dhd::scene {

struct Vec3 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;

  bool operator==(const Vec3&) const = default;
};

struct Plane {
  int layer = 0;
  float depth = 0.0f;
  float tilt_deg = 0.0f;
  bool stock_2d = false;
  bool overlay = false;
  bool shadow_receiver = true;

  bool operator==(const Plane&) const = default;
};

struct Billboard {
  std::uint8_t oam_index = 0;
  float x = 0.0f;
  float y = 0.0f;
  float depth = 0.0f;
  float width = 8.0f;
  float height = 8.0f;
  bool voxel = false;
  float height_scale = 1.0f;
  float extrusion_depth = 0.0f;
  std::uint32_t mask_width = 0;
  std::uint32_t mask_height = 0;
  std::vector<std::uint8_t> opaque_mask;

  bool operator==(const Billboard&) const = default;
};

struct TileOverride {
  std::string tile_hash;
  float depth_bias = 0.0f;
  float extrusion_depth = 0.0f;
  bool voxel = false;
  bool stock_2d = false;

  bool operator==(const TileOverride&) const = default;
};

struct Mode7GroundPlane {
  bool active = false;
  float m7a = 1.0f;
  float m7b = 0.0f;
  float m7c = 0.0f;
  float m7d = 1.0f;
  std::int16_t center_x = 0;
  std::int16_t center_y = 0;
  std::int16_t scroll_x = 0;
  std::int16_t scroll_y = 0;
  std::uint8_t m7sel = 0;
  float depth = 0.0f;
  float tilt_deg = 0.0f;
  bool hdma_override = false;

  bool operator==(const Mode7GroundPlane&) const = default;
};

struct Camera {
  float fov_deg = 0.0f;
  float pitch_deg = 0.0f;
  float distance = 1.0f;
  bool orthographic = true;

  bool operator==(const Camera&) const = default;
};

struct Lighting {
  float ambient = 1.0f;
  Vec3 direction{0.0f, 0.0f, -1.0f};
  float bloom = 0.0f;
  float dof = 0.0f;

  bool operator==(const Lighting&) const = default;
};

// Values are shared with the preview fragment shaders.
enum class Sunlight { None, Field, Daylight, Window, Map, Open, Forest, Fire, Steel, Moon, Snow, Hearth, Clear };

struct Scene {
  bool is_stock_2d = true;
  bool allow_color_math = false;
  std::uint16_t width = 256;
  std::uint16_t height = 224;
  std::string active_scene_id;
  Sunlight sunlight = Sunlight::None;
  float seconds = 0;
  Camera camera;
  Lighting lighting;
  std::vector<Plane> planes;
  std::vector<Billboard> billboards;
  std::vector<TileOverride> tile_overrides;
  std::optional<Mode7GroundPlane> mode7;

  bool operator==(const Scene&) const = default;
};

}  // namespace snes2dhd::scene
