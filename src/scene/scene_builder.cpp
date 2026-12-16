#include <scene/scene_builder.hpp>

#include <tools/tile_hash.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace snes2dhd::scene {
namespace {

struct PpuState {
  std::uint8_t obsel = 0;
  std::uint8_t bgmode = 0;
  std::uint8_t m7sel = 0;
  std::uint8_t tm = 0;
  bool has_tm = false;
  std::uint8_t m7_latch = 0;
  std::uint16_t m7a = 0x0100u;
  std::uint16_t m7b = 0;
  std::uint16_t m7c = 0;
  std::uint16_t m7d = 0x0100u;
  std::uint16_t m7x = 0;
  std::uint16_t m7y = 0;
  std::uint16_t m7hofs = 0;
  std::uint16_t m7vofs = 0;
};

auto make_stock_2d_scene(const FrameState& frame) -> Scene {
  Scene scene;
  scene.is_stock_2d = true;
  scene.width = frame.width;
  scene.height = frame.height;
  scene.planes.push_back(Plane{0, 0.0f, 0.0f, true});
  return scene;
}

auto select_scene_rule(const FrameState& frame, const profile::Profile& profile) -> const profile::SceneRule* {
  if(profile.scenes.empty()) return nullptr;

  bool has_any_selector = false;
  for(const auto& s : profile.scenes) {
    if(s.has_selector || !s.wram_match.empty()) {
      has_any_selector = true;
      break;
    }
  }

  std::unordered_map<std::uint32_t, std::uint8_t> wram;
  if(has_any_selector) {
    for(const auto& m : frame.mem_writes) {
      if(m.space == MemorySpace::Wram) wram[m.addr] = m.value;
    }
  }

  auto matches_cond = [&](const profile::WramCondition& c) -> bool {
    const auto it = wram.find(c.addr);
    return it != wram.end() && (it->second & c.mask) == (c.value & c.mask);
  };

  // Higher condition count wins (e.g. compound story variant beats single map-ID); ties break by declaration order.
  const profile::SceneRule* best_match = nullptr;
  std::size_t best_specificity = 0;
  const profile::SceneRule* default_scene = nullptr;
  for(const auto& s : profile.scenes) {
    if(!s.wram_match.empty()) {
      if(s.wram_match.size() <= best_specificity) continue;
      bool all_match = true;
      for(const auto& c : s.wram_match) {
        if(!matches_cond(c)) {
          all_match = false;
          break;
        }
      }
      if(all_match) {
        best_match = &s;
        best_specificity = s.wram_match.size();
      }
    } else if(s.has_selector) {
      if(1u <= best_specificity) continue;
      if(matches_cond(profile::WramCondition{s.wram_addr, s.wram_value, 255u})) {
        best_match = &s;
        best_specificity = 1u;
      }
    } else if(!default_scene) {
      default_scene = &s;
    }
  }
  return best_match ? best_match : default_scene;
}

auto read_ppu_state(const FrameState& frame) -> PpuState {
  PpuState state;
  // Mode 7 write-twice registers ($210D, $210E, $211B-$2120) share one 8-bit hardware latch.
  auto latch_mode7 = [&](std::uint16_t& target, std::uint8_t value) {
    target = static_cast<std::uint16_t>((static_cast<std::uint16_t>(value) << 8) | state.m7_latch);
    state.m7_latch = value;
  };
  for(const auto& w : frame.reg_writes) {
    switch(w.reg) {
    case 0x01: state.obsel = w.value; break;
    case 0x05: state.bgmode = w.value; break;
    case 0x0d: latch_mode7(state.m7hofs, w.value); break;
    case 0x0e: latch_mode7(state.m7vofs, w.value); break;
    case 0x1a: state.m7sel = w.value; break;
    case 0x1b: latch_mode7(state.m7a, w.value); break;
    case 0x1c: latch_mode7(state.m7b, w.value); break;
    case 0x1d: latch_mode7(state.m7c, w.value); break;
    case 0x1e: latch_mode7(state.m7d, w.value); break;
    case 0x1f: latch_mode7(state.m7x, w.value); break;
    case 0x20: latch_mode7(state.m7y, w.value); break;
    case 0x2c:
      state.tm = w.value;
      state.has_tm = true;
      break;
    default: break;
    }
  }
  return state;
}

auto decode_m7_fixed8_8(std::uint16_t raw) -> float {
  return static_cast<float>(static_cast<std::int16_t>(raw)) / 256.0f;
}

auto decode_m7_signed13(std::uint16_t raw) -> std::int16_t {
  const std::uint16_t masked = static_cast<std::uint16_t>(raw & 0x1fffu);
  return static_cast<std::int16_t>((masked & 0x1000u) != 0 ? (masked | 0xe000u) : masked);
}

auto build_mode7(const profile::SceneRule& rule, const PpuState& ppu) -> std::optional<Mode7GroundPlane> {
  if((ppu.bgmode & 0x07u) != 7u) return std::nullopt;

  Mode7GroundPlane plane;
  plane.active = true;
  plane.m7a = decode_m7_fixed8_8(ppu.m7a);
  plane.m7b = decode_m7_fixed8_8(ppu.m7b);
  plane.m7c = decode_m7_fixed8_8(ppu.m7c);
  plane.m7d = decode_m7_fixed8_8(ppu.m7d);
  plane.center_x = decode_m7_signed13(ppu.m7x);
  plane.center_y = decode_m7_signed13(ppu.m7y);
  plane.scroll_x = decode_m7_signed13(ppu.m7hofs);
  plane.scroll_y = decode_m7_signed13(ppu.m7vofs);
  plane.m7sel = ppu.m7sel;
  plane.hdma_override = rule.mode7_hdma_override;
  for(const auto& layer_rule : rule.layers) {
    if(layer_rule.layer == 0) {
      plane.depth = layer_rule.depth;
      plane.tilt_deg = layer_rule.tilt_deg;
    }
  }
  return plane;
}

auto sprite_dimensions(std::uint8_t obsel, bool large) -> std::pair<int, int> {
  static constexpr std::array<int, 8> kSmallW = {8, 8, 8, 16, 16, 32, 16, 16};
  static constexpr std::array<int, 8> kSmallH = {8, 8, 8, 16, 16, 32, 32, 32};
  static constexpr std::array<int, 8> kLargeW = {16, 32, 64, 32, 64, 64, 32, 32};
  static constexpr std::array<int, 8> kLargeH = {16, 32, 64, 32, 64, 64, 64, 32};

  const std::size_t base = static_cast<std::size_t>((obsel >> 5) & 0x07u);
  if(large) return {kLargeW[base], kLargeH[base]};
  return {kSmallW[base], kSmallH[base]};
}

constexpr std::uint32_t kVramBytes = 65536u;
constexpr std::uint32_t kTile4bppBytes = 32u;

auto ascii_lower(char c) -> char {
  if(c >= 'A' && c <= 'Z') return static_cast<char>(c - 'A' + 'a');
  return c;
}

auto is_sha256_hex(std::string_view text) -> bool {
  if(text.size() != 64u) return false;
  for(char c : text) {
    const bool is_hex = (c >= '0' && c <= '9')
        || (c >= 'a' && c <= 'f')
        || (c >= 'A' && c <= 'F');
    if(!is_hex) return false;
  }
  return true;
}

auto to_lower_ascii(std::string_view text) -> std::string {
  std::string out;
  out.reserve(text.size());
  for(char c : text) out.push_back(ascii_lower(c));
  return out;
}

auto obj_tile_vram_addr(std::uint8_t obsel, std::uint8_t tile, std::uint8_t attr) -> std::uint32_t {
  const std::uint32_t base_bytes = static_cast<std::uint32_t>(obsel & 0x07u) << 14u;
  const std::uint32_t gap_bytes = static_cast<std::uint32_t>((obsel >> 3u) & 0x03u) << 13u;
  const std::uint32_t table_offset = (attr & 0x01u) != 0u ? (0x2000u + gap_bytes) : 0u;
  return (base_bytes + table_offset + static_cast<std::uint32_t>(tile) * kTile4bppBytes) & 0xffffu;
}

auto decode_4bpp_opacity_mask(const std::array<std::uint8_t, kTile4bppBytes>& tile,
                              std::uint8_t attr) -> std::vector<std::uint8_t> {
  std::vector<std::uint8_t> mask(64u, 0u);
  const bool hflip = (attr & 0x40u) != 0u;
  const bool vflip = (attr & 0x80u) != 0u;
  for(std::uint32_t y = 0u; y < 8u; ++y) {
    const std::uint32_t sy = vflip ? (7u - y) : y;
    const std::uint8_t row = static_cast<std::uint8_t>(
        tile[sy * 2u] | tile[sy * 2u + 1u] | tile[16u + sy * 2u] | tile[16u + sy * 2u + 1u]);
    for(std::uint32_t x = 0u; x < 8u; ++x) {
      const std::uint32_t bit = hflip ? x : (7u - x);
      mask[y * 8u + x] = static_cast<std::uint8_t>((row >> bit) & 1u);
    }
  }
  return mask;
}

auto parse_hex_tile_id(std::string_view text) -> std::optional<std::uint16_t> {
  if(text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
    text.remove_prefix(2);
  }
  if(text.empty() || text.size() > 4) return std::nullopt;

  std::uint32_t value = 0;
  for(char c : text) {
    value <<= 4;
    if(c >= '0' && c <= '9') value |= static_cast<std::uint32_t>(c - '0');
    else if(c >= 'a' && c <= 'f') value |= static_cast<std::uint32_t>(c - 'a' + 10);
    else if(c >= 'A' && c <= 'F') value |= static_cast<std::uint32_t>(c - 'A' + 10);
    else return std::nullopt;
  }
  if(value > 0x1ffu) return std::nullopt;
  return static_cast<std::uint16_t>(value);
}

auto build_planes(const profile::SceneRule& rule, const PpuState& ppu) -> std::vector<Plane> {
  std::array<std::optional<Plane>, 4> by_layer;
  for(const auto& layer_rule : rule.layers) {
    if(layer_rule.layer < 0 || layer_rule.layer >= 4) continue;
    by_layer[static_cast<std::size_t>(layer_rule.layer)] = Plane{
      layer_rule.layer,
      layer_rule.depth,
      layer_rule.tilt_deg,
      layer_rule.mode == profile::RenderMode::Stock2D,
      layer_rule.overlay,
      layer_rule.shadow_receiver,
    };
  }
  if(ppu.has_tm) {
    for(int layer = 0; layer < 4; ++layer) {
      const std::size_t idx = static_cast<std::size_t>(layer);
      if((ppu.tm & (1u << layer)) != 0 && !by_layer[idx].has_value()) {
        by_layer[idx] = Plane{layer, 0.0f, 0.0f, true};
      }
    }
  }

  std::vector<Plane> planes;
  for(const auto& p : by_layer) {
    if(p) planes.push_back(*p);
  }
  return planes;
}

auto build_billboards(const FrameState& frame, const profile::SceneRule& rule, const PpuState& ppu)
    -> std::vector<Billboard> {
  std::array<std::uint8_t, 544> oam{};
  std::array<bool, 128> oam_written{};
  bool any_oam = false;
  for(const auto& m : frame.mem_writes) {
    if(m.space != MemorySpace::Oam || m.addr >= oam.size()) continue;
    oam[m.addr] = m.value;
    if(m.addr < 512) {
      oam_written[m.addr >> 2] = true;
      any_oam = true;
    }
  }
  if(!any_oam) return {};

  std::unordered_map<std::string, const profile::SpriteRule*> sha256_rules;
  // Keep short hex tile-ID matching as backward-compatible fallback when tile_hash is not 64 hex chars.
  std::vector<std::pair<std::uint16_t, const profile::SpriteRule*>> tile_id_rules;
  tile_id_rules.reserve(rule.sprites.size());
  bool has_voxel_rule = false;
  for(const auto& sr : rule.sprites) {
    if(sr.mode == profile::RenderMode::Voxel) has_voxel_rule = true;
    if(is_sha256_hex(sr.tile_hash)) {
      sha256_rules.try_emplace(to_lower_ascii(sr.tile_hash), &sr);
    } else if(sr.tile_hash.size() != 64u) {
      if(const auto tile_id = parse_hex_tile_id(sr.tile_hash)) {
        tile_id_rules.emplace_back(*tile_id, &sr);
      }
    }
  }

  std::vector<std::uint8_t> vram;
  std::vector<std::uint8_t> vram_written;
  bool any_vram = false;
  if(!sha256_rules.empty() || has_voxel_rule) {
    vram.assign(kVramBytes, 0u);
    vram_written.assign(kVramBytes, 0u);
    for(const auto& m : frame.mem_writes) {
      if(m.space != MemorySpace::Vram || m.addr >= kVramBytes) continue;
      const std::size_t addr = static_cast<std::size_t>(m.addr);
      vram[addr] = m.value;
      vram_written[addr] = 1u;
      any_vram = true;
    }
  }

  auto find_tile_id_rule = [&](std::uint16_t tile_id) -> const profile::SpriteRule* {
    for(const auto& [id, sr] : tile_id_rules) {
      if(id == tile_id) return sr;
    }
    return nullptr;
  };

  std::vector<Billboard> billboards;
  for(std::size_t i = 0; i < 128; ++i) {
    if(!oam_written[i]) continue;

    const std::uint8_t x_low = oam[4 * i + 0];
    const std::uint8_t y = oam[4 * i + 1];
    const std::uint8_t tile_low = oam[4 * i + 2];
    const std::uint8_t attr = oam[4 * i + 3];

    if(y >= frame.height) continue;

    const std::uint8_t hi = oam[512 + (i >> 2)];
    const int shift = static_cast<int>(i & 3u) * 2;
    const bool x_msb = ((hi >> shift) & 0x01u) != 0;
    const bool large = ((hi >> (shift + 1)) & 0x01u) != 0;

    const auto [sprite_w, sprite_h] = sprite_dimensions(ppu.obsel, large);
    const int x_raw = static_cast<int>(x_low) | (x_msb ? 0x100 : 0);
    const int x = x_msb ? (x_raw - 512) : x_raw;
    if(x + sprite_w <= 0 || x >= static_cast<int>(frame.width)) continue;

    const profile::SpriteRule* sr = nullptr;
    std::array<std::uint8_t, kTile4bppBytes> tile_bytes{};
    bool tile_written = false;
    if(any_vram) {
      const std::uint32_t tile_addr = obj_tile_vram_addr(ppu.obsel, tile_low, attr);
      for(std::uint32_t k = 0; k < kTile4bppBytes; ++k) {
        const std::size_t addr = static_cast<std::size_t>((tile_addr + k) & 0xffffu);
        tile_bytes[k] = vram[addr];
        if(vram_written[addr] != 0u) tile_written = true;
      }
      if(tile_written && !sha256_rules.empty()) {
        const std::string tile_sha = tools::hash_tile_bytes(tile_bytes);
        if(const auto it = sha256_rules.find(tile_sha); it != sha256_rules.end()) {
          sr = it->second;
        }
      }
    }
    if(!sr && !tile_id_rules.empty()) {
      const std::uint16_t tile_id = static_cast<std::uint16_t>(tile_low)
          | static_cast<std::uint16_t>(static_cast<std::uint16_t>(attr & 0x01u) << 8);
      sr = find_tile_id_rule(tile_id);
    }

    Billboard bb;
    bb.oam_index = static_cast<std::uint8_t>(i);
    bb.x = static_cast<float>(x);
    bb.y = static_cast<float>(y);
    bb.width = static_cast<float>(sprite_w);
    bb.height = static_cast<float>(sprite_h);
    if(sr && sr->mode != profile::RenderMode::Stock2D) {
      bb.depth = sr->depth_bias;
      bb.height_scale = sr->height_scale;
      bb.height *= bb.height_scale;
      bb.voxel = (sr->mode == profile::RenderMode::Voxel);
      if(bb.voxel) {
        bb.extrusion_depth = sr->extrusion_depth;
        if(tile_written) {
          bb.mask_width = 8u;
          bb.mask_height = 8u;
          bb.opaque_mask = decode_4bpp_opacity_mask(tile_bytes, attr);
        }
      }
    }
    billboards.push_back(bb);
  }
  return billboards;
}

auto build_tile_overrides(const profile::SceneRule& rule) -> std::vector<TileOverride> {
  std::vector<TileOverride> overrides;
  overrides.reserve(rule.tiles.size());
  for(const auto& tr : rule.tiles) {
    overrides.push_back(TileOverride{
      tr.tile_hash,
      tr.depth_bias,
      tr.extrusion_depth,
      tr.mode == profile::RenderMode::Voxel,
      tr.mode == profile::RenderMode::Stock2D,
    });
  }
  return overrides;
}

}  // namespace

