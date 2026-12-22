// SPDX-License-Identifier: AGPL-3.0-or-later
#include <frontend/hd_preview.hpp>
#include <scene/scene_builder.hpp>
#include <tools/tile_hash.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <limits>

namespace {

auto sprite_draw(const snes2dhd::detail::HdPreview& preview, unsigned tag, bool shadow = false)
    -> const snes2dhd::renderer::PreviewDraw* {
  const auto draw = std::find_if(preview.draws.begin(), preview.draws.end(),
      [=](const auto& draw) { return draw.sprite_tag == tag && draw.shadow == shadow; });
  return draw == preview.draws.end() ? nullptr : &*draw;
}

auto fail(const char* message) -> int {
  std::fprintf(stderr, "HD preview: %s\n", message);
  return 1;
}

int check_stock_view() {
  using namespace snes2dhd;
  Frame frame;
  frame.width = 564;
  for(unsigned scale : {1u, 2u}) {
    frame.height = 242 * scale;
    for(bool overscan : {false, true}) {
      frame.overscan = overscan;
      const auto view = detail::stock_view(frame);
      if(view.aspect() != detail::DisplayAspect || view.x != 26 || view.width != 512 ||
          view.y != (overscan ? 1 : 9) * scale || view.height != (overscan ? 239 : 224) * scale)
        return fail("NTSC menus and HD gameplay must share the same 4:3 active picture");
    }
    frame.height = 288 * scale;
    for(bool overscan : {false, true}) {
      frame.overscan = overscan;
      const auto view = detail::stock_view(frame);
      const auto quad = view.quad(frame);
      const auto& first = quad.vertices[3];
      const auto& last = quad.vertices[1];
      if(view.aspect() != 4.0f / 3.0f || std::round(first.u * frame.width) != 22 ||
          std::round(last.u * frame.width) != 534 ||
          std::round(first.v * frame.height) != (overscan ? 21 : 29) * scale ||
          std::round(last.v * frame.height) != (overscan ? 260 : 253) * scale)
        return fail("PAL stock framing must retain the complete active picture at 4:3");
    }
  }
  frame.width = 256;
  frame.height = 224;
  const auto view = detail::stock_view(frame);
  if(view.x || view.y || view.width != 256 || view.height != 224 || view.aspect() != 256.0f / 224)
    return fail("unbordered stock frames must retain their full viewport");
  return 0;
}

int check_stock_backgrounds() {
  using namespace snes2dhd;
  constexpr unsigned size = 32;
  FrameState state;
  state.width = state.height = size;
  HdFrame frame;
  frame.valid = true;
  frame.width = frame.height = size;
  frame.backdrop.resize(size * size, 0xff000000u);
  for(unsigned layer = 0; layer < 2; ++layer) {
    frame.backgrounds[layer].resize(size * size, 0xff123456u + layer);
    frame.priorities[layer] = layer + 1;
  }
  profile::Profile profile;
  auto& rule = profile.scenes.emplace_back();
  for(const bool mode7 : {false, true}) {
    state.reg_writes = {{0, 0x05, static_cast<std::uint8_t>(mode7 ? 7 : 0)}, {0, 0x2c, 3}};
    frame.mode7 = mode7;
    frame.mode7_map.resize(mode7 ? 1024u * 1024u : 0, 0xff654321u);
    rule.layers = {{0, profile::RenderMode::Flat, 0.25f, 20.0f},
                   {1, profile::RenderMode::Flat, -0.25f, 0.0f}};
    const auto flat = detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f);
    if(flat.draws.size() != 3 || flat.textures.size() != 3)
      return fail("flat backgrounds must remain supported");
    const auto ground = std::find_if(flat.draws.begin(), flat.draws.end(),
        [](const auto& draw) { return draw.repeat; });
    if(mode7 && (ground == flat.draws.end() ||
        flat.textures[ground->texture].pixels.data() != frame.mode7_map.data() ||
        ground->vertices[0].z == ground->vertices[2].z))
      return fail("flat Mode 7 must retain its projected ground map");
    for(const unsigned stock_layer : {0u, 1u}) {
      rule.layers[stock_layer].mode = profile::RenderMode::Stock2D;
      for(const bool effects : {false, true}) {
        rule.camera = effects ? profile::CameraPreset{70.0f, 45.0f, 5.0f} : profile::CameraPreset{};
        rule.light = effects ? profile::LightPreset{0.3f, -0.4f, 0.2f, 0.7f, 0.6f, 0.5f}
                             : profile::LightPreset{};
        const auto stock_scene = scene::build_scene(state, profile);
        if(stock_scene.is_stock_2d || !stock_scene.planes[stock_layer].stock_2d)
          return fail("profile must produce a stock background in an HD scene");
        const auto stock = detail::make_hd_preview(frame, stock_scene, 1.0f);
        if(!stock.draws.empty() || !stock.textures.empty())
          return fail("visible stock background must select whole-frame stock, including camera/effects");
      }
      rule.layers[stock_layer].mode = profile::RenderMode::Flat;
    }

    rule.layers[1].mode = profile::RenderMode::Stock2D;
    frame.priorities[1] = 0;
    if(detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f).draws.size() != 2)
      return fail("invisible configured-stock background must not disable HD");
    frame.priorities[1] = 2;
    frame.backgrounds[1].pop_back();
    if(detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f).draws.size() != 2)
      return fail("stock background without a valid captured buffer must not disable HD");
    frame.backgrounds[1].push_back(0xff123457u);
    std::fill(frame.backgrounds[1].begin(), frame.backgrounds[1].end(), 0x00123457u);
    if(detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f).draws.size() != 2)
      return fail("transparent stock background must not disable HD");
    std::fill(frame.backgrounds[1].begin(), frame.backgrounds[1].end(), 0xff123457u);

    rule.layers[1].mode = profile::RenderMode::Flat;
    rule.layers[0].mode = profile::RenderMode::Stock2D;
    std::fill(frame.backgrounds[0].begin(), frame.backgrounds[0].end(), 0x00123456u);
    const auto hidden_ground = detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f);
    if(hidden_ground.draws.size() != 2 || std::any_of(hidden_ground.draws.begin(), hidden_ground.draws.end(),
        [](const auto& draw) { return draw.repeat; }))
      return fail("transparent stock ground must not project an opaque Mode 7 map");
    std::fill(frame.backgrounds[0].begin(), frame.backgrounds[0].end(), 0xff123456u);
    rule.layers[0].mode = profile::RenderMode::Flat;

    rule.layers.erase(rule.layers.begin() + 1);
    const auto unmatched = detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f);
    if(!unmatched.draws.empty() || !unmatched.textures.empty())
      return fail("unprofiled visible background marked stock by scene builder must select stock");
  }
  std::puts("hd_preview: stock_background_fallback=ok flat_mode7_projection=ok");
  return 0;
}

