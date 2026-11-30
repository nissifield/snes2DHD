// SPDX-License-Identifier: AGPL-3.0-or-later
#include <frontend/hd_preview.hpp>
#include <scene/scene_builder.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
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

}  // namespace

int main() {
  using namespace snes2dhd;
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
