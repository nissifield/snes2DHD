// SPDX-License-Identifier: AGPL-3.0-or-later
#include <frontend/hd_preview.hpp>
#include <scene/scene_builder.hpp>

#include <SDL3/SDL.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#undef None  // Xlib macro conflicts with scene::Sunlight::None.

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

namespace {

constexpr int Size = 256;
constexpr std::uint32_t Backdrop = 0x3060c0;
constexpr std::uint32_t Red = 0xe02040;
constexpr std::uint32_t Green = 0x40df80;
constexpr std::uint32_t Background = 0xa06428;
constexpr std::uint32_t ShadowedBackground = 0x5d3a17;

using Image = std::unique_ptr<XImage, decltype([](XImage* image) { XDestroyImage(image); })>;

auto rgb(XImage* image, int x, int y) -> std::uint32_t {
  const auto pixel = XGetPixel(image, x, y);
  auto channel = [&](unsigned long mask) {
    if(!mask) return 0ul;
    const auto shift = std::countr_zero(mask);
    const auto max = mask >> shift;
    return (((pixel & mask) >> shift) * 255 + max / 2) / max;
  };
  return static_cast<std::uint32_t>(
      (channel(image->red_mask) << 16) | (channel(image->green_mask) << 8) | channel(image->blue_mask));
}

struct Sample {
  const char* label;
  int x, y;
  std::uint32_t color;
  int tolerance = 0;
};

auto check(XImage* image, const Sample& sample) -> bool {
  const auto actual = rgb(image, sample.x, sample.y);
  for(const int shift : {0, 8, 16}) {
    const int got = (actual >> shift) & 255;
    const int wanted = (sample.color >> shift) & 255;
    if(std::abs(got - wanted) <= sample.tolerance) continue;
    std::fprintf(stderr, "%s at (%d, %d): got %06x, expected %06x\n",
                 sample.label, sample.x, sample.y, actual, sample.color);
    return false;
  }
  return true;
}

int run() {
  using namespace snes2dhd;
  if(!SDL_GPUSupportsShaderFormats(SDL_GPU_SHADERFORMAT_SPIRV, "vulkan")) {
    std::printf("GPU shadow receivers skipped, Vulkan unavailable: %s\n", SDL_GetError());
    return 77;
  }

  std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
      SDL_CreateWindow("GPU shadow receivers", Size, Size, 0), SDL_DestroyWindow);
  if(!window) {
    std::fprintf(stderr, "create test window: %s\n", SDL_GetError());
    return 1;
  }
  const auto properties = SDL_GetWindowProperties(window.get());
  auto* display = static_cast<Display*>(SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr));
  const auto drawable = static_cast<Window>(SDL_GetNumberProperty(properties, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
  if(!display || !drawable) {
    std::puts("GPU shadow receivers skipped, X11 drawable unavailable");
    return 77;
  }

  renderer::GpuPresenter presenter;
  if(!presenter.init(window.get())) {
    std::fprintf(stderr, "initialize presenter: %s\n", presenter.last_error().c_str());
    return 1;
  }
  auto present = [&](const detail::HdPreview& frame, bool hd, std::uint32_t marker) -> Image {
    if(!presenter.present(frame.textures, frame.draws, frame.view_proj, frame.lighting, hd, 1.0f)) {
      std::fprintf(stderr, "present test frame: %s\n", presenter.last_error().c_str());
      return {};
    }
    // A changing corner pixel distinguishes a completed present from the previous frame.
    const auto deadline = SDL_GetTicks() + 5000;
    do {
      SDL_PumpEvents();
      XSync(display, False);
      Image image(XGetImage(display, drawable, 0, 0, Size, Size, AllPlanes, ZPixmap));
      if(image && rgb(image.get(), 8, 8) == marker) return image;
      SDL_Delay(10);
    } while(SDL_GetTicks() < deadline);
    std::fprintf(stderr, "X11 readback timed out waiting for frame marker %06x\n", marker);
    return {};
  };

  const std::array<std::uint32_t, 4> stock_pixels{0x112244u, 0x33aa55u, 0xaa6633u, 0xdd7733u};
  constexpr renderer::PreviewDraw stock_quad{{
      renderer::Vertex{-1, -1, 0, 0, 1}, {1, -1, 0, 1, 1}, {1, 1, 0, 1, 0}, {-1, 1, 0, 0, 0}}};
  const detail::HdPreview stock{
      .textures = {{stock_pixels, 2, 2}},
      .draws = {stock_quad},
      .view_proj = {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}},
      .lighting = {},
  };
  const auto stock_before = present(stock, false, stock_pixels[0]);
  if(!stock_before) return 1;

  // At 101/5 scale the grey texel spans 40.4 to 60.6. Only the left and
  // top edges share a sprite tag with their bright neighbours.
  constexpr int extent = 101;
  std::array<std::uint32_t, 25> pattern{};
  pattern[1] = 0x01eeeeee;
  pattern[2] = 0x01808080;
  pattern[12] = 0x01808080;
  pattern[7] = pattern[11] = 0x01eeeeee;
  pattern[13] = pattern[17] = 0x02eeeeee;
  const renderer::PreviewTexture texture{pattern, 5, 5};
  auto sprite = stock_quad;
  sprite.sprite_tag = 1;
  renderer::LightingUniforms sun{.ambient = 0.92f};
  sun.sunlight[2] = static_cast<float>(scene::Sunlight::Daylight);
  renderer::GpuPresenter offscreen;
  std::vector<std::uint8_t> output;
  if(!offscreen.init_offscreen() ||
     !offscreen.render_offscreen({&texture, 1}, {&sprite, 1}, stock.view_proj, sun, true, 1.0f, extent, extent, output)) {
    std::fprintf(stderr, "offscreen upscale: %s\n", offscreen.last_error().c_str());
    return 1;
  }
  auto red = [&](int x, int y) { return output[4 * (extent * y + x)]; };
  const int centre = red(50, 50);
  if(std::abs(centre - 128) > 4 || std::abs(red(42, 42) - centre) > 1 ||
     red(40, 50) < 160 || red(40, 50) > 175 || std::abs(red(60, 60) - centre) > 1) {
    std::fprintf(stderr, "sprite centre, corner, fractional edge, foreign tag: %d %d %d %d\n",
                 centre, red(42, 42), red(40, 50), red(60, 60));
    return 1;
  }

  // Thin stripes should soften above the focus band, even beside a sharp sprite.
  std::array<std::uint32_t, extent> stripes{};
  for(int i = 0; i < extent; ++i) stripes[i] = i % 2 ? 0xffeeeeee : 0xff101010;
  const std::array textures{renderer::PreviewTexture{stripes, extent, 1}, texture};
  sprite.texture = 1;
  const std::array draws{stock_quad, sprite};
  auto contrast = [&](int y) { return std::abs(red(70, y) - red(71, y)); };
  sun.dof = 1.0f; // Identity projection keeps depth at focus and tone mapping active in both frames.
  // Terranigma uses the base lighting path. Both games use the same lens.
  for(const auto mode : {scene::Sunlight::None, scene::Sunlight::Daylight}) {
    sun.sunlight[2] = static_cast<float>(mode);
    sun.tilt_shift = 0.0f;
    auto render = [&] {
      return offscreen.render_offscreen(textures, draws, stock.view_proj, sun, true, 1.0f, extent, extent, output);
    };
    if(!render()) return 1;
    const auto sprite_edge = red(40, 3);
    sun.tilt_shift = 1.0f;
    if(!render()) return 1;
    const int focused = contrast(50), distant = contrast(18), near = contrast(82);
    if(focused < 120 || distant > focused / 2 || near <= distant || red(40, 3) != sprite_edge) {
      std::fprintf(stderr, "lens %d centre/far/near: %d/%d/%d, sprite edge before/after: %d/%d\n",
                   int(mode), focused, distant, near, sprite_edge, red(40, 3));
      return 1;
    }
  }

  // Under perspective, a filtered background must keep the exact coverage
  // of a one-texel hole. Hidden bright RGB must never fill the opening.
  std::array<std::uint32_t, 45> terrain_pixels{};
  terrain_pixels.fill(0xffdadadau);
  terrain_pixels[22] = 0x00ffffffu;
  terrain_pixels[10] = 0xff202020u;
  const renderer::PreviewTexture terrain{terrain_pixels, 5, 9};
  auto perspective = stock.view_proj;
  perspective.m[11] = -1.0f;
  sun.dof = sun.tilt_shift = 0.0f;
  if(!offscreen.render_offscreen({&terrain, 1}, {&stock_quad, 1}, perspective, sun, true, 1.0f,
                                 extent, extent, output)) return 1;
  if(red(50, 45) != 0 || red(50, 55) != 0 || red(50, 44) < 80 || red(50, 56) < 80) {
    std::fprintf(stderr, "terrain filtering changed the coverage of a transparent texel\n");
    return 1;
  }

  const auto default_output = output;
  for(unsigned level : {2u, 4u, 8u, 0u}) {
    if(level > offscreen.max_anisotropy()) continue;
    offscreen.set_anisotropy(level);
    if(!offscreen.render_offscreen({&terrain, 1}, {&stock_quad, 1}, perspective, sun, true, 1.0f,
                                   extent, extent, output)) return 1;
    if((level == 0 && output != default_output) || red(50, 45) || red(50, 55) ||
       red(50, 44) < 80 || red(50, 56) < 80) {
      std::fprintf(stderr, "terrain coverage or default changed at anisotropy %u\n", level);
      return 1;
    }
  }

  // With anisotropy off, an alternating row should lose contrast under
  // compression while a solid stripe of the same colour keeps its centre.
  std::array<std::uint32_t, 9> rows{};
  const renderer::PreviewTexture lines{rows, 1, 9};
  auto sample_row = [&]() -> int {
    if(!offscreen.render_offscreen({&lines, 1}, {&stock_quad, 1}, perspective, sun, true, 1.0f,
                                   extent, extent, output)) return -1;
    return red(50, 50);
  };
  rows.fill(0xffccccccu);
  const int solid = sample_row();
  rows[3] = rows[5] = 0xff222222u;
  const int alternating = sample_row();
  if(alternating < 50 || alternating > solid - 10) {
    std::fprintf(stderr, "adaptive edge contrast, solid %d, alternating %d\n", solid, alternating);
    return 1;
  }

  HdFrame frame;
  frame.valid = true;
  frame.width = frame.height = Size;
  frame.backdrop.resize(Size * Size, 0xff000000u | Backdrop);
  frame.backgrounds[0].resize(Size * Size);
  frame.sprites.resize(Size * Size);
  frame.priorities = {1, 0, 0, 0, 2};
  auto paint = [](auto& pixels, int left, int top, int width, int height, std::uint32_t color) {
    for(int y = top; y < top + height; ++y)
      std::fill_n(pixels.begin() + y * Size + left, width, color);
  };

  // The lower sprite overlaps the upper sprite after its height doubles about the bottom edge.
  paint(frame.sprites, 72, 72, 32, 28, 0x01000000u | Red);
  paint(frame.sprites, 96, 100, 32, 28, 0x02000000u | Green);
  // The paired holes expose the backdrop through both the sprite and its own offset shadow.
  paint(frame.sprites, 91, 79, 3, 3, 0);
  paint(frame.sprites, 98, 79, 3, 3, 0);
  paint(frame.sprites, 91, 87, 3, 3, 0);
  paint(frame.sprites, 98, 87, 3, 3, 0);
  paint(frame.sprites, 99, 91, 3, 3, 0);
  paint(frame.sprites, 99, 106, 3, 6, 0);
  paint(frame.sprites, 106, 106, 3, 6, 0);
  // The middle layer reveals a receiver again after it paints over the first sprite.
  paint(frame.backgrounds[0], 91, 95, 3, 3, 0xffa06428u);
  paint(frame.backgrounds[0], 106, 95, 3, 3, 0xffa06428u);

  FrameState state;
  state.width = state.height = Size;
  state.reg_writes = {{0, 0x01, 0xa0}}; // OBSEL small sprites are 32×32.
  state.mem_writes = {
      {0, MemorySpace::Oam, 0, 72}, {0, MemorySpace::Oam, 1, 72}, {0, MemorySpace::Oam, 2, 1},
      {0, MemorySpace::Oam, 4, 96}, {0, MemorySpace::Oam, 5, 100}, {0, MemorySpace::Oam, 6, 2},
  };
  profile::Profile profile;
  auto& rule = profile.scenes.emplace_back();
  rule.layers = {{0, profile::RenderMode::Flat}};
  rule.sprites = {{"01", profile::RenderMode::Flat}, {"02", profile::RenderMode::Flat, 0.0f, 2.0f}};
  rule.light = {.ambient = 1.0f, .dir_x = 1.0f, .dir_y = 0.0f, .dir_z = 0.0f};

  struct Scenario {
    float direction, red_depth, green_depth;
    std::uint32_t marker;
    bool bg_shadow_receiver;
    std::array<Sample, 5> samples;
  };
  const std::array scenarios{
      Scenario{1.0f, -0.25f, 0.25f, 0x663399u, true, {{
          {"green under red shadow", 107, 76, Green},
          {"backdrop through green hole", 107, 86, Backdrop},
          {"backdrop through red and green holes", 107, 92, Backdrop},
          {"middle layer over green", 107, 96, ShadowedBackground, 1},
          {"red in front of green", 99, 76, Red},
      }}},
      Scenario{-1.0f, 0.625f, -0.125f, 0x336699u, true, {{
          {"red under green shadow", 92, 76, Red},
          {"backdrop through red hole", 92, 80, Backdrop},
          {"backdrop through green and red holes", 92, 88, Backdrop},
          {"middle layer over red", 92, 96, ShadowedBackground, 1},
          {"green in front of red", 99, 76, Green},
      }}},
      Scenario{1.0f, -0.25f, 0.25f, 0x996633u, false, {{
          {"green under red shadow (non-receiver)", 107, 76, Green},
          {"backdrop through green hole (non-receiver)", 107, 86, Backdrop},
          {"backdrop through red and green holes (non-receiver)", 107, 92, Backdrop},
          {"non-receiver middle layer over green", 107, 96, Background},
          {"red in front of green (non-receiver)", 99, 76, Red},
      }}},
  };
  for(const auto& scenario : scenarios) {
    rule.light.dir_x = scenario.direction;
    rule.layers[0].shadow_receiver = scenario.bg_shadow_receiver;
    rule.sprites[0].depth_bias = scenario.red_depth;
    rule.sprites[1].depth_bias = scenario.green_depth;
    paint(frame.backdrop, 4, 4, 8, 8, 0xff000000u | scenario.marker);
    auto scene = scene::build_scene(state, profile);
    scene.camera.orthographic = true;
    const auto hd = detail::make_hd_preview(frame, scene, 1.0f);
    const auto image = present(hd, true, scenario.marker);
    if(!image) return 1;
    for(const auto& sample : scenario.samples)
      if(!check(image.get(), sample)) return 1;
  }

  const auto stock_after = present(stock, false, stock_pixels[0]);
  if(!stock_after) return 1;
  for(int y = 0; y < Size; ++y) {
    for(int x = 0; x < Size; ++x) {
      const auto expected = stock_pixels[(y / (Size / 2)) * 2 + x / (Size / 2)];
      if(!check(stock_before.get(), {"stock before HD", x, y, expected}) ||
         !check(stock_after.get(), {"stock after HD", x, y, expected})) return 1;
    }
  }
  std::puts("GPU shadow receivers: foreground, transparency, depth order, and stock pixels verified");
  return 0;
}

}  // namespace

int main() {
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11");
  if(!SDL_Init(SDL_INIT_VIDEO)) {
    std::printf("GPU shadow receivers skipped, X11 unavailable: %s\n", SDL_GetError());
    return 77;
  }
  const auto result = run();
  SDL_Quit();
  return result;
}