int check_overlay_backgrounds() {
  using namespace snes2dhd;
  constexpr unsigned size = 32;
  FrameState state;
  state.width = state.height = size;
  state.reg_writes = {{0, 0x05, 0}, {0, 0x2c, 0x07}};
  HdFrame frame;
  frame.valid = true;
  frame.width = frame.height = size;
  frame.backdrop.resize(size * size, 0xff000000u);
  frame.backgrounds[0].resize(size * size, 0xff224466u);
  frame.backgrounds[2].resize(size * size, 0xffabcdefu);
  frame.priorities[0] = 1;
  frame.priorities[2] = 3;

  profile::Profile profile;
  auto& rule = profile.scenes.emplace_back();
  rule.layers = {
    {0, profile::RenderMode::Flat, 0.5f, 20.0f, false},
    {2, profile::RenderMode::Stock2D, -2.0f, 35.0f, true},
  };
  const auto scene = scene::build_scene(state, profile);
  if(scene.is_stock_2d) return fail("overlay scene must remain HD");
  constexpr float aspect = 4.0f / 3.0f;
  const auto preview = detail::make_hd_preview(frame, scene, aspect);
  if(preview.draws.size() != 3 || preview.textures.size() != 3)
    return fail("overlay BG layer must not trigger whole-frame stock fallback");
  const auto overlay_it = std::find_if(preview.draws.begin(), preview.draws.end(),
      [](const auto& d) { return d.overlay; });
  if(overlay_it == preview.draws.end()) return fail("expected an overlay draw");
  if(overlay_it->shadow || overlay_it->sprite_tag != 0 || overlay_it->repeat)
    return fail("overlay draw must be unshadowed, untagged, and non-repeating");
  if(preview.textures[overlay_it->texture].pixels.data() != frame.backgrounds[2].data())
    return fail("overlay draw must bind the overlay BG texture");
  const std::array<renderer::Vertex, 4> expected{{
    {-1.0f, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f},
    { 1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f},
    { 1.0f,  1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f},
    {-1.0f,  1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f},
  }};
  if(overlay_it->vertices != expected)
    return fail("overlay draw must be a flat, un-tilted, depth-0 screen-space NDC quad");
  if(std::any_of(preview.draws.begin(), preview.draws.end(), [](const auto& d) { return d.shadow; }))
    return fail("overlay BG layer must never emit a shadow draw");

  if(!detail::make_hd_preview(frame, scene::build_scene(state, std::nullopt), aspect).draws.empty())
    return fail("is_stock_2d parity must remain empty preview");

  rule.layers[1].mode = profile::RenderMode::Flat;
  rule.allow_color_math = true;
  frame.color_math_used = true;
  frame.layer_blend[2] = HdBlendMode::Add;
  std::fill_n(frame.subscreen_rows[2].begin(), size / 2, true);
  const auto split = detail::make_hd_preview(frame, scene::build_scene(state, profile), aspect);
  const auto light = std::find_if(split.draws.begin(), split.draws.end(),
      [](const auto& d) { return d.blend == renderer::PreviewBlend::Add; });
  const auto text = std::find_if(split.draws.begin(), split.draws.end(),
      [](const auto& d) { return d.overlay; });
  if(light == split.draws.end() || text == split.draws.end() || light->overlay ||
      light->texture != text->texture || text->blend != renderer::PreviewBlend::Normal ||
      light->vertices[0].v != 0.5f || light->vertices[2].v != 0 ||
      text->vertices[2].v != 0.5f || text->vertices[2].y != 0 || text->vertices[0].y != -1)
    return fail("BG3 light and dialogue must use separate rows of the same texture");
  std::puts("hd_preview: overlay_background=ok");
  return 0;
}

int check_shadow_receivers() {
  using namespace snes2dhd;
  constexpr unsigned size = 32;
  FrameState state;
  state.width = state.height = size;
  state.reg_writes = {{0, 0x05, 0}, {0, 0x2c, 0x07}};
  state.mem_writes = {{0, MemorySpace::Oam, 0, 8}, {0, MemorySpace::Oam, 1, 8}, {0, MemorySpace::Oam, 2, 1}};

  HdFrame frame;
  frame.valid = true;
  frame.width = frame.height = size;
  frame.backdrop.resize(size * size, 0xff102030u);
  frame.backgrounds[0].resize(size * size, 0xff224466u);
  frame.backgrounds[1].resize(size * size, 0xff336633u);
  frame.backgrounds[2].resize(size * size, 0xffabcdefu);
  frame.sprites.resize(size * size);
  for(unsigned y = 8; y < 16; ++y)
    std::fill_n(frame.sprites.begin() + y * size + 8, 8, (1u << 24) | 0x00ff0000u);
  frame.priorities = {1, 2, 3, 0, 4};

  profile::Profile profile;
  auto& rule = profile.scenes.emplace_back();
  rule.layers = {
    {0, profile::RenderMode::Flat, 0.5f, 15.0f, false, true},
    {1, profile::RenderMode::Flat, -0.5f, 0.0f, false, false},
    {2, profile::RenderMode::Stock2D, 0.0f, 0.0f, true, true},
  };
  const auto preview = detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f);
  if(preview.draws.size() != 6) return fail("expected backdrop, 3 BGs, shadow, and sprite draws");

  auto find_by_pixels = [&](const std::vector<std::uint32_t>& buf) -> const renderer::PreviewDraw* {
    const auto it = std::find_if(preview.draws.begin(), preview.draws.end(),
        [&](const auto& d) { return preview.textures[d.texture].pixels.data() == buf.data(); });
    return it == preview.draws.end() ? nullptr : &*it;
  };
  const auto* backdrop = find_by_pixels(frame.backdrop);
  const auto* ground = find_by_pixels(frame.backgrounds[0]);
  const auto* canopy = find_by_pixels(frame.backgrounds[1]);
  const auto* hud = find_by_pixels(frame.backgrounds[2]);
  const auto* sprite = sprite_draw(preview, 1, false);
  const auto* shadow = sprite_draw(preview, 1, true);
  if(!backdrop || !ground || !canopy || !hud || !sprite || !shadow)
    return fail("missing expected draw in shadow receiver check");
  if(backdrop->shadow_receiver) return fail("backdrop must not be a shadow receiver");
  if(!ground->shadow_receiver) return fail("ground BG layer must be a shadow receiver");
  if(canopy->shadow_receiver) return fail("non-receiver BG layer must not be a shadow receiver");
  if(hud->shadow_receiver) return fail("overlay BG layer must not be a shadow receiver");
  if(sprite->shadow_receiver || shadow->shadow_receiver)
    return fail("sprite and shadow draws must not be shadow receivers");

  const auto& flat = preview.textures[backdrop->texture];
  if(flat.width != 1 || flat.height != 1 || flat.pixels.size() != 1 || flat.pixels.front() != frame.backdrop.front())
    return fail("solid backdrop should upload one pixel");
  frame.backdrop.back() ^= 1u;
  const auto masked = detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f);
  const auto& full = masked.textures.at(backdrop->texture);
  if(full.width != size || full.height != size || full.pixels.size() != frame.backdrop.size() ||
      full.pixels.back() != frame.backdrop.back())
    return fail("a single different backdrop pixel must preserve the full texture");

  std::puts("hd_preview: shadow_receivers=ok");
  return 0;
}

