#include <frontend/hd_preview.hpp>

#include <renderer/renderer.hpp>
#include <renderer/voxel_mesh.hpp>
#include <tools/tile_hash.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <string>
#include <unordered_map>
#include <utility>

namespace snes2dhd::detail {
namespace {

struct Bounds {
  int left = std::numeric_limits<int>::max();
  int top = std::numeric_limits<int>::max();
  int right = 0;
  int bottom = 0;
};

struct Surface {
  std::size_t texture;
  int bg_layer = -1;
  float depth;
  float tilt_deg = 0.0f;
  unsigned priority;
  unsigned tag = 0;
  Bounds bounds;
  bool ground = false;
  float height_scale = 1.0f;
  bool overlay = false;
  bool shadow_receiver = true;
  renderer::PreviewBlend blend = renderer::PreviewBlend::Normal;
  bool voxel = false;
  float extrusion_depth = 0.0f;
};

auto build_bg_extrusion_draw(const HdFrame& frame, int layer, std::size_t texture_slot,
                             float depth, float tilt_deg, float aspect,
                             const std::unordered_map<std::string, const scene::TileOverride*>& tile_rules)
    -> std::optional<renderer::PreviewDraw> {
  if(layer < 0 || layer >= 4 || frame.vram.size() != 32768u || tile_rules.empty()) return std::nullopt;
  const auto& bg = frame.bg_layouts[static_cast<std::size_t>(layer)];
  if(bg.mode > 2u) return std::nullopt;

  const int width = frame.width, height = frame.height;
  const unsigned tile_shift = 3u + bg.tile_size;
  const unsigned hmask = (256u << bg.tile_size << ((bg.screen_size & 1u) ? 1u : 0u)) - 1u;
  const unsigned vmask = (256u << bg.tile_size << ((bg.screen_size & 2u) ? 1u : 0u)) - 1u;
  const unsigned screen_x_step = (bg.screen_size & 1u) ? (32u << 5u) : 0u;
  const unsigned screen_y_step = (bg.screen_size & 2u) ? (32u << (5u + (bg.screen_size & 1u))) : 0u;
  const unsigned color_shift = 3u + bg.mode;
  const unsigned tile_words = 1u << color_shift;
  const unsigned tile_bytes_len = tile_words * 2u;
  const unsigned tile_mask = 0x0fffu >> bg.mode;
  const unsigned tiledata_index = bg.tiledata_address >> color_shift;

  const int ox = static_cast<int>(bg.hoffset & 7u);
  const int oy = static_cast<int>(bg.voffset & 7u);
  const int grid_w = (width + ox + 7) / 8;
  const int grid_h = (height + oy + 7) / 8;
  if(grid_w <= 0 || grid_h <= 0 || grid_w > 64 || grid_h > 64) return std::nullopt;

  std::unordered_map<std::uint16_t, const scene::TileOverride*> tile_cache;
  std::vector<float> heights(static_cast<std::size_t>(grid_w) * grid_h, 0.0f);
  std::array<std::uint8_t, 64> raw_bytes{};
  bool any_extruded = false;

  for(int gy = 0; gy < grid_h; ++gy) {
    const int py0 = std::max(0, gy * 8 - oy);
    const int py1 = std::min(height, (gy + 1) * 8 - oy);
    if(py0 >= py1) continue;
    const unsigned voff = (static_cast<unsigned>(py0) + bg.voffset) & vmask;
    const unsigned tile_y = voff >> tile_shift;
    for(int gx = 0; gx < grid_w; ++gx) {
      const int px0 = std::max(0, gx * 8 - ox);
      const int px1 = std::min(width, (gx + 1) * 8 - ox);
      if(px0 >= px1) continue;
      // Skip fully transparent cells in the captured BG image.
      bool has_opaque = false;
      for(int py = py0; py < py1 && !has_opaque; ++py) {
        for(int px = px0; px < px1; ++px) {
          if((frame.backgrounds[static_cast<std::size_t>(layer)][static_cast<std::size_t>(py) * width + px] >> 24) != 0u) {
            has_opaque = true;
            break;
          }
        }
      }
      if(!has_opaque) continue;

      const unsigned hoff = (static_cast<unsigned>(px0) + bg.hoffset) & hmask;
      const unsigned tile_x = hoff >> tile_shift;
      unsigned map_off = ((tile_y & 0x1fu) << 5u) | (tile_x & 0x1fu);
      if(tile_x & 0x20u) map_off += screen_x_step;
      if(tile_y & 0x20u) map_off += screen_y_step;
      const std::uint16_t entry = frame.vram[(bg.screen_address + map_off) & 0x7fffu];
      unsigned tile_num = entry & 0x03ffu;
      const bool mirror_x = (entry & 0x4000u) != 0u;
      const bool mirror_y = (entry & 0x8000u) != 0u;
      if(bg.tile_size != 0u) {
        if(((hoff & 8u) != 0u) ^ mirror_x) tile_num += 1u;
        if(((voff & 8u) != 0u) ^ mirror_y) tile_num += 16u;
      }
      const std::uint16_t eff_tile = static_cast<std::uint16_t>((tiledata_index + tile_num) & tile_mask);
      const scene::TileOverride* ov = nullptr;
      if(const auto it = tile_cache.find(eff_tile); it != tile_cache.end()) {
        ov = it->second;
      } else {
        const unsigned base_word = (eff_tile << color_shift) & 0x7fffu;
        for(unsigned w = 0; w < tile_words; ++w) {
          const std::uint16_t word = frame.vram[(base_word + w) & 0x7fffu];
          raw_bytes[w * 2u] = static_cast<std::uint8_t>(word & 0xffu);
          raw_bytes[w * 2u + 1u] = static_cast<std::uint8_t>((word >> 8u) & 0xffu);
        }
        const std::string sha = tools::hash_tile_bytes(std::span<const std::uint8_t>(raw_bytes.data(), tile_bytes_len));
        if(const auto rit = tile_rules.find(sha); rit != tile_rules.end() && rit->second->voxel) {
          ov = rit->second;
        }
        tile_cache.emplace(eff_tile, ov);
      }
      if(ov) {
        const float h = (std::isfinite(ov->extrusion_depth) && ov->extrusion_depth > 0.0f)
            ? std::clamp(ov->extrusion_depth, 0.01f, 1.0f) : 0.14f;
        heights[static_cast<std::size_t>(gy) * grid_w + gx] = h;
        any_extruded = true;
      }
    }
  }
  if(!any_extruded) return std::nullopt;

  constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
  const float rad = std::clamp(tilt_deg, -85.0f, 85.0f) * kDegToRad;
  const float c = std::cos(rad), s = std::sin(rad);
  // Extrude cleanly along the tilted floor normal so 3D architecture stays anchored over its base.
  const float ex_y = s;
  const float ex_z = c;
  const float z_center = -depth;

  renderer::PreviewDraw draw{};
  draw.texture = texture_slot;
  draw.shadow_receiver = false;
  draw.depth_tested = true;
  draw.blend = renderer::PreviewBlend::Normal;

  auto pos_at = [&](float px, float py, float h) -> std::array<float, 3> {
    const float wx = ((px / static_cast<float>(width)) * 2.0f - 1.0f) * aspect;
    const float y_plane = 1.0f - (py / static_cast<float>(height)) * 2.0f;
    return {wx, y_plane * c + h * ex_y, z_center - y_plane * s + h * ex_z};
  };
  auto emit_quad = [&](const std::array<float, 3>& p0, const std::array<float, 3>& p1,
                       const std::array<float, 3>& p2, const std::array<float, 3>& p3,
                       float u0, float v0, float u1, float v1,
                       float nx, float ny, float nz) {
    const auto base = static_cast<std::uint32_t>(draw.mesh_vertices.size());
    draw.mesh_vertices.push_back({p0[0], p0[1], p0[2], u0, v1, nx, ny, nz});
    draw.mesh_vertices.push_back({p1[0], p1[1], p1[2], u1, v1, nx, ny, nz});
    draw.mesh_vertices.push_back({p2[0], p2[1], p2[2], u1, v0, nx, ny, nz});
    draw.mesh_vertices.push_back({p3[0], p3[1], p3[2], u0, v0, nx, ny, nz});
    draw.mesh_indices.push_back(base + 0u);
    draw.mesh_indices.push_back(base + 1u);
    draw.mesh_indices.push_back(base + 2u);
    draw.mesh_indices.push_back(base + 0u);
    draw.mesh_indices.push_back(base + 2u);
    draw.mesh_indices.push_back(base + 3u);
  };
  auto h_at = [&](int gx, int gy) -> float {
    if(gx < 0 || gy < 0 || gx >= grid_w || gy >= grid_h) return 0.0f;
    return heights[static_cast<std::size_t>(gy) * grid_w + gx];
  };

  for(int gy = 0; gy < grid_h; ++gy) {
    const int py0 = std::max(0, gy * 8 - oy);
    const int py1 = std::min(height, (gy + 1) * 8 - oy);
    if(py0 >= py1) continue;
    for(int gx = 0; gx < grid_w; ++gx) {
      const float h = h_at(gx, gy);
      if(h <= 0.0f) continue;
      const int px0 = std::max(0, gx * 8 - ox);
      const int px1 = std::min(width, (gx + 1) * 8 - ox);
      if(px0 >= px1) continue;

      const float fx0 = static_cast<float>(px0), fx1 = static_cast<float>(px1);
      const float fy0 = static_cast<float>(py0), fy1 = static_cast<float>(py1);
      const float u0 = fx0 / static_cast<float>(width), u1 = fx1 / static_cast<float>(width);
      const float v0 = fy0 / static_cast<float>(height), v1 = fy1 / static_cast<float>(height);

      const auto t_bl = pos_at(fx0, fy1, h);
      const auto t_br = pos_at(fx1, fy1, h);
      const auto t_tr = pos_at(fx1, fy0, h);
      const auto t_tl = pos_at(fx0, fy0, h);
      // Top/front extruded roof/wall face.
      emit_quad(t_bl, t_br, t_tr, t_tl, u0, v0, u1, v1, 0.0f, s, c);

      // South vertical facade (facing viewer/bottom): sample an interior strip above the 1px
      // border so walls/roofs show real masonry/wood texture instead of stretched dark shadow lines.
      const float hs = h_at(gx, gy + 1);
      if(hs < h) {
        const auto s_bl = pos_at(fx0, fy1, hs);
        const auto s_br = pos_at(fx1, fy1, hs);
        const float vs_top = std::max(v0, v1 - 3.5f / static_cast<float>(height));
        const float vs_bot = std::max(v0, v1 - 1.2f / static_cast<float>(height));
        emit_quad(s_bl, s_br, t_br, t_bl, u0, vs_top, u1, vs_bot, 0.0f, -c, s);
      }
      // North vertical facade (facing top/away).
      const float hn = h_at(gx, gy - 1);
      if(hn < h) {
        const auto n_tl = pos_at(fx0, fy0, hn);
        const auto n_tr = pos_at(fx1, fy0, hn);
        const float vn_top = std::min(v1, v0 + 1.2f / static_cast<float>(height));
        const float vn_bot = std::min(v1, v0 + 3.5f / static_cast<float>(height));
        emit_quad(t_tl, t_tr, n_tr, n_tl, u0, vn_top, u1, vn_bot, 0.0f, c, -s);
      }
      // West vertical side return (-X): sample interior tile strip so adjacent floor pixels never bleed.
      const float hw = h_at(gx - 1, gy);
      if(hw < h) {
        const auto w_tl = pos_at(fx0, fy0, hw);
        const auto w_bl = pos_at(fx0, fy1, hw);
        const float uw0 = std::min(u1, u0 + 1.2f / static_cast<float>(width));
        const float uw1 = std::min(u1, u0 + 3.2f / static_cast<float>(width));
        emit_quad(w_tl, w_bl, t_bl, t_tl, uw0, v0, uw1, v1, -1.0f, 0.0f, 0.0f);
      }
      // East vertical side return (+X): sample interior tile strip so adjacent floor pixels never bleed.
      const float he = h_at(gx + 1, gy);
      if(he < h) {
        const auto e_br = pos_at(fx1, fy1, he);
        const auto e_tr = pos_at(fx1, fy0, he);
        const float ue0 = std::max(u0, u1 - 3.2f / static_cast<float>(width));
        const float ue1 = std::max(u0, u1 - 1.2f / static_cast<float>(width));
        emit_quad(e_br, e_tr, t_tr, t_br, ue0, v0, ue1, v1, 1.0f, 0.0f, 0.0f);
      }
    }
  }
  return draw.mesh_indices.empty() ? std::nullopt : std::optional<renderer::PreviewDraw>(std::move(draw));
}

auto to_preview_blend(HdBlendMode mode) -> renderer::PreviewBlend {
  switch(mode) {
  case HdBlendMode::Add: return renderer::PreviewBlend::Add;
  case HdBlendMode::AddHalf: return renderer::PreviewBlend::AddHalf;
  case HdBlendMode::Sub: return renderer::PreviewBlend::Sub;
  case HdBlendMode::SubHalf: return renderer::PreviewBlend::SubHalf;
  case HdBlendMode::Normal: default: return renderer::PreviewBlend::Normal;
  }
}

auto safe_depth(float value) -> float {
  return std::isfinite(value) ? std::clamp(value, -10000.0f, 10000.0f) : 0.0f;
}

auto zero_neg_zero(float value) -> float {
  return value == 0.0f ? 0.0f : value;
}

}  // namespace

StockView stock_view(const Frame& frame) {
  // ares adds regional borders and two horizontal samples per low-res pixel.
  const bool pal = frame.height == 288 || frame.height == 576;
  if(frame.width == 564 && (pal || frame.height == 242 || frame.height == 484)) {
    const int scale = static_cast<int>(frame.height / (pal ? 288 : 242));
    const int top = (pal ? 20 : 0) + (frame.overscan ? 1 : 9);
    return {pal ? 22 : 26, top * scale, 512, (frame.overscan ? 239 : 224) * scale, 4, 3};
  }
  const int width = static_cast<int>(frame.width), height = static_cast<int>(frame.height);
  return {0, 0, width, height, width, height};
}

renderer::PreviewDraw StockView::quad(const Frame& frame) const {
  const float left = static_cast<float>(x) / frame.width;
  const float right = static_cast<float>(x + width) / frame.width;
  const float top = static_cast<float>(y) / frame.height;
  const float bottom = static_cast<float>(y + height) / frame.height;
  return {{renderer::Vertex{-1, -1, 0, left, bottom}, {1, -1, 0, right, bottom},
           {1, 1, 0, right, top}, {-1, 1, 0, left, top}}};
}

std::uint32_t BackgroundAnimation::Pixel::sample(std::uint32_t color, float distance, std::uint64_t tick,
                                               unsigned period) {
  if(!age || age > period || (tick != seen && tick != seen + 1)) {
    *this = {color, color, tick, distance, distance, period};
  } else if(tick != seen) {
    if(to != color) *this = {to, color, tick, end, distance, 1};
    else {
      seen = tick;
      end = distance;
      age = std::min(period, age + 1);
    }
  }
  if(age == period) return color;
  if((from ^ to) >> 24) {
    const float alpha = std::clamp(0.5f + std::lerp(start, end, float(age) / period), 0.f, 1.f);
    const auto cloth = (from >> 24) ? from : to;
    return (cloth & 0xffffff) | (std::uint32_t(255 * alpha + 0.5f) << 24);
  }
  auto rgb = color & 0xff000000u;
  for(int shift : {0, 8, 16}) {
    const unsigned a = (from >> shift) & 255, b = (to >> shift) & 255;
    rgb |= ((a * (period - age) + b * age + period / 2) / period) << shift;
  }
  return rgb;
}

void BackgroundAnimation::apply(HdPreview& preview, const HdFrame& frame, const scene::Scene& scene, std::uint64_t tick) {
  if(scene.sunlight == scene::Sunlight::None || frame.vram.size() != 32768 ||
      frame.width != 256 || frame.height != 224 || preview.draws.empty()) {
    location.clear();
    return;
  }
  if(location != scene.active_scene_id) {
    history = {};
    location = scene.active_scene_id;
  }
  const bool fair = scene.sunlight == scene::Sunlight::Daylight || location.starts_with("fair_") ||
                    location.starts_with("night_fair_");
  // Hold times measured in emulated frames for each animated tile bank. Never interpolate UI or sprites.
  auto period_for = [&](int layer, unsigned tile) -> unsigned {
    if(layer == 0) {
      if(fair && tile >= 0x360 && tile <= 0x36f) return 8;
      if((location.starts_with("fortress_") || location.starts_with("moon_")) &&
         tile >= 0x3e4 && tile <= 0x3eb) return 12;
      if(location.starts_with("cavern_") && tile >= 0x2e0 && tile <= 0x2eb) return 4;
      if(location.starts_with("flame_") && tile >= 0x2a6 && tile <= 0x2d7) return 4;
      if(location.starts_with("moon_") && (tile == 0x11c || tile == 0x11d)) return 4;
    } else {
      if(location == "leene_square" && ((tile >= 0x20c && tile <= 0x20f) ||
         (tile >= 0x229 && tile <= 0x22b) || (tile >= 0x239 && tile <= 0x23c))) return 8;
      if(location.starts_with("shore_") && tile >= 0x3a0 && tile <= 0x3e0) return 12;
      if(location.starts_with("hearth_") && tile >= 0x164 && tile <= 0x167) return 12;
      if(location.starts_with("moon_") && (tile == 0x201 || tile == 0x202)) return 4;
      if(location.starts_with("moon_") && (tile == 0x267 || tile == 0x268)) return 8;
      if(location.starts_with("forest_") && tile >= 0x123 && tile <= 0x157) return 10;
      if(scene.sunlight == scene::Sunlight::Map && tile < 0xc0) return 10;
    }
    return 0;
  };
  for(int layer : {0, 1}) {
    const auto& bg = frame.bg_layouts[layer];
    const auto& src = frame.backgrounds[layer];
    if(bg.mode != 1 || bg.tile_size != 0 || bg.screen_size != 1 || src.size() != 256 * 224) continue;
    auto texture = std::find_if(preview.textures.begin(), preview.textures.end(),
        [&](const auto& t) { return t.pixels.data() == src.data(); });
    if(texture == preview.textures.end()) continue;
    auto& dst = output[layer];
    dst.clear();
    // Interpolate signed distances so the cloth's edge moves instead of leaving a translucent trail.
    auto edge = [&](int x, int y, bool inside) {
      int nearest = 16;
      for(int j = std::max(0, y - 3); j <= std::min(223, y + 3); ++j) {
        for(int i = std::max(0, x - 3); i <= std::min(255, x + 3); ++i) {
          if(((src[j * 256 + i] >> 24) != 0) != inside)
            nearest = std::min(nearest, (i - x) * (i - x) + (j - y) * (j - y));
        }
      }
      return (inside ? 1.f : -1.f) * (std::sqrt(float(nearest)) - 0.5f);
    };
    // The first captured scanline is PPU line 1. Key history by map cell so it follows scrolling.
    const unsigned scroll_y = bg.voffset + 1u;
    for(int y = -int(scroll_y & 7); y < 224; y += 8) {
      const unsigned row = ((scroll_y + y) & 255) >> 3;
      for(int x = -int(bg.hoffset & 7); x < 256; x += 8) {
        const unsigned col = ((bg.hoffset + x) & 511) >> 3;
        const unsigned cell = (col >> 5) * 1024 + row * 32 + (col & 31);
        const unsigned entry = frame.vram[(bg.screen_address + cell) & 0x7fff];
        const unsigned period = period_for(layer, entry & 0x3ff);
        if(!period) continue;
        if(dst.empty()) dst = src;
        auto& saved = history[layer][cell];
        if(saved.entry != entry) saved = Cell{entry};
        for(int j = std::max(0, y); j < std::min(224, y + 8); ++j) {
          for(int i = std::max(0, x); i < std::min(256, x + 8); ++i) {
            auto& pixel = saved.pixels[(j - y) * 8 + i - x];
            const auto index = j * 256 + i;
            const float distance = fair && layer == 0 ? edge(i, j, src[index] >> 24)
                                                     : (src[index] >> 24 ? 0.5f : -0.5f);
            dst[index] = pixel.sample(src[index], distance, tick, period);
          }
        }
      }
    }
    if(!dst.empty()) texture->pixels = dst;
  }
}

HdPreview make_hd_preview(const HdFrame& frame, const scene::Scene& scene, float aspect, const Frame* stock) {
  HdPreview preview;
  if(!frame.valid || frame.width == 0 || frame.height == 0 || scene.is_stock_2d) return preview;
  // Explicit stock-2D exclusion scenes (all configured layers marked stock_2d, non-overlay)
  // fall back to bit-for-bit stock 2D even on sprite-only screens (e.g. intro logos).
  if(!scene.planes.empty() && std::all_of(scene.planes.begin(), scene.planes.end(),
      [](const scene::Plane& p) { return p.stock_2d && !p.overlay; })) {
    return preview;
  }
  // Mid-frame Mode 7 HDMA ramps/horizon splits fall back to stock 2D unless the profile opts in.
  if(frame.mode7 && frame.mode7_raster_changed
      && (!scene.mode7.has_value() || !scene.mode7->hdma_override)) {
    return preview;
  }
  // Color-math frames fall back to stock 2D unless the active scene opts in.
  if(frame.color_math_used && !scene.allow_color_math) return preview;

  const int width = frame.width, height = frame.height;
  const auto area = static_cast<std::size_t>(width) * height;
  if(frame.backdrop.size() != area) return preview;

  // Battle windows switch to BG1 + BG3 alone with fixed-colour math, even before any text appears.
  if(scene.sunlight != scene::Sunlight::None && width == 256 && height == 224) {
    auto panel_row = [&](int y) { return frame.main_screen[y] == 0x05 && !frame.subscreen_rows[1][y]; };
    for(int y = 0; y < height;) {
      const int top = y++;
      if(!panel_row(top)) continue;
      while(y < height && panel_row(y)) ++y;
      if(top == 0 || y == height || y - top > 64) continue;
      if(!stock || stock->width != 564 || stock->height != 242 || stock->overscan ||
         stock->pixels.size() != 564 * 242) return {};
      const auto view = stock_view(*stock);
      // Keep both horizontal samples and the stock crop for identical rounding at fractional scales.
      preview.battle_ui.resize(stock->pixels.size());
      const auto first = (view.y + top) * stock->width;
      const auto last = (view.y + y) * stock->width;
      for(auto i = first; i < last; ++i) preview.battle_ui[i] = stock->pixels[i] | 0xff000000u;
    }
  }
  const bool battle = !preview.battle_ui.empty();

  // Waterfalls and snow mix three layers at pixel priority, which a single draw order cannot reproduce.
  const bool mixed = (scene.sunlight == scene::Sunlight::Open && frame.layer_blend[2] == HdBlendMode::Add)
                  || (scene.sunlight == scene::Sunlight::Snow && frame.layer_blend[2] == HdBlendMode::AddHalf);
  if(mixed && stock && stock->width == 564 && stock->height == 242 && stock->pixels.size() == 564 * 242 &&
     width == 256 && height == 224 && frame.sprites.size() == area && frame.backgrounds[0].size() == area &&
     frame.backgrounds[1].size() == area && frame.priorities[0] && !frame.mode7) {
    const auto view = stock_view(*stock);
    preview.terrain.resize(area);
    for(int y = 0; y < height; ++y) {
      for(int x = 0; x < width; ++x) {
        const int i = y * width + x;
        // Sprites stand upright on their own quads. Fill their footprints from the unoccluded terrain.
        const auto ground = frame.backgrounds[0][i] ? frame.backgrounds[0][i] : frame.backgrounds[1][i];
        const auto pixel = stock->pixels[(view.y + y) * stock->width + view.x + 2 * x];
        preview.terrain[i] = frame.sprites[i] || frame.subscreen_rows[1][y] ? ground : 0xff000000u | pixel;
      }
    }
  }

  scene::Scene geometry;
  geometry.is_stock_2d = false;
  geometry.width = frame.width;
  geometry.height = frame.height;
  geometry.camera = scene.camera;
  if(battle) geometry.camera.orthographic = true;
  geometry.lighting = scene.lighting;

  std::vector<Surface> surfaces;
  auto add_texture = [&](std::span<const std::uint32_t> pixels, int w, int h) {
    const auto slot = preview.textures.size();
    preview.textures.push_back({pixels, w, h});
    return slot;
  };
  const Bounds full{0, 0, width, height};
  // Most scenes use one solid backdrop. Keep the full image for scanline
  // colour changes and window masks, even if only one pixel differs.
  const auto backdrop_pixels = std::span(frame.backdrop);
  const bool solid = std::all_of(backdrop_pixels.begin(), backdrop_pixels.end(),
      [color = backdrop_pixels.front()](auto p) { return p == color; });
  const auto backdrop = solid ? add_texture(backdrop_pixels.first(1), 1, 1)
                              : add_texture(backdrop_pixels, width, height);
  geometry.planes.push_back({-1, 0.75f, 0.0f, true});
  surfaces.push_back({backdrop, -1, 0.75f, 0.0f, 0, 0, full, false, 1.0f, false, false});

  bool has_tilted_ground = false;
  float ground_tilt_deg = 0.0f;
  float ground_depth = 0.0f;
  for(int layer = 0; layer < 4; ++layer) {
    if(frame.priorities[layer] == 0 || frame.backgrounds[layer].size() != area) continue;
    if(!preview.terrain.empty() && layer == 1) continue;
    const auto rule = std::find_if(scene.planes.begin(), scene.planes.end(),
        [=](const scene::Plane& plane) { return plane.layer == layer; });
    const bool overlay = rule != scene.planes.end() && rule->overlay;
    if(rule != scene.planes.end() && rule->stock_2d && !overlay) {
      // shortcut: shared HD camera/effects require whole-frame stock until per-layer compositing exists.
      if(std::any_of(frame.backgrounds[layer].begin(), frame.backgrounds[layer].end(),
          [](std::uint32_t pixel) { return (pixel >> 24) != 0; })) return {};
      continue;
    }
    auto plane = rule != scene.planes.end() ? *rule : scene::Plane{layer};
    // Chrono Trigger uses the same BG for blended light and sharp dialogue on different scanlines.
    if(overlay && !plane.stock_2d && scene.allow_color_math && frame.height <= frame.subscreen_rows[layer].size()) {
      const auto texture = add_texture(frame.backgrounds[layer], width, height);
      const auto& rows = frame.subscreen_rows[layer];
      for(int top = 0, end; top < height; top = end) {
        bool effect = rows[top];
        end = top + 1;
        while(end < height && rows[end] == effect) ++end;
        unsigned priority = frame.priorities[layer];
        // BG3 can carry sky behind the ground, blended weather, and a dialogue band in one frame.
        if(layer == 2 && scene.sunlight >= scene::Sunlight::Open && !effect) {
          const bool dialogue = end - top == 60 && (top == 18 || top == 141);
          const bool sky = priority == 1 || (top == 0 && end == 131) || (top == 88 && end == height);
          if(sky) priority = 1;
          effect = !dialogue && (sky || frame.layer_blend[layer] != HdBlendMode::Normal ||
                                 (frame.subscreen_rows[0][top] && frame.subscreen_rows[1][top]));
        }
        if(effect && !preview.terrain.empty()) continue;
        const float depth = effect ? safe_depth(plane.depth) : 0.0f;
        const float tilt = effect ? plane.tilt_deg : 0.0f;
        geometry.planes.push_back({layer, depth, tilt});
        surfaces.push_back({texture, layer, depth, tilt, priority, 0,
            {0, top, width, end}, false, 1.0f, !effect, false,
            effect ? to_preview_blend(frame.layer_blend[layer]) : renderer::PreviewBlend::Normal});
      }
      continue;
    }
    if(overlay) {
      plane.depth = 0.0f;
      plane.tilt_deg = 0.0f;
    }
    const bool ground = !overlay && layer == 0 && frame.mode7;
    const bool has_map = ground && frame.mode7_map.size() == 1024u * 1024u && scene.mode7.has_value();
    if(ground && plane.tilt_deg == 0.0f) plane.tilt_deg = 60.0f;
    plane.depth = safe_depth(plane.depth + (has_map ? 0.8f : 0.0f));
    if(!overlay && !has_map && plane.shadow_receiver && std::fabs(plane.tilt_deg) > 0.5f) {
      if(!has_tilted_ground || plane.depth < ground_depth) {
        has_tilted_ground = true;
        ground_tilt_deg = std::clamp(plane.tilt_deg, -85.0f, 85.0f);
        ground_depth = plane.depth;
      }
    }
    geometry.planes.push_back(plane);
    const bool terrain = layer == 0 && !preview.terrain.empty();
    const auto texture = has_map ? add_texture(frame.mode7_map, 1024, 1024)
                                 : add_texture(terrain ? preview.terrain : frame.backgrounds[layer], width, height);
    // A panel's subtractive gradient must never darken BG1 across the entire battlefield.
    const auto blend = !overlay && scene.allow_color_math && !terrain && !(battle && layer == 0)
        ? to_preview_blend(frame.layer_blend[layer]) : renderer::PreviewBlend::Normal;
    surfaces.push_back({texture, layer, plane.depth, plane.tilt_deg, frame.priorities[layer], 0, full, has_map, 1.0f,
        overlay, !overlay && plane.shadow_receiver, blend});
  }

  if(frame.sprites.size() == area && frame.priorities[4] != 0) {
    std::array<Bounds, 128> bounds;
    for(int y = 0; y < height; ++y) {
      for(int x = 0; x < width; ++x) {
        const unsigned tag = frame.sprites[static_cast<std::size_t>(y) * width + x] >> 24;
        if(tag == 0 || tag > bounds.size()) continue;
        auto& b = bounds[tag - 1];
        b.left = std::min(b.left, x);
        b.top = std::min(b.top, y);
        b.right = std::max(b.right, x + 1);
        b.bottom = std::max(b.bottom, y + 1);
      }
    }
    const auto texture = add_texture(frame.sprites, width, height);
    std::array<const scene::Billboard*, 128> rules{};
    for(const auto& sprite : scene.billboards) {
      if(sprite.oam_index < rules.size()) rules[sprite.oam_index] = &sprite;
    }
    const auto sprite_blend = scene.allow_color_math
        ? to_preview_blend(frame.layer_blend[4]) : renderer::PreviewBlend::Normal;
    for(std::size_t i = 0; i < bounds.size(); ++i) {
      const auto& b = bounds[i];
      if(b.left >= b.right || b.top >= b.bottom) continue;
      const auto* rule = rules[i];
      const float depth = rule ? safe_depth(rule->depth) : 0.0f;
      const float height_scale = rule && std::isfinite(rule->height_scale) && rule->height_scale > 0.0f
          ? rule->height_scale : 1.0f;
      const bool voxel = rule && rule->voxel;
      const float extrusion_depth = voxel && std::isfinite(rule->extrusion_depth) && rule->extrusion_depth > 0.0f
          ? std::clamp(rule->extrusion_depth, 1e-4f, 10.0f) : 0.0f;
      geometry.billboards.push_back({static_cast<std::uint8_t>(i), static_cast<float>(b.left),
          static_cast<float>(b.top), depth, static_cast<float>(b.right - b.left),
          static_cast<float>(b.bottom - b.top), false});
      surfaces.push_back({texture, -1, depth, 0.0f, frame.priorities[4], static_cast<unsigned>(i + 1), b, false,
          height_scale, false, false, sprite_blend, voxel, extrusion_depth});
    }
  }

  const auto batch = renderer::build_render_batch(geometry, aspect);
  preview.view_proj = batch.view_proj;
  preview.lighting = batch.lighting;

  // Center tilted diorama framing vertically so top and bottom edges clip symmetrically without void corners.
  if(has_tilted_ground && !geometry.camera.orthographic) {
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float pitch = std::isfinite(scene.camera.pitch_deg) ? std::clamp(scene.camera.pitch_deg, -89.0f, 89.0f) : 0.0f;
    const float delta_deg = ground_tilt_deg - pitch;
    const float dist = std::isfinite(scene.camera.distance) && scene.camera.distance > 0.1f ? scene.camera.distance : 2.0f;
    const float fov = std::isfinite(scene.camera.fov_deg) ? std::clamp(scene.camera.fov_deg, 1.0f, 179.0f) : 45.0f;
    if(std::fabs(delta_deg) > 1.0f) {
      const float delta = delta_deg * kDegToRad;
      const float d_eff = std::max(dist + ground_depth * std::cos(pitch * kDegToRad), 0.5f);
      const float y_shift = std::clamp((std::cos(delta) * std::sin(delta)) / d_eff, -0.35f, 0.35f);
      const float proj_y = 1.0f / std::tan(fov * 0.5f * kDegToRad);
      preview.view_proj.m[13] += proj_y * y_shift;
    }
  }

  // Group tightly touching non-voxel OAM pieces of the same character into unified clusters so
  // multi-OAM characters (head + torso + legs) share one ground-contact plane and one soft shadow,
  // without ever merging two distinct nearby characters when the player walks next to an NPC.
  // Clustering uses unoccluded hardware OAM bounds (when available) so walking behind a well roof,
  // tree canopy, or table never shifts a character's vertical anchor or projects a shadow on the roof.
  std::vector<int> cluster_root(surfaces.size(), -1);
  std::vector<Bounds> cluster_bounds;
  std::vector<int> cluster_vis_bottom;
  std::vector<bool> cluster_shadow_emitted;
  if(has_tilted_ground) {
    struct ClusterNode {
      Bounds box;
      unsigned tag = 0;
      float depth = 0.0f;
      renderer::PreviewBlend blend = renderer::PreviewBlend::Normal;
      int surface_idx = -1;
      int vis_bottom = -1;
    };
    std::vector<ClusterNode> nodes;
    std::array<bool, 128> tag_present{};
    for(std::size_t a = 0; a < surfaces.size(); ++a) {
      if(surfaces[a].tag == 0 || surfaces[a].voxel) continue;
      const unsigned t = surfaces[a].tag;
      tag_present[t - 1u] = true;
      Bounds b = surfaces[a].bounds;
      const auto& ub = frame.sprite_boxes[t - 1u];
      if(ub.left < ub.right && ub.top < ub.bottom) {
        b = {static_cast<int>(ub.left), static_cast<int>(ub.top),
             static_cast<int>(ub.right), static_cast<int>(ub.bottom)};
      }
      nodes.push_back({b, t, surfaces[a].depth, surfaces[a].blend, static_cast<int>(a), surfaces[a].bounds.bottom});
    }
    // Include fully BG-occluded OAM pieces (e.g. boots hidden behind a well roof or table) so the
    // visible upper body stays anchored to its true unoccluded foot plane without shifting.
    const auto sprite_blend_default = scene.allow_color_math
        ? to_preview_blend(frame.layer_blend[4]) : renderer::PreviewBlend::Normal;
    for(std::size_t i = 0; i < frame.sprite_boxes.size(); ++i) {
      if(tag_present[i]) continue;
      const auto& ub = frame.sprite_boxes[i];
      if(ub.left >= ub.right || ub.top >= ub.bottom) continue;
      const Bounds b{static_cast<int>(ub.left), static_cast<int>(ub.top),
                     static_cast<int>(ub.right), static_cast<int>(ub.bottom)};
      nodes.push_back({b, static_cast<unsigned>(i + 1u), 0.0f, sprite_blend_default, -1, -1});
    }

    const std::size_t n = nodes.size();
    std::vector<int> parent(n);
    std::iota(parent.begin(), parent.end(), 0);
    cluster_bounds.resize(n);
    cluster_vis_bottom.assign(n, -1);
    cluster_shadow_emitted.assign(n, false);
    for(std::size_t i = 0; i < n; ++i) {
      cluster_bounds[i] = nodes[i].box;
      cluster_vis_bottom[i] = nodes[i].vis_bottom;
    }
    auto find_root = [&](auto& self, int x) -> int {
      return parent[x] == x ? x : (parent[x] = self(self, parent[x]));
    };
    auto can_merge = [&](const Bounds& a, const Bounds& b) -> bool {
      const bool x_touch = a.left <= b.right && b.left <= a.right;
      const bool y_touch = a.top <= b.bottom && b.top <= a.bottom;
      if(!x_touch || !y_touch) return false;
      const int u_w = std::max(a.right, b.right) - std::min(a.left, b.left);
      const int u_h = std::max(a.bottom, b.bottom) - std::min(a.top, b.top);
      if(u_w > 23 || u_h > 34) return false;
      const int ha = a.bottom - a.top, hb = b.bottom - b.top;
      const int wa = a.right - a.left, wb = b.right - b.left;
      // Never merge two already-complete characters (e.g. a short 16x25 NPC overlapping a 17x31 player).
      if(ha >= 22 && hb >= 22) return false;
      if((ha >= 24 && hb >= 18) || (hb >= 24 && ha >= 18)) {
        if(u_w - std::max(wa, wb) >= 3) return false;
      }
      return true;
    };
    struct MergeCandidate {
      int score;
      std::size_t a;
      std::size_t b;
    };
    std::vector<MergeCandidate> candidates;
    for(std::size_t a = 0; a < n; ++a) {
      const auto& ba = nodes[a].box;
      const int cxa = ba.left + ba.right;
      const int ha = ba.bottom - ba.top;
      for(std::size_t b = a + 1; b < n; ++b) {
        if(nodes[a].depth != nodes[b].depth || nodes[a].blend != nodes[b].blend) continue;
        const auto& bb = nodes[b].box;
        if(!can_merge(ba, bb)) continue;
        const int cxb = bb.left + bb.right;
        const int hb = bb.bottom - bb.top;
        const int u_w = std::max(ba.right, bb.right) - std::min(ba.left, bb.left);
        const int u_h = std::max(ba.bottom, bb.bottom) - std::min(ba.top, bb.top);
        const int tag_gap = std::abs(static_cast<int>(nodes[a].tag) - static_cast<int>(nodes[b].tag));
        // Strongly prefer contiguous OAM slots (same SNES metasprite) and small boot/accent pieces
        // vertically contained inside a character's leg/torso box so nearby characters never steal pieces.
        const bool v_contained = (u_h == std::max(ha, hb)) && (std::min(ha, hb) <= 6);
        const int score = std::min(tag_gap, 16) * 16 + std::abs(cxa - cxb) * 3 + u_w * 2 + u_h - (v_contained ? 80 : 0);
        candidates.push_back({score, a, b});
      }
    }
    std::sort(candidates.begin(), candidates.end(),
        [](const MergeCandidate& lhs, const MergeCandidate& rhs) { return lhs.score < rhs.score; });
    for(const auto& c : candidates) {
      const int ra = find_root(find_root, static_cast<int>(c.a));
      const int rb = find_root(find_root, static_cast<int>(c.b));
      if(ra != rb && can_merge(cluster_bounds[ra], cluster_bounds[rb])) {
        parent[rb] = ra;
        cluster_bounds[ra].left = std::min(cluster_bounds[ra].left, cluster_bounds[rb].left);
        cluster_bounds[ra].top = std::min(cluster_bounds[ra].top, cluster_bounds[rb].top);
        cluster_bounds[ra].right = std::max(cluster_bounds[ra].right, cluster_bounds[rb].right);
        cluster_bounds[ra].bottom = std::max(cluster_bounds[ra].bottom, cluster_bounds[rb].bottom);
        cluster_vis_bottom[ra] = std::max(cluster_vis_bottom[ra], cluster_vis_bottom[rb]);
      }
    }
    for(std::size_t i = 0; i < n; ++i) {
      if(nodes[i].surface_idx >= 0) {
        cluster_root[static_cast<std::size_t>(nodes[i].surface_idx)] = find_root(find_root, static_cast<int>(i));
      }
    }
  }

  // Planes with greater profile depth go behind nearer planes. When a tilted diorama ground is active,
  // sprites always render after ground receivers and sort back-to-front by cluster foot Y.
  auto sort_depth = [&](const Surface& s) -> float {
    if(has_tilted_ground && s.tag != 0 && s.depth >= ground_depth) {
      return ground_depth - 0.01f;
    }
    return s.depth;
  };
  std::vector<std::size_t> order(surfaces.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::stable_sort(order.begin() + 1, order.end(), [&](std::size_t a, std::size_t b) {
    const auto& left = surfaces[a];
    const auto& right = surfaces[b];
    const float ld = sort_depth(left);
    const float rd = sort_depth(right);
    if(ld != rd) return ld > rd;
    if(has_tilted_ground && left.tag != 0 && right.tag != 0) {
      const int lb = cluster_root[a] >= 0 ? cluster_bounds[cluster_root[a]].bottom : left.bounds.bottom;
      const int rb = cluster_root[b] >= 0 ? cluster_bounds[cluster_root[b]].bottom : right.bounds.bottom;
      if(lb != rb) return lb < rb;
    }
    return left.priority < right.priority;
  });

  constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
  const float ground_tilt_rad = ground_tilt_deg * kDegToRad;
  const float gt_cos = std::cos(ground_tilt_rad);
  const float gt_sin = std::sin(ground_tilt_rad);

  auto& camera = preview.view_proj.m;
  if(battle) {
    // Align the playfield with the hardware rows hidden by the opaque windows.
    camera[0] = 1.0f / aspect;
    camera[5] = 1.0f / gt_cos;
  } else if(scene.sunlight == scene::Sunlight::Window) {
    camera[13] -= 0.135f * camera[15];
  } else if(scene.sunlight == scene::Sunlight::Daylight || scene.sunlight >= scene::Sunlight::Open) {
    camera[0] *= 1.075f;
    for(int j : {1, 5, 9, 13}) camera[j] = 1.09f * camera[j] - 0.066f * camera[j + 2];
  } else if(scene.sunlight == scene::Sunlight::Map) {
    camera[0] *= 1.07f;
  }

  const bool cast_shadows = scene.sunlight != scene::Sunlight::None && scene.sunlight != scene::Sunlight::Map;
  auto& sun = preview.lighting.sunlight;
  sun = {0.18f, -0.12f, static_cast<float>(scene.sunlight), scene.seconds};
  if(scene.sunlight == scene::Sunlight::Window) {
    // Find the window on the live light layer, excluding dialogue on the same BG.
    sun[2] = static_cast<float>(scene::Sunlight::Field);
    float sx = 0, sy = 0, weight = 0;
    if(frame.backgrounds[1].size() == area && frame.backgrounds[2].size() == area
        && frame.height <= frame.subscreen_rows[2].size()) {
      for(int y = 0; y < height; ++y) {
        if(!frame.subscreen_rows[2][y]) continue;
        for(int x = 0; x < width; ++x) {
          const int i = y * width + x;
          if((frame.backgrounds[2][i] & 0x00ffffffu) == 0) continue;
          const float w = std::max(0.0f, static_cast<float>((frame.backgrounds[1][i] >> 8) & 255) - 218.0f);
          sx += w * (x + 0.5f);
          sy += w * (y + 0.5f);
          weight += w;
        }
      }
    }
    if(weight > 1000) {
      const float x = (2 * sx / (weight * width) - 1) * aspect;
      const float row = 1 - 2 * sy / (weight * height);
      const float y = row * gt_cos, z = -ground_depth - row * gt_sin;
      const auto& m = preview.view_proj.m;
      const float w = m[7] * y + m[11] * z + m[15];
      if(w > 0.001f) {
        sun[0] = 0.5f + 0.5f * m[0] * x / w;
        sun[1] = 0.5f - 0.5f * (m[5] * y + m[9] * z + m[13]) / w;
        sun[2] = static_cast<float>(scene::Sunlight::Window);
      }
    }
  }

  std::unordered_map<std::string, const scene::TileOverride*> bg_tile_rules;
  for(const auto& ov : scene.tile_overrides) {
    if(ov.voxel && ov.tile_hash.size() == 64u) bg_tile_rules.try_emplace(ov.tile_hash, &ov);
  }

  preview.draws.reserve(order.size() * 2);
  for(const auto i : order) {
    const auto& surface = surfaces[i];
    const auto& bounds = surface.bounds;
    renderer::PreviewDraw draw{.vertices = {}, .texture = surface.texture, .sprite_tag = surface.tag,
        .overlay = surface.overlay, .shadow_receiver = surface.shadow_receiver, .blend = surface.blend};
    std::copy_n(batch.vertices.begin() + i * 4, 4, draw.vertices.begin());
    if(surface.bg_layer >= 0 && (bounds.top != 0 || bounds.bottom != height)) {
      const auto top = draw.vertices[2], bottom = draw.vertices[0];
      for(auto& v : draw.vertices) {
        const float t = static_cast<float>(v.v == 0 ? bounds.top : bounds.bottom) / height;
        v.y = std::lerp(top.y, bottom.y, t);
        v.z = std::lerp(top.z, bottom.z, t);
      }
    }
    const float bottom = draw.vertices.front().y;
    for(auto& v : draw.vertices) {
      // Overlay quads draw in screen-space NDC with identity view_proj; keep [-1, 1] x-bounds unscaled.
      if(!surface.overlay) v.x *= aspect;
      if(surface.height_scale != 1.0f) {
        constexpr double max_world_height = 10000.0;
        const double offset = static_cast<double>(v.y - bottom) * surface.height_scale;
        v.y = bottom + static_cast<float>(std::min(offset, max_world_height));
      }
      v.u = (bounds.left + (bounds.right - bounds.left) * v.u) / width;
      v.v = (bounds.top + (bounds.bottom - bounds.top) * v.v) / height;
      if(surface.ground) {
        const auto& m = *scene.mode7;
        constexpr float scale = 3.0f;
        const float x = (v.u - 0.5f) * width * scale + width * 0.5f;
        const float y = (v.v - 0.5f) * height * scale + height * 0.5f;
        const float mx = (m.m7sel & 1u) ? width - 1 - x : x;
        const float my = (m.m7sel & 2u) ? height - 1 - y : y;
        v.x *= scale;
        v.y *= scale;
        v.z = (v.z + surface.depth) * scale - surface.depth;
        v.u = (m.m7a * (mx + m.scroll_x - m.center_x)
             + m.m7b * (my + m.scroll_y - m.center_y) + m.center_x) / 1024.0f;
        v.v = (m.m7c * (mx + m.scroll_x - m.center_x)
             + m.m7d * (my + m.scroll_y - m.center_y) + m.center_y) / 1024.0f;
      }
    }
    // The lettering occupies 60 scanlines inside a larger BG1 panel at either edge.
    if(surface.overlay && surface.bg_layer == 2 && scene.sunlight != scene::Sunlight::None
        && height == 224 && bounds.bottom - bounds.top == 60 && (bounds.top == 18 || bounds.top == 141)) {
      const auto bg = std::find_if(surfaces.begin(), surfaces.end(),
          [](const Surface& s) { return s.bg_layer == 0; });
      if(bg != surfaces.end()) {
        auto panel = draw;
        panel.texture = bg->texture;
        const auto& m = preview.view_proj.m;
        for(auto& v : panel.vertices) {
          const bool top = v.v < (bounds.top + 1.0f) / height;
          v.v = (top ? bounds.top - 9.0f : bounds.bottom + 11.0f) / height;
          const float row = 1.0f - 2.0f * v.v;
          const float y = row * gt_cos, z = -ground_depth - row * gt_sin;
          const float projected = (m[5]*y + m[9]*z + m[13]) / (m[7]*y + m[11]*z + m[15]);
          v.y = top ? std::max(row, projected + 0.018f) : std::min(v.y - 0.04f, projected - 0.018f);
        }
        preview.draws.push_back(std::move(panel));
      }
    }
    draw.repeat = surface.ground;

    // Plant unified upright character clusters onto the tilted ground plane at their shared boots,
    // and emit one soft grounded elliptical contact shadow per character cluster.
    if(surface.tag != 0 && has_tilted_ground && !surface.voxel) {
      const int root = cluster_root[i] >= 0 ? cluster_root[i] : static_cast<int>(i);
      const Bounds& cb = cluster_root[i] >= 0 ? cluster_bounds[root] : bounds;
      const float cluster_y_bot = 1.0f - (static_cast<float>(cb.bottom) / static_cast<float>(height)) * 2.0f;
      const float piece_y_bot = draw.vertices[0].y;
      const float piece_y_top = draw.vertices[2].y;
      const float y_feet = cluster_y_bot * gt_cos;
      const float z_feet = -ground_depth - cluster_y_bot * gt_sin + 0.012f - surface.depth;

      // Project each piece of the character silhouette from its shared foot anchor.
      if(cast_shadows && cluster_root[i] >= 0 && cluster_vis_bottom[root] >= cb.bottom - 3 && cb.bottom - cb.top >= 12) {
        auto cast = draw;
        cast.shadow = true;
        cast.blend = renderer::PreviewBlend::Normal;
        for(auto& v : cast.vertices) {
          const float rise = v.y - cluster_y_bot;
          const float row = cluster_y_bot - rise * 0.54f;
          v.x += 1.27f * rise * batch.lighting.dir_x;
          v.y = row * gt_cos;
          v.z = -ground_depth - row * gt_sin;
        }
        std::reverse(cast.vertices.begin(), cast.vertices.end());
        preview.draws.push_back(std::move(cast));
      }

      if(cluster_root[i] >= 0 && !cluster_shadow_emitted[root]) {
        cluster_shadow_emitted[root] = true;
        // Only draw a floor contact shadow when the character's feet are actually unoccluded
        // (avoids projecting a fake shadow onto a well roof or tablecloth when standing behind it).
        const bool feet_visible = cluster_vis_bottom[root] >= cb.bottom - 3;
        if(feet_visible) {
        const float cx0 = ((static_cast<float>(cb.left) / static_cast<float>(width)) * 2.0f - 1.0f) * aspect;
        const float cx1 = ((static_cast<float>(cb.right) / static_cast<float>(width)) * 2.0f - 1.0f) * aspect;
        const float cw = cx1 - cx0;
        const float sx0 = cx0 - cw * 0.16f;
        const float sx1 = cx1 + cw * 0.16f;
        const float ch = ((static_cast<float>(cb.bottom - cb.top) / static_cast<float>(height)) * 2.0f);
        const float sh_back = std::clamp(ch * 0.62f, 0.05f, 0.19f);
        const float sh_front = std::clamp(ch * 0.18f, 0.02f, 0.06f);
        const float x_shear = std::clamp(cw * 0.65f, 0.04f, 0.14f) * batch.lighting.dir_x;
        const float yb_plane = cluster_y_bot - sh_front;
        const float yt_plane = cluster_y_bot + sh_back;

        renderer::PreviewDraw shadow{};
        shadow.texture = surface.texture;
        shadow.sprite_tag = surface.tag;
        shadow.shadow = true;
        shadow.shadow_receiver = false;
        shadow.blend = renderer::PreviewBlend::Normal;
        // Normal.z < 0 signals soft procedural elliptical contact shadow using UVs in [0,1].
        shadow.vertices = {{
            {sx0, yb_plane * gt_cos, -ground_depth - yb_plane * gt_sin + 0.002f, 0.0f, 1.0f, 0.0f, 0.0f, -1.0f},
            {sx1, yb_plane * gt_cos, -ground_depth - yb_plane * gt_sin + 0.002f, 1.0f, 1.0f, 0.0f, 0.0f, -1.0f},
            {sx1 + x_shear, yt_plane * gt_cos, -ground_depth - yt_plane * gt_sin + 0.002f, 1.0f, 0.0f, 0.0f, 0.0f, -1.0f},
            {sx0 + x_shear, yt_plane * gt_cos, -ground_depth - yt_plane * gt_sin + 0.002f, 0.0f, 0.0f, 0.0f, 0.0f, -1.0f},
        }};
        preview.draws.push_back(std::move(shadow));
        }
      }

      // Stand all pieces of the character cluster upright in one shared vertical plane, matching
      // the tilted ground's vertical scale (gt_cos) so characters stay proportional to doorways
      // and meet BG occlusion seams (well roofs, tables, canopies) cleanly without vertical gaps.
      // Sprites already carry PPU-exact BG occlusion and sort after ground + BG extrusions,
      // so keeping depth_tested=false prevents 3D doorways/trees from slicing characters or banners.
      const float dy0 = (piece_y_bot - cluster_y_bot) * gt_cos;
      const float dy1 = (piece_y_top - cluster_y_bot) * gt_cos;
      draw.depth_tested = false;
      draw.vertices[0].y = y_feet + dy0;
      draw.vertices[0].z = z_feet;
      draw.vertices[1].y = y_feet + dy0;
      draw.vertices[1].z = z_feet;
      draw.vertices[2].y = y_feet + dy1;
      draw.vertices[2].z = z_feet;
      draw.vertices[3].y = y_feet + dy1;
      draw.vertices[3].z = z_feet;
      for(auto& dv : draw.vertices) {
        dv.nx = 0.0f;
        dv.ny = 0.0f;
        dv.nz = 1.0f;
      }
    } else if(surface.tag != 0) {
      auto shadow = draw;
      shadow.shadow = true;
      shadow.blend = renderer::PreviewBlend::Normal;
      for(auto& v : shadow.vertices) {
        v.x += 0.055f * batch.lighting.dir_x;
        v.y += 0.055f * batch.lighting.dir_y;
      }
      preview.draws.push_back(shadow);
    }
    if(surface.voxel && surface.tag != 0) {
      const int bw = bounds.right - bounds.left;
      const int bh = bounds.bottom - bounds.top;
      if(bw > 0 && bh > 0 && bw <= 64 && bh <= 64) {
        const auto mw = static_cast<std::uint32_t>(bw);
        const auto mh = static_cast<std::uint32_t>(bh);
        std::vector<std::uint8_t> mask(static_cast<std::size_t>(mw) * mh, 0u);
        for(std::uint32_t gy = 0u; gy < mh; ++gy) {
          const int py = bounds.top + static_cast<int>(gy);
          for(std::uint32_t gx = 0u; gx < mw; ++gx) {
            const int px = bounds.left + static_cast<int>(gx);
            if((frame.sprites[static_cast<std::size_t>(py) * width + px] >> 24) == surface.tag) {
              mask[static_cast<std::size_t>(gy) * mw + gx] = 1u;
            }
          }
        }
        const double x0 = draw.vertices[0].x, x1 = draw.vertices[2].x;
        const double y_bottom = draw.vertices[0].y, y_top = draw.vertices[2].y;
        const float z_center = draw.vertices[0].z;
        const float default_thickness = static_cast<float>(std::clamp(std::min(x1 - x0, y_top - y_bottom), 0.002, 2.0));
        const float thickness = surface.extrusion_depth > 0.0f ? surface.extrusion_depth : default_thickness;
        auto mesh = renderer::extrude_voxel_grid(mask, mw, mh, thickness);
        for(auto& v : mesh.vertices) {
          v.x = zero_neg_zero(static_cast<float>(std::lerp(x0, x1, v.x + 0.5)));
          v.y = zero_neg_zero(static_cast<float>(std::lerp(y_bottom, y_top, v.y + 0.5)));
          v.z = zero_neg_zero(z_center + v.z);
          v.u = (bounds.left + (bounds.right - bounds.left) * v.u) / width;
          v.v = (bounds.top + (bounds.bottom - bounds.top) * v.v) / height;
        }
        draw.mesh_vertices = std::move(mesh.vertices);
        draw.mesh_indices = std::move(mesh.indices);
      }
    }
    preview.draws.push_back(std::move(draw));
    if(surface.bg_layer >= 0 && !surface.overlay && !surface.ground && !bg_tile_rules.empty()
        && bounds.top == 0 && bounds.bottom == height) {
      if(auto bg_mesh = build_bg_extrusion_draw(
             frame, surface.bg_layer, surface.texture, surface.depth, surface.tilt_deg, aspect, bg_tile_rules)) {
        preview.draws.push_back(std::move(*bg_mesh));
      }
    }
  }
  if(battle) {
    auto panel = stock_view(*stock).quad(*stock);
    panel.texture = add_texture(preview.battle_ui, stock->width, stock->height);
    panel.overlay = true;
    panel.shadow_receiver = false;
    preview.draws.push_back(std::move(panel));
  }
  return preview;
}

}  // namespace snes2dhd::detail