Scene build_scene(const FrameState& frame, const std::optional<profile::Profile>& profile) {
  if(!profile.has_value()) return make_stock_2d_scene(frame);

  const profile::SceneRule* matched = select_scene_rule(frame, *profile);
  if(!matched) return make_stock_2d_scene(frame);

  const PpuState ppu = read_ppu_state(frame);

  Scene scene;
  scene.is_stock_2d = false;
  scene.allow_color_math = matched->allow_color_math;
  scene.width = frame.width;
  scene.height = frame.height;
  scene.active_scene_id = matched->id;
  if(profile->game_id == "chrono-trigger-us") {
    scene.seconds = static_cast<float>(frame.frame_index / 60.0);
    const auto& id = matched->id;
    scene.sunlight = Sunlight::Clear;
    if(id == "crono_room" || id == "crono_house" || id.starts_with("window_")) scene.sunlight = Sunlight::Window;
    else if(id == "leene_square" || id == "leene_bell") scene.sunlight = Sunlight::Daylight;
    else if(id == "truce_world_map" || id.starts_with("map_")) scene.sunlight = Sunlight::Map;
    else if(id.starts_with("open_") || id.starts_with("fair_") || id.starts_with("shore_")) scene.sunlight = Sunlight::Open;
    else if(id.starts_with("forest_")) scene.sunlight = Sunlight::Forest;
    else if(id.starts_with("cavern_") || id.starts_with("flame_")) scene.sunlight = Sunlight::Fire;
    else if(id.starts_with("steel_")) scene.sunlight = Sunlight::Steel;
    else if(id.starts_with("moon_") || id.starts_with("night_fair_")) scene.sunlight = Sunlight::Moon;
    else if(id.starts_with("snow_")) scene.sunlight = Sunlight::Snow;
    else if(id.starts_with("hearth_") || id.starts_with("fortress_") || id.starts_with("sanctum_"))
      scene.sunlight = Sunlight::Hearth;
  }
  scene.camera = Camera{
    matched->camera.fov_deg,
    matched->camera.pitch_deg,
    matched->camera.distance,
    false,
  };
  scene.lighting = Lighting{
    matched->light.ambient,
    Vec3{matched->light.dir_x, matched->light.dir_y, matched->light.dir_z},
    matched->light.bloom,
    matched->light.dof,
  };
  scene.planes = build_planes(*matched, ppu);
  scene.billboards = build_billboards(frame, *matched, ppu);
  scene.tile_overrides = build_tile_overrides(*matched);
  scene.mode7 = build_mode7(*matched, ppu);
  return scene;
}

}  // namespace snes2dhd::scene