int check_mode7_hdma_override() {
  using namespace snes2dhd;
  constexpr unsigned size = 32;
  FrameState state;
  state.width = state.height = size;
  state.reg_writes = {{0, 0x05, 7}, {0, 0x2c, 3}};

  HdFrame frame;
  frame.valid = true;
  frame.mode7 = true;
  frame.mode7_raster_changed = true;
  frame.mode7_start_line = 0;
  frame.width = frame.height = size;
  frame.backdrop.resize(size * size, 0xff204080u);
  frame.backgrounds[0].resize(size * size, 0xff408040u);
  frame.backgrounds[1].resize(size * size, 0xff60a0e0u);
  frame.mode7_map.resize(1024u * 1024u, 0xff654321u);
  frame.priorities = {1, 2, 0, 0, 0};

  profile::Profile profile;
  auto& rule = profile.scenes.emplace_back();
  rule.id = "overworld";
  rule.layers = {
    {0, profile::RenderMode::Flat, 0.25f, 30.0f},
    {1, profile::RenderMode::Flat, 0.5f, 0.0f},
  };

  // Default (mode7_hdma_override == false): HDMA raster change falls back to stock 2D.
  const auto fallback = detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f);
  if(!fallback.draws.empty() || !fallback.textures.empty())
    return fail("mode7_raster_changed without hdma_override must select stock 2D fallback");

  // Opt-in (mode7_hdma_override == true): renders 3D Mode 7 ground plane.
  rule.mode7_hdma_override = true;
  const auto override_preview = detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f);
  const auto ground = std::find_if(override_preview.draws.begin(), override_preview.draws.end(),
      [](const auto& d) { return d.repeat; });
  if(override_preview.draws.size() != 3 || ground == override_preview.draws.end() ||
      override_preview.textures[ground->texture].pixels.data() != frame.mode7_map.data() ||
      ground->vertices[0].z == ground->vertices[2].z)
    return fail("mode7_hdma_override must render projected 3D Mode 7 ground plane");

  // Horizon split (mode7_start_line > 0): preserves backdrop/sky and renders Mode 7 ground when opted in.
  frame.mode7_start_line = 12;
  const auto horizon = detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f);
  if(horizon.draws.size() != 3 || std::none_of(horizon.draws.begin(), horizon.draws.end(),
      [](const auto& d) { return d.repeat; }))
    return fail("horizon split with mode7_hdma_override must render 3D Mode 7 ground plane");

  rule.mode7_hdma_override = false;
  if(!detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f).draws.empty())
    return fail("horizon split without mode7_hdma_override must select stock 2D fallback");

  if(!detail::make_hd_preview(frame, scene::build_scene(state, std::nullopt), 1.0f).draws.empty())
    return fail("stock 2D scene must still return empty preview for Mode 7 HDMA");

  std::puts("hd_preview: mode7_hdma_override=ok");
  return 0;
}

int check_color_math() {
  using namespace snes2dhd;
  constexpr unsigned size = 32;
  FrameState state;
  state.width = state.height = size;
  state.reg_writes = {{0, 0x05, 0}, {0, 0x2c, 0x0f}};
  state.mem_writes = {{0, MemorySpace::Oam, 0, 8}, {0, MemorySpace::Oam, 1, 8}, {0, MemorySpace::Oam, 2, 1}};

  HdFrame frame;
  frame.valid = true;
  frame.color_math_used = true;
  frame.layer_blend = {HdBlendMode::Add, HdBlendMode::AddHalf, HdBlendMode::Sub, HdBlendMode::SubHalf, HdBlendMode::Sub};
  frame.width = frame.height = size;
  frame.backdrop.resize(size * size, 0xff102030u);
  for(unsigned layer = 0; layer < 4; ++layer)
    frame.backgrounds[layer].resize(size * size, 0xff203040u + layer);
  frame.sprites.resize(size * size);
  for(unsigned y = 8; y < 16; ++y)
    std::fill_n(frame.sprites.begin() + y * size + 8, 8, (1u << 24) | 0x00ff0000u);
  frame.priorities = {1, 2, 3, 4, 5};

  profile::Profile profile;
  auto& rule = profile.scenes.emplace_back();
  rule.id = "crysta";
  rule.layers = {
    {0, profile::RenderMode::Flat, 0.5f, 0.0f},
    {1, profile::RenderMode::Flat, 0.25f, 0.0f},
    {2, profile::RenderMode::Stock2D, 0.0f, 0.0f, true},
    {3, profile::RenderMode::Flat, -0.25f, 0.0f},
  };

  // Default (allow_color_math == false): falls back to stock 2D.
  const auto fallback = detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f);
  if(!fallback.draws.empty() || !fallback.textures.empty())
    return fail("color_math_used without allow_color_math must select stock 2D fallback");

  // Opt-in (allow_color_math == true): propagates blend modes to BG/sprite draws; shadows and overlays stay Normal.
  rule.allow_color_math = true;
  const auto preview = detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f);
  if(preview.draws.size() != 7) return fail("expected backdrop, 4 BGs, shadow, and sprite draws");

  auto find_by_pixels = [&](const std::vector<std::uint32_t>& buf) -> const renderer::PreviewDraw* {
    const auto it = std::find_if(preview.draws.begin(), preview.draws.end(),
        [&](const auto& d) { return preview.textures[d.texture].pixels.data() == buf.data(); });
    return it == preview.draws.end() ? nullptr : &*it;
  };
  const auto* backdrop = find_by_pixels(frame.backdrop);
  const auto* bg0 = find_by_pixels(frame.backgrounds[0]);
  const auto* bg1 = find_by_pixels(frame.backgrounds[1]);
  const auto* bg2 = find_by_pixels(frame.backgrounds[2]);
  const auto* bg3 = find_by_pixels(frame.backgrounds[3]);
  const auto* sprite = sprite_draw(preview, 1, false);
  const auto* shadow = sprite_draw(preview, 1, true);
  if(!backdrop || !bg0 || !bg1 || !bg2 || !bg3 || !sprite || !shadow)
    return fail("missing expected draw in color-math check");
  if(backdrop->blend != renderer::PreviewBlend::Normal) return fail("backdrop must use Normal blend");
  if(bg0->blend != renderer::PreviewBlend::Add) return fail("BG1 must propagate Add blend");
  if(bg1->blend != renderer::PreviewBlend::AddHalf) return fail("BG2 must propagate AddHalf blend");
  if(bg2->blend != renderer::PreviewBlend::Normal) return fail("overlay BG3 must stay Normal blend");
  if(bg3->blend != renderer::PreviewBlend::SubHalf) return fail("BG4 must propagate SubHalf blend");
  if(sprite->blend != renderer::PreviewBlend::Sub) return fail("sprite must propagate Sub blend");
  if(shadow->blend != renderer::PreviewBlend::Normal) return fail("sprite shadow must stay Normal blend");

  if(!detail::make_hd_preview(frame, scene::build_scene(state, std::nullopt), 1.0f).draws.empty())
    return fail("stock 2D scene must return empty preview for color-math frame");

  std::puts("hd_preview: color_math=ok");
  return 0;
}

