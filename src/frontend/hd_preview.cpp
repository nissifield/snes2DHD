#include <frontend/hd_preview.hpp>

#include <renderer/renderer.hpp>
#include <renderer/voxel_mesh.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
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
  float depth;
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

HdPreview make_hd_preview(const HdFrame& frame, const scene::Scene& scene, float aspect) {
  HdPreview preview;
  if(!frame.valid || frame.width == 0 || frame.height == 0 || scene.is_stock_2d) return preview;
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

  scene::Scene geometry;
  geometry.is_stock_2d = false;
  geometry.width = frame.width;
  geometry.height = frame.height;
  geometry.camera = scene.camera;
  geometry.lighting = scene.lighting;

  std::vector<Surface> surfaces;
  auto add_texture = [&](std::span<const std::uint32_t> pixels, int w, int h) {
    const auto slot = preview.textures.size();
    preview.textures.push_back({pixels, w, h});
    return slot;
  };
  const Bounds full{0, 0, width, height};
  const auto backdrop = add_texture(frame.backdrop, width, height);
  geometry.planes.push_back({-1, 0.75f, 0.0f, true});
  surfaces.push_back({backdrop, 0.75f, 0, 0, full, false, 1.0f, false, false});

  for(int layer = 0; layer < 4; ++layer) {
    if(frame.priorities[layer] == 0 || frame.backgrounds[layer].size() != area) continue;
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
    if(overlay) {
      plane.depth = 0.0f;
      plane.tilt_deg = 0.0f;
    }
    const bool ground = !overlay && layer == 0 && frame.mode7;
    const bool has_map = ground && frame.mode7_map.size() == 1024u * 1024u && scene.mode7.has_value();
    if(ground && plane.tilt_deg == 0.0f) plane.tilt_deg = 60.0f;
    plane.depth = safe_depth(plane.depth + (has_map ? 0.8f : 0.0f));
    geometry.planes.push_back(plane);
    const auto texture = has_map ? add_texture(frame.mode7_map, 1024, 1024)
                                 : add_texture(frame.backgrounds[layer], width, height);
    const auto blend = !overlay && scene.allow_color_math
        ? to_preview_blend(frame.layer_blend[layer]) : renderer::PreviewBlend::Normal;
    surfaces.push_back({texture, plane.depth, frame.priorities[layer], 0, full, has_map, 1.0f,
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
      surfaces.push_back({texture, depth, frame.priorities[4], static_cast<unsigned>(i + 1), b, false,
          height_scale, false, false, sprite_blend, voxel, extrusion_depth});
    }
  }

  const auto batch = renderer::build_render_batch(geometry, aspect);
  preview.view_proj = batch.view_proj;
  preview.lighting = batch.lighting;
  // Planes with greater profile depth go behind nearer planes. PPU priority breaks ties.
  std::vector<std::size_t> order(surfaces.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::stable_sort(order.begin() + 1, order.end(), [&](std::size_t a, std::size_t b) {
    const auto& left = surfaces[a];
    const auto& right = surfaces[b];
    if(left.depth != right.depth) return left.depth > right.depth;
    return left.priority < right.priority;
  });
  preview.draws.reserve(order.size() * 2);
  for(const auto i : order) {
    const auto& surface = surfaces[i];
    const auto& bounds = surface.bounds;
    renderer::PreviewDraw draw{.vertices = {}, .texture = surface.texture, .sprite_tag = surface.tag,
        .overlay = surface.overlay, .shadow_receiver = surface.shadow_receiver, .blend = surface.blend};
    std::copy_n(batch.vertices.begin() + i * 4, 4, draw.vertices.begin());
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
    draw.repeat = surface.ground;
    if(surface.tag != 0) {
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
  }
  return preview;
}

}  // namespace snes2dhd::detail