int check_voxel_sprites() {
  using namespace snes2dhd;
  constexpr unsigned size = 32;
  FrameState state;
  state.width = state.height = size;
  state.mem_writes = {{0, MemorySpace::Oam, 0, 8}, {0, MemorySpace::Oam, 1, 8}, {0, MemorySpace::Oam, 2, 1}};
  HdFrame frame;
  frame.valid = true;
  frame.width = frame.height = size;
  frame.backdrop.resize(size * size, 0xff000000u);
  frame.sprites.resize(size * size, 0u);
  frame.priorities[4] = 1;
  // 2x2 L-shape inside [8..10) x [8..10): 3 opaque cells => 14 faces (56 verts, 84 indices).
  const std::uint32_t px = (1u << 24) | 0x00ff8800u;
  frame.sprites[8 * size + 8] = frame.sprites[9 * size + 8] = frame.sprites[9 * size + 9] = px;

  profile::Profile profile;
  profile.scenes.emplace_back().sprites = {{"01", profile::RenderMode::Voxel, 0.5f, 1.0f, 0.24f}};
  const auto preview = detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f);
  const auto* sprite = sprite_draw(preview, 1, false);
  const auto* shadow = sprite_draw(preview, 1, true);
  if(!sprite || !shadow || !shadow->mesh_vertices.empty() || !shadow->mesh_indices.empty())
    return fail("expected voxel sprite and quad shadow draws");
  if(sprite->mesh_vertices.size() != 56u || sprite->mesh_indices.size() != 84u)
    return fail("voxel sprite must emit exact culled mesh for 2x2 L-shape mask");
  for(const auto& v : sprite->mesh_vertices) {
    const float nlen = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
    if(!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) || std::fabs(nlen - 1.0f) > 1e-4f
        || std::fabs(std::fabs(v.z + 0.5f) - 0.12f) > 1e-4f
        || v.u < 8.0f / size || v.u > 10.0f / size || v.v < 8.0f / size || v.v > 10.0f / size)
      return fail("voxel sprite mesh vertices must be finite with unit normals, explicit depth, and bounded UVs");
  }
  for(std::size_t i = 0; i < sprite->mesh_indices.size(); i += 3u) {
    const auto& a = sprite->mesh_vertices[sprite->mesh_indices[i]];
    const auto& b = sprite->mesh_vertices[sprite->mesh_indices[i + 1u]];
    const auto& c = sprite->mesh_vertices[sprite->mesh_indices[i + 2u]];
    const float w = ((b.y - a.y) * (c.z - a.z) - (b.z - a.z) * (c.y - a.y)) * a.nx
        + ((b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z)) * a.ny
        + ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) * a.nz;
    if(!(w > 0.0f)) return fail("voxel sprite mesh must preserve CCW winding");
  }
  if(!detail::make_hd_preview(frame, scene::build_scene(state, std::nullopt), 1.0f).draws.empty())
    return fail("is_stock_2d must emit zero voxel geometry");

  // Non-unit aspect + height_scale + default extrusion_depth (0.0f) map voxel mesh to quad world bounds.
  profile.scenes[0].sprites[0].height_scale = 2.0f;
  profile.scenes[0].sprites[0].extrusion_depth = 0.0f;
  constexpr float wide = 4.0f / 3.0f;
  const auto scaled_p = detail::make_hd_preview(frame, scene::build_scene(state, profile), wide);
  const auto* sv = sprite_draw(scaled_p, 1, false);
  if(!sv || sv->mesh_vertices.size() != 56u) return fail("scaled voxel sprite must emit 56 vertices");
  const float x0 = sv->vertices[0].x, x1 = sv->vertices[2].x, y0 = sv->vertices[0].y, y1 = sv->vertices[2].y;
  const float exp_half_z = 0.5f * std::min(x1 - x0, y1 - y0);
  for(const auto& v : sv->mesh_vertices) {
    if(v.x < x0 - 1e-4f || v.x > x1 + 1e-4f || v.y < y0 - 1e-4f || v.y > y1 + 1e-4f
        || std::fabs(std::fabs(v.z + 0.5f) - exp_half_z) > 1e-4f)
      return fail("scaled voxel mesh must match aspect/height_scale bounds and default extrusion_depth");
  }

  // Sprite bounds > 64x64 must fall back cleanly to a quad without downsampling.
  constexpr unsigned big = 72;
  state.width = state.height = big;
  HdFrame big_frame;
  big_frame.valid = true;
  big_frame.width = big_frame.height = big;
  big_frame.backdrop.resize(big * big, 0xff000000u);
  big_frame.sprites.resize(big * big, 0u);
  big_frame.priorities[4] = 1;
  big_frame.sprites[0] = big_frame.sprites[64] = px;  // width = 65 > 64
  const auto big_p = detail::make_hd_preview(big_frame, scene::build_scene(state, profile), 1.0f);
  const auto* bv = sprite_draw(big_p, 1, false);
  if(!bv || !bv->mesh_vertices.empty() || !bv->mesh_indices.empty())
    return fail("voxel sprite exceeding 64x64 must fall back to quad");

  std::puts("hd_preview: voxel_sprites=ok");
  return 0;
}

int check_bg_tile_extrusion() {
  using namespace snes2dhd;
  constexpr unsigned size = 32;
  FrameState state;
  state.width = state.height = size;
  state.reg_writes = {{0, 0x05, 1}, {0, 0x2c, 1}};
  HdFrame frame;
  frame.valid = true;
  frame.width = frame.height = size;
  frame.backdrop.resize(size * size, 0xff000000u);
  frame.backgrounds[0].resize(size * size, 0xff4488ccu);
  frame.priorities[0] = 2;
  frame.bg_layouts[0] = HdBgLayout{0x0000u, 0x1000u, 0u, 0u, 0u, 0u, 1u};
  frame.vram.assign(32768u, 0u);
  // Put tile 1 at map cell (1, 1) (pixels [8..16) x [8..16)) and populate its 4bpp bytes at word 0x1010.
  frame.vram[32 + 1] = 1u;
  std::array<std::uint8_t, 32> raw{};
  for(unsigned i = 0; i < 16u; ++i) {
    const std::uint16_t word = static_cast<std::uint16_t>(0x1100u + i);
    frame.vram[0x1000u + 16u + i] = word;
    raw[i * 2u] = static_cast<std::uint8_t>(word & 0xffu);
    raw[i * 2u + 1u] = static_cast<std::uint8_t>((word >> 8u) & 0xffu);
  }
  const std::string tile_sha = tools::hash_tile_bytes(raw);

  profile::Profile profile;
  auto& rule = profile.scenes.emplace_back();
  rule.layers = {{0, profile::RenderMode::Flat, 0.04f, 26.0f, false, true}};
  rule.tiles = {{tile_sha, profile::RenderMode::Voxel, 0.0f, 0.12f}};
  const auto preview = detail::make_hd_preview(frame, scene::build_scene(state, profile), 4.0f / 3.0f);
  const auto mesh_it = std::find_if(preview.draws.begin(), preview.draws.end(),
      [](const auto& d) { return !d.mesh_vertices.empty() && d.sprite_tag == 0; });
  if(mesh_it == preview.draws.end()) return fail("expected 3D extruded BG tile mesh draw");
  if(!mesh_it->depth_tested || mesh_it->mesh_vertices.size() != 20u || mesh_it->mesh_indices.size() != 30u)
    return fail("isolated extruded BG tile must emit 5 CCW faces (20 verts, 30 indices) with depth_tested");
  for(std::size_t i = 0; i < mesh_it->mesh_indices.size(); i += 3u) {
    const auto& a = mesh_it->mesh_vertices[mesh_it->mesh_indices[i]];
    const auto& b = mesh_it->mesh_vertices[mesh_it->mesh_indices[i + 1u]];
    const auto& c = mesh_it->mesh_vertices[mesh_it->mesh_indices[i + 2u]];
    const float w = ((b.y - a.y) * (c.z - a.z) - (b.z - a.z) * (c.y - a.y)) * a.nx
        + ((b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z)) * a.ny
        + ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) * a.nz;
    if(!(w > 0.0f)) return fail("extruded BG tile mesh must preserve CCW winding");
  }
  std::puts("hd_preview: bg_tile_extrusion=ok");
  return 0;
}

int check_adjacent_character_clustering() {
  using namespace snes2dhd;
  constexpr unsigned w = 128, h = 128;
  FrameState state;
  state.width = w;
  state.height = h;
  state.reg_writes = {{0, 0x05, 0}, {0, 0x2c, 0x11}};

  HdFrame frame;
  frame.valid = true;
  frame.width = w;
  frame.height = h;
  frame.backdrop.resize(w * h, 0xff000000u);
  frame.backgrounds[0].resize(w * h, 0xff223322u);
  frame.sprites.resize(w * h, 0u);
  frame.priorities = {1, 0, 0, 0, 2};

  auto fill_sprite = [&](unsigned tag, unsigned x0, unsigned y0, unsigned x1, unsigned y1) {
    for(unsigned y = y0; y < y1; ++y)
      for(unsigned x = x0; x < x1; ++x)
        frame.sprites[y * w + x] = (tag << 24) | 0x00ffaa44u;
  };
  // Character A (player): x=[40..56], y=[60..91] (head + legs)
  fill_sprite(1, 40, 60, 56, 76);
  fill_sprite(2, 40, 76, 56, 91);
  // Character B (adjacent NPC touching/overlapping horizontally by 3px at higher foot Y): x=[53..68], y=[52..83]
  fill_sprite(3, 53, 52, 68, 68);
  fill_sprite(4, 53, 68, 68, 83);

  profile::Profile profile;
  auto& rule = profile.scenes.emplace_back();
  rule.layers = {{0, profile::RenderMode::Flat, 0.04f, 26.0f, false, true}};
  const auto preview = detail::make_hd_preview(frame, scene::build_scene(state, profile), 4.0f / 3.0f);

  std::size_t shadow_count = 0;
  for(const auto& d : preview.draws) {
    if(d.shadow) ++shadow_count;
  }
  const auto* a_head = sprite_draw(preview, 1);
  const auto* a_legs = sprite_draw(preview, 2);
  const auto* b_head = sprite_draw(preview, 3);
  const auto* b_legs = sprite_draw(preview, 4);
  if(!a_head || !a_legs || !b_head || !b_legs)
    return fail("expected all four sprite pieces for adjacent characters");
  if(shadow_count != 2u)
    return fail("two adjacent characters must emit exactly 2 contact shadows, not merge into 1");
  auto daylight = scene::build_scene(state, profile);
  daylight.sunlight = scene::Sunlight::Daylight;
  const auto projected = detail::make_hd_preview(frame, daylight, detail::DisplayAspect);
  const auto* cast_head = sprite_draw(projected, 1, true);
  const auto* cast_legs = sprite_draw(projected, 2, true);
  if(!cast_head || !cast_legs || cast_head->vertices[0].y >= cast_head->vertices[2].y ||
      cast_head->vertices[2].y != cast_legs->vertices[0].y ||
      cast_head->vertices[2].z != cast_legs->vertices[0].z)
    return fail("a projected silhouette must stay joined where the head and legs meet");
  if(a_head->vertices[0].z != a_legs->vertices[0].z || b_head->vertices[0].z != b_legs->vertices[0].z)
    return fail("each character's own head and legs must share one vertical depth plane");
  if(a_legs->vertices[0].z == b_legs->vertices[0].z)
    return fail("adjacent characters at different foot Y must not merge onto the same depth plane");

  // Also test player overlapping directly in front of a shorter NPC whose right shoulder is clipped
  // to 2px by the player's head: NPC head, shoulders, and left leg must stay together, not split onto player.
  std::fill(frame.sprites.begin(), frame.sprites.end(), 0u);
  // Player (tags 16..23): x=[60..77], y=[60..91]
  fill_sprite(16, 60, 75, 65, 81);
  fill_sprite(17, 60, 69, 66, 75);
  fill_sprite(18, 61, 60, 76, 71);
  fill_sprite(19, 72, 68, 77, 75);
  fill_sprite(22, 60, 75, 75, 91);
  // Shorter NPC behind player (tags 24, 25, 27, 28): x=[56..70], y=[49..74]
  fill_sprite(24, 58, 49, 70, 59);  // NPC head
  fill_sprite(25, 64, 59, 70, 61);  // NPC right shoulder clipped to 2px by player head!
  fill_sprite(27, 57, 67, 64, 74);  // NPC left leg
  fill_sprite(28, 56, 59, 64, 67);  // NPC left shoulder
  // Re-stamp player head over overlapping pixels just like SNES PPU priority
  fill_sprite(18, 61, 60, 76, 71);

  const auto overlap_preview = detail::make_hd_preview(frame, scene::build_scene(state, profile), 4.0f / 3.0f);
  std::size_t ov_shadows = 0;
  for(const auto& d : overlap_preview.draws) {
    if(d.shadow) ++ov_shadows;
  }
  const auto* p_legs = sprite_draw(overlap_preview, 22);
  const auto* n_head = sprite_draw(overlap_preview, 24);
  const auto* n_rsh = sprite_draw(overlap_preview, 25);
  const auto* n_leg = sprite_draw(overlap_preview, 27);
  if(!p_legs || !n_head || !n_rsh || !n_leg)
    return fail("expected all player and overlapped NPC sprite pieces");
  if(ov_shadows != 2u)
    return fail("overlapped short NPC and player must stay in 2 separate clusters");
  if(n_head->vertices[0].z != n_leg->vertices[0].z || n_rsh->vertices[0].z != n_leg->vertices[0].z)
    return fail("overlapped NPC head and clipped shoulder must stay attached to NPC's own legs");
  if(n_leg->vertices[0].z == p_legs->vertices[0].z)
    return fail("overlapped NPC must not snap onto player's depth plane");

  // Also test BG-occluded boots (e.g. player behind a well roof): sprite_boxes keeps the unoccluded
  // foot plane steady while suppressing the ground shadow so no shadow draws on top of the roof.
  std::fill(frame.sprites.begin(), frame.sprites.end(), 0u);
  frame.sprite_boxes = {};
  fill_sprite(1, 60, 50, 76, 58);  // Only head visible above roof (y=[50..58])
  frame.sprite_boxes[0] = {60, 50, 76, 66};  // Head unoccluded box
  frame.sprite_boxes[1] = {60, 66, 76, 82};  // Boots completely occluded behind roof (not in frame.sprites)
  const auto occluded_preview = detail::make_hd_preview(frame, scene::build_scene(state, profile), 4.0f / 3.0f);
  const auto* occ_head = sprite_draw(occluded_preview, 1);
  if(!occ_head) return fail("expected visible head draw when boots are BG-occluded");
  for(const auto& d : occluded_preview.draws) {
    if(d.shadow) return fail("must not draw contact shadow on roof when boots are BG-occluded");
  }
  std::puts("hd_preview: adjacent_character_clustering=ok");
  return 0;
}

int check_window_light() {
  using namespace snes2dhd;
  HdFrame frame;
  frame.valid = true;
  frame.width = 64;
  frame.height = 224;
  frame.backdrop.resize(64 * 224);
  for(auto& bg : frame.backgrounds) bg.resize(frame.backdrop.size());
  frame.priorities = {1, 2, 3, 0, 0};
  frame.subscreen_rows[2].fill(true);
  std::fill_n(frame.subscreen_rows[2].begin() + 141, 60, false);
  profile::Profile profile;
  profile.game_id = "chrono-trigger-us";
  auto& rule = profile.scenes.emplace_back();
  rule.id = "crono_room";
  rule.allow_color_math = true;
  rule.layers = {{0, profile::RenderMode::Flat, 0.02f, 30},
                 {1, profile::RenderMode::Flat, 0.02f, 30},
                 {2, profile::RenderMode::Flat, 0.02f, 30, true}};
  FrameState state;
  state.width = frame.width;
  state.height = frame.height;
  const auto scene = scene::build_scene(state, profile);
  for(int y : {150, 35}) {
    for(int j = y; j < y + 8; ++j)
      for(int i = 9; i < 17; ++i)
        frame.backgrounds[1][j*64+i] = frame.backgrounds[2][j*64+i] = 0xffffffffu;
    const auto result = detail::make_hd_preview(frame, scene, detail::DisplayAspect);
    const auto& sun = result.lighting.sunlight;
    if(std::count_if(result.draws.begin(), result.draws.end(), [](const auto& d){ return d.overlay; }) != 2)
      return fail("both the dialogue box and its text must bypass post-processing");
    if(y == 150 && sun[2] == static_cast<float>(scene::Sunlight::Window))
      return fail("bright dialogue must not create a window light");
    if(y == 35 && (sun[2] != static_cast<float>(scene::Sunlight::Window) || sun[0] >= 0.5f || sun[1] >= 0.5f))
      return fail("sunlight must originate at the bright upper-left window");
  }
  return 0;
}

int check_background_animation() {
  using namespace snes2dhd;
  scene::Scene scene;
  scene.sunlight = scene::Sunlight::Daylight;
  scene.active_scene_id = "leene_square";
  HdFrame frame;
  frame.width = 256;
  frame.height = 224;
  frame.vram.resize(32768);
  frame.vram[0] = 0x360;
  frame.vram[2048] = 0x20c;
  for(int i : {0, 1}) {
    frame.bg_layouts[i].mode = 1;
    frame.bg_layouts[i].screen_size = 1;
    frame.bg_layouts[i].screen_address = i * 2048;
    frame.backgrounds[i].resize(256 * 224);
  }
  detail::BackgroundAnimation motion;
  auto render = [&](int tick) {
    detail::HdPreview preview;
    preview.draws.emplace_back();
    for(int i : {0, 1}) preview.textures.push_back({frame.backgrounds[i], 256, 224});
    motion.apply(preview, frame, scene, tick);
    return preview;
  };
  auto& flag = frame.backgrounds[0];
  auto& water = frame.backgrounds[1];
  flag[3] = 0xffff0000;
  water[4] = 0xff000000;
  render(0);
  flag[4] = 0xffff0000;
  water[4] = water[16] = 0xffffffff;
  auto first = render(1);
  if(first.textures[1].pixels[4] != 0xff202020 || first.textures[1].pixels[16] != 0xffffffff ||
      water[4] != 0xffffffff || first.textures[0].pixels[4] != 0x20ff0000)
    return fail("smooth only animated tiles and keep source pixels intact");
  if(render(1).textures[1].pixels[4] != 0xff202020)
    return fail("pause must hold the same interpolated frame");
  frame.bg_layouts[1].hoffset = 1;
  water[3] = water[4];
  for(unsigned tick = 2; tick <= 8; ++tick) {
    if((render(tick).textures[1].pixels[3] & 255) != (255 * tick + 4) / 8)
      return fail("water must follow scrolling and reach the source color on frame eight");
  }
  water[3] = 0xff000000;
  if(render(20).textures[1].pixels[3] != water[3]) return fail("discard stale motion after a frame gap");
  scene.active_scene_id = "cavern_040";
  scene.sunlight = scene::Sunlight::Fire;
  frame.vram[0] = 0x2e0;
  flag[3] = 0xff000000;
  render(21);
  flag[3] = 0xffffffff;
  if(render(22).textures[0].pixels[3] != 0xff404040) return fail("cave flames have a four-frame cycle");
  frame.vram[0] = 0x2e1;
  if(render(23).textures[0].pixels[3] != flag[3]) return fail("a replaced tile must start fresh");
  return 0;
}

int check_terranigma_inventory() {
  using namespace snes2dhd;
  const auto path = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path()
      / "profiles/terranigma-eu/profile.json";
  const auto loaded = profile::load_profile_file(path.string());
  if(!loaded.profile) return fail("failed to load Terranigma profile");

  HdFrame frame;
  frame.valid = true;
  frame.width = frame.height = 8;
  frame.backdrop.resize(64, 0xff000000u);
  frame.backgrounds[0].resize(64, 0xff123456u);
  frame.priorities[0] = 1;
  FrameState state;
  state.width = state.height = 8;
  state.reg_writes = {{0, 0x05, 1}, {0, 0x2c, 7}};
  auto uses_stock = [&](std::uint16_t map, bool inventory, std::uint8_t flags = 0) {
    state.mem_writes = {
        {0, MemorySpace::Wram, 0x047e, static_cast<std::uint8_t>(map)},
        {0, MemorySpace::Wram, 0x047f, static_cast<std::uint8_t>(map >> 8)},
        {0, MemorySpace::Wram, 0x06c4, 0x40},
        {0, MemorySpace::Wram, 0x048b, static_cast<std::uint8_t>(flags | (inventory ? 4 : 0))},
        {0, MemorySpace::Wram, 0x049a, inventory},
        {0, MemorySpace::Wram, 0x06be, inventory},
        {0, MemorySpace::Wram, 0x06bf, inventory},
    };
    const auto scene = scene::build_scene(state, loaded.profile);
    return detail::make_hd_preview(frame, scene, detail::DisplayAspect).draws.empty();
  };
  for(const auto map : {0x000a, 0x000c, 0x0021, 0x0142}) {
    if(!uses_stock(map, true) || uses_stock(map, false))
      return fail("Terranigma Select inventory must override the current map and restore HD on exit");
  }
  if(!uses_stock(0x0101, true, 0x80) || uses_stock(0x0101, false, 0x80))
    return fail("Terranigma tower map flag must not interfere with inventory detection");
  for(const auto map : {0x0041, 0x0042, 0x0043, 0x0044}) {
    if(!uses_stock(map, false)) return fail("Terranigma box tutorial must preserve stock inventory layers");
  }
  return 0;
}

int check_chrono_layers() {
  using namespace snes2dhd;
  HdFrame frame;
  frame.width = 256;
  frame.height = 224;
  frame.valid = true;
  frame.backdrop.resize(256 * 224);
  frame.sprites.resize(256 * 224);
  for(auto& bg : frame.backgrounds) bg.resize(256 * 224, 0xff102030);
  frame.priorities = {8, 7, 10, 0, 0};
  profile::Profile profile;
  profile.game_id = "chrono-trigger-us";
  auto& rule = profile.scenes.emplace_back();
  rule.id = "open_08e";
  rule.allow_color_math = true;
  rule.layers = {{0, profile::RenderMode::Flat, 0.02f, 28}, {1, profile::RenderMode::Flat, 0.02f, 28},
                 {2, profile::RenderMode::Flat, 0.02f, 28, true}};
  FrameState state;
  state.width = 256;
  state.height = 224;
  const auto scene = scene::build_scene(state, profile);
  if(scene.sunlight != scene::Sunlight::Open) return fail("outdoor location lighting");
  auto& rows = frame.subscreen_rows[2];
  std::fill(rows.begin() + 131, rows.begin() + 141, true);
  std::fill(rows.begin() + 201, rows.end(), true);
  const auto sky = detail::make_hd_preview(frame, scene, detail::DisplayAspect);
  if(std::count_if(sky.draws.begin(), sky.draws.end(), [](const auto& draw) { return draw.overlay; }) != 2)
    return fail("only the dialogue panel and text belong above the landscape");
  rows.fill(true);
  frame.layer_blend[2] = HdBlendMode::Add;
  frame.sprites[1] = 0x01ff0000;
  Frame stock;
  stock.width = 564;
  stock.height = 242;
  stock.pixels.resize(564 * 242, 0xffaabbcc);
  const auto cliff = detail::make_hd_preview(frame, scene, detail::DisplayAspect, &stock);
  if(cliff.terrain.size() != 256 * 224 || cliff.terrain[0] != 0xffaabbcc || cliff.terrain[1] != 0xff102030)
    return fail("composited waterfall terrain must exclude upright sprites");

  // Simultaneous reward and command panels, including the first four rows of the opening animation.
  frame.layer_blend[2] = HdBlendMode::Normal;
  frame.layer_blend[0] = HdBlendMode::Sub;
  std::fill_n(frame.main_screen.begin() + 8, 24, 0x05);
  std::fill_n(frame.main_screen.begin() + 182, 4, 0x05);
  std::fill_n(rows.begin() + 8, 24, false);
  std::fill_n(rows.begin() + 182, 4, false);
  const auto start = [](int row) { return (9 + row) * 564 + 26; };
  stock.pixels[start(8)] = 0x00123456;
  const auto battle = detail::make_hd_preview(frame, scene, detail::DisplayAspect, &stock);
  if(battle.draws.empty() || !battle.draws.back().overlay ||
     battle.textures[battle.draws.back().texture].pixels.data() != battle.battle_ui.data() ||
     battle.draws.back().vertices != detail::stock_view(stock).quad(stock).vertices ||
     battle.battle_ui.size() != stock.pixels.size() || battle.battle_ui[start(8)] != 0xff123456 ||
     battle.battle_ui[start(32)] || battle.battle_ui[start(182)] != 0xffaabbcc || battle.battle_ui[start(186)])
    return fail("battle windows must use the exact opaque stock rows above the HD scene");
  for(const auto& draw : battle.draws) {
    if(draw.blend == renderer::PreviewBlend::Sub)
      return fail("battle window shading must not subtract from the battlefield");
  }
  if(!detail::make_hd_preview(frame, scene, detail::DisplayAspect).draws.empty())
    return fail("battle windows without a stock frame must fall back safely");
  frame.subscreen_rows[1].fill(true);
  if(!detail::make_hd_preview(frame, scene, detail::DisplayAspect, &stock).battle_ui.empty())
    return fail("ordinary dialogue with subscreen blending must not activate battle framing");
  return 0;
}

}  // namespace

int main() {
  using namespace snes2dhd;
  if(check_stock_view()) return 1;
  if(check_stock_backgrounds()) return 1;
  if(check_overlay_backgrounds()) return 1;
  if(check_shadow_receivers()) return 1;
  if(check_mode7_hdma_override()) return 1;
  if(check_color_math()) return 1;
  if(check_voxel_sprites()) return 1;
  if(check_bg_tile_extrusion()) return 1;
  if(check_adjacent_character_clustering()) return 1;
  if(check_window_light()) return 1;
  if(check_background_animation()) return 1;
  if(check_chrono_layers()) return 1;
  if(check_terranigma_inventory()) return 1;
  constexpr unsigned size = 32;
  FrameState state;
  state.width = state.height = size;
  // Three nominal 8×8 sprites clipped to four visible rows at the bottom of the screen.
  state.mem_writes = {
      {0, MemorySpace::Oam, 0, 4}, {0, MemorySpace::Oam, 1, 28}, {0, MemorySpace::Oam, 2, 1},
      {0, MemorySpace::Oam, 4, 12}, {0, MemorySpace::Oam, 5, 28}, {0, MemorySpace::Oam, 6, 2},
      {0, MemorySpace::Oam, 8, 20}, {0, MemorySpace::Oam, 9, 28}, {0, MemorySpace::Oam, 10, 3},
  };

  HdFrame frame;
  frame.valid = true;
  frame.width = frame.height = size;
  frame.backdrop.resize(size * size, 0xff000000u);
  frame.sprites.resize(size * size);
  frame.priorities[4] = 1;
  for(unsigned tag = 1; tag <= 3; ++tag) {
    for(unsigned y = 28; y < size; ++y) {
      const unsigned x = 4 + 8 * (tag - 1);
      std::fill_n(frame.sprites.begin() + y * size + x, 8, (tag << 24) | 0x00ffffffu);
    }
  }

  if(!detail::make_hd_preview(frame, scene::build_scene(state, std::nullopt), 1.0f).draws.empty())
    return fail("a frame without a profile must use stock rendering");

  profile::Profile profile;
  auto& rules = profile.scenes.emplace_back().sprites;
  rules = {{"01", profile::RenderMode::Flat, 0.25f, 1.0f},
           {"02", profile::RenderMode::Stock2D, 0.5f, 3.0f}};
  const auto baseline = detail::make_hd_preview(frame, scene::build_scene(state, profile), 1.0f);
  rules[0].height_scale = 2.0f;
  auto scene = scene::build_scene(state, profile);
  const auto scaled = detail::make_hd_preview(frame, scene, 1.0f);
  const auto* original = sprite_draw(baseline, 1);
  const auto* sprite = sprite_draw(scaled, 1);
  const auto* shadow = sprite_draw(scaled, 1, true);
  if(!original || !sprite || !shadow) return fail("expected tagged sprite and shadow draws");
  if(scaled.textures[sprite->texture].pixels.data() != frame.sprites.data())
    return fail("scaled sprite lost its captured texture");
  for(std::size_t i = 0; i < sprite->vertices.size(); ++i) {
    const auto& before = original->vertices[i];
    const auto& after = sprite->vertices[i];
    const bool bottom = i < 2;
    if(before.y != (bottom ? -1.0f : -0.75f) ||
        after.x != before.x || after.y != (bottom ? -1.0f : -0.5f) || after.z != -0.25f ||
        after.u != (i == 0 || i == 3 ? 4.0f / size : 12.0f / size) ||
        after.v != (bottom ? 1.0f : 28.0f / size))
      return fail("height rule must stretch the visible rows about the bottom without moving their UVs");
    const auto& shade = shadow->vertices[i];
    if(shadow->texture != sprite->texture || shade.x != after.x + 0.055f * scaled.lighting.dir_x ||
        shade.y != after.y + 0.055f * scaled.lighting.dir_y || shade.z != after.z ||
        shade.u != after.u || shade.v != after.v)
      return fail("shadow must use the scaled sprite geometry and captured UVs");
  }

  for(const unsigned tag : {2u, 3u}) {
    const auto* fallback = sprite_draw(scaled, tag);
    if(!fallback) return fail("expected stock and unmatched sprite draws");
    for(const auto& vertex : fallback->vertices) {
      if(vertex.y != (vertex.v == 1.0f ? -1.0f : -0.75f) || vertex.z != 0.0f)
        return fail("stock and unmatched sprites must keep their original height and depth");
    }
  }

  auto& height_scale = scene.billboards.front().height_scale;
  for(const float invalid : {std::numeric_limits<float>::quiet_NaN(),
                             std::numeric_limits<float>::infinity(), -1.0f, 0.0f}) {
    height_scale = invalid;
    const auto preview = detail::make_hd_preview(frame, scene, 1.0f);
    const auto* fallback = sprite_draw(preview, 1);
    if(!fallback || fallback->vertices != original->vertices)
      return fail("invalid height scale must use unit scale");
  }

  height_scale = std::numeric_limits<float>::max();
  const auto extreme = detail::make_hd_preview(frame, scene, 1.0f);
  const auto* tall = sprite_draw(extreme, 1);
  if(!tall) return fail("expected a tagged sprite with an extreme height scale");
  for(const auto& vertex : tall->vertices) {
    if(!std::isfinite(vertex.y) || (vertex.v == 1.0f ? vertex.y != -1.0f : vertex.y <= -0.5f))
      return fail("extreme height scale must keep sprite geometry finite and its bottom fixed");
  }

  std::puts("hd_preview: sprite_height_scale=ok");
  return 0;
}
