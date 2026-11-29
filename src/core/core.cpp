#include "core.hpp"
#include "core/bsnes_hd_line.hpp"
#include "core/bsnes_hd_mode7.hpp"
#include "core/bsnes_hd_window.hpp"

#include <core/tap_adapter.hpp>

#include <ares/ares.hpp>
#include <sfc/sfc.hpp>

// ares.cpp.in includes these framework sources itself, after ares.hpp.
#include <ares/debug/debug.cpp>
#include <ares/node/node.cpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

// ares expects the frontend to provide these globals; its own ares.cpp.in also
// pulls in generated resources and the gdb server, which the headless build
// does not need.
namespace ares {

Platform* platform = nullptr;
atomic<bool> _runAhead = false;

const string Name = "snes2dhd";
const string Version = "0.0.0";
const string Copyright = "";
const string License = "ISC";
const string LicenseURI = "https://opensource.org/licenses/ISC";
const string Website = "snes2dhd";
const string WebsiteURI = "";
const u32 SerializerSignature = 0x31545342;  // "BST1" (little-endian)

}

namespace snes2dhd {
namespace {

// ares generates this with sourcery from resource.bml. Only the optional
// Justifier/Super Scope crosshairs are used, so empty images are enough.
struct HeadlessPlatform : ares::Platform {
  std::mutex mutex;
  std::condition_variable frame_condition;
  Frame frame;
  bool frame_ready = false;
  std::vector<std::int16_t> audio_samples;
  Region detected_region = Region::NTSC;
  Mapping detected_mapping = Mapping::LoROM;
  std::shared_ptr<nall::vfs::directory> system_pak;
  std::shared_ptr<nall::vfs::directory> cartridge_pak;
  // Controller 1 buttons in ares Gamepad shift order. The mask is only touched
  // from the thread that calls load/set_buttons/run_frame/unload.
  std::array<ares::Node::Input::Button, 12> buttons;
  std::uint16_t button_mask = 0;
  std::size_t expected_state_size = 0;
  TapAdapter tap;
  std::uint64_t frame_index = 0;

  struct HdAuxLine {
    struct Pixel15 { std::uint8_t source = HdSource::COL, priority = 0; std::uint16_t color = 0; };
    bool is_mode7_hd = false, defer_hd = false, extbg = false, hires = false;
    std::uint8_t brightness = 0;
    std::array<std::uint16_t, kMode7CgramWords> cgram{};
    std::array<bool, kMode7ScreenWidth> bg1_win_above{}, bg1_win_below{}, bg2_win_above{}, bg2_win_below{};
    std::array<bool, kMode7ScreenWidth> col_win_above{}, col_win_below{};
    std::array<Pixel15, kMode7ScreenWidth> above{}, below{};
  };

  struct HdState {
    HdMode7Settings frame_settings{};
    std::uint32_t frame_visible_lines = 224, frame_width = 0, frame_height = 0, line_start = 0, line_count = 0;
    bool frame_prepared = false;
    std::vector<std::uint32_t> luma, hd_pixels;
    std::vector<HdPixel> hd_above, hd_below;
    std::vector<HdMode7LineState> lines;
    std::vector<HdLineGradientState> grad;
    std::vector<HdWindowLineState> win;
    std::unique_ptr<bool[]> hd_win_above, hd_win_below;
    std::size_t hd_win_cap = 0;
    std::vector<HdAuxLine> aux;
    std::vector<std::uint16_t> vram_buf;
    HdMode7LineGroups groups{};
  } hd;

  auto pak(ares::Node::Object node) -> std::shared_ptr<nall::vfs::directory> override {
    return node->name() == "Super Famicom" ? system_pak : cartridge_pak;
  }

  auto video(ares::Node::Video::Screen, const u32* data, u32 pitch, u32 width, u32 height) -> void override {
    std::lock_guard lock(mutex);
    frame.width = width;
    frame.height = height;
    frame.pixels.resize((size_t)width * height);
    // pitch is in bytes and may include row padding; Frame has none.
    for(u32 y : range(height)) {
      auto row = (const std::uint32_t*)((const std::uint8_t*)data + (size_t)y * pitch);
      std::copy(row, row + width, frame.pixels.begin() + (size_t)y * width);
    }
    frame_ready = true;
    frame_condition.notify_one();
  }

  auto audio(ares::Node::Audio::Stream stream) -> void override {
    if(stream->channels() == 2) {
      std::array<f64, 2> samples{};
      while(stream->pending()) {
        stream->read(samples.data());
        for(f64 sample : samples) {
          const double scaled = std::clamp(sample * 32768.0, -32768.0, 32767.0);
          audio_samples.push_back((std::int16_t)std::lrint(scaled));
        }
      }
      return;
    }
    std::vector<f64> discard(stream->channels());
    while(stream->pending()) stream->read(discard.data());
  }

  auto input(ares::Node::Input::Input input) -> void override {
    auto button = std::dynamic_pointer_cast<ares::Core::Input::Button>(input);
    if(!button) return;
    // Drive only the nodes this platform owns; Reset and foreign devices stay false.
    for(std::size_t bit = 0; bit < buttons.size(); bit++) {
      if(buttons[bit].get() != button.get()) continue;
      button->setValue(button_mask & (1u << bit));
      return;
    }
    button->setValue(false);
  }
};

std::unique_ptr<HeadlessPlatform> instance;
ares::Node::System root;
HdMode7Settings hd_mode7_settings{};

using AresPPU = ares::SuperFamicom::PPUPerformance;

auto ensure_luma_table(HeadlessPlatform::HdState& hd, AresPPU& ppu) -> void {
  if(!hd.luma.empty()) return;
  hd.luma.resize(16u * kMode7LumaTableSize);
  for(std::uint32_t l = 0; l < 16u; ++l) {
    const std::size_t base = static_cast<std::size_t>(l) * kMode7LumaTableSize;
    for(std::uint32_t c = 0; c < static_cast<std::uint32_t>(kMode7LumaTableSize); ++c) {
      const std::uint64_t col = ppu.color((l << 15) | c);
      hd.luma[base + c] = static_cast<std::uint32_t>((((col >> 40) & 0xffu) << 16) |
                                                     (((col >> 24) & 0xffu) << 8) | ((col >> 8) & 0xffu));
    }
  }
}

template<typename Win, typename Arg>
auto capture_window(AresPPU& ppu, Win& win, Arg arg, std::array<bool, kMode7ScreenWidth>& out) -> void {
  bool tmp[448]{};
  ppu.window.render(win, arg, tmp);
  std::copy(tmp, tmp + kMode7ScreenWidth, out.begin());
}

auto hd_active(void*) -> bool { return hd_mode7_settings.scale >= 1u; }

auto hd_begin_frame(void* ctx, const AresPPU& ppu) -> void {
  auto& hd = static_cast<HeadlessPlatform*>(ctx)->hd;
  hd.frame_settings = hd_mode7_settings;
  if(hd.frame_settings.scale == 0u) hd.frame_settings.scale = 1u;
  hd.frame_visible_lines = ppu.state.overscan ? 240u : 224u;
  hd.frame_width = static_cast<std::uint32_t>(kMode7ScreenWidth) * hd.frame_settings.scale;
  hd.frame_height = hd.frame_visible_lines * hd.frame_settings.scale;
  hd.hd_pixels.assign(static_cast<std::size_t>(hd.frame_width) * hd.frame_height, 0xFF000000u);
  hd.lines.assign(static_cast<std::size_t>(kMode7ScanlineCount), HdMode7LineState{});
  // Uncaptured/blanked scanlines (including y == 0) act as hard boundaries for gradient and window smoothing.
  HdLineGradientState disabled_grad{};
  disabled_grad.display_disable = true;
  hd.grad.assign(static_cast<std::size_t>(kMode7ScanlineCount), disabled_grad);
  HdWindowLineState disabled_win{};
  disabled_win.display_disable = true;
  hd.win.assign(static_cast<std::size_t>(kMode7ScanlineCount), disabled_win);
  hd.aux.assign(static_cast<std::size_t>(kMode7ScanlineCount), HeadlessPlatform::HdAuxLine{});
  for(std::uint32_t i = 0; i < static_cast<std::uint32_t>(kMode7ScanlineCount); ++i) hd.lines[i].y = i;
  hd.line_start = hd.line_count = 0;
  hd.frame_prepared = true;
}

auto hd_flush(void* ctx, const AresPPU& ppu) -> void {
  auto& hd = static_cast<HeadlessPlatform*>(ctx)->hd;
  if(hd.line_count == 0u) return;
  const std::uint32_t line_end = hd.line_start + hd.line_count;
  bool has_deferred = false, has_mode7 = false;
  for(std::uint32_t y = hd.line_start; y < line_end; ++y) {
    has_deferred = has_deferred || hd.aux[y].defer_hd;
    has_mode7 = has_mode7 || hd.aux[y].is_mode7_hd;
  }
  if(!has_deferred) { hd.line_start = hd.line_count = 0; return; }

  // Exact slices [0, line_end) prevent multi-line smoothing and Mode 7 lerp from reading past captured scanlines.
  const std::span<const HdMode7LineState> line_span(hd.lines.data(), line_end);
  const std::span<const HdLineGradientState> grad_span(hd.grad.data(), line_end);
  const std::span<const HdWindowLineState> win_span(hd.win.data(), line_end);
  const std::uint32_t scale = hd.frame_settings.scale;
  const std::size_t hd_line_pixels = static_cast<std::size_t>(kMode7ScreenWidth) * scale * scale;
  if(has_mode7) {
    cache_mode7_hd(line_span, hd.line_start, hd.line_count, hd.frame_settings, hd.groups);
    if(hd.vram_buf.size() != kMode7VramWords) hd.vram_buf.resize(kMode7VramWords);
    for(std::size_t i = 0; i < kMode7VramWords; ++i) hd.vram_buf[i] = static_cast<std::uint16_t>(ppu.vram.data[i]);
    hd.hd_above.resize(hd_line_pixels);
    hd.hd_below.resize(hd_line_pixels);
  }
  if(hd.frame_settings.wind_rad > 0u && hd.hd_win_cap < hd_line_pixels) {
    hd.hd_win_above = std::make_unique<bool[]>(hd_line_pixels);
    hd.hd_win_below = std::make_unique<bool[]>(hd_line_pixels);
    hd.hd_win_cap = hd_line_pixels;
  }

  for(std::uint32_t y = hd.line_start; y < line_end; ++y) {
    const auto& aux = hd.aux[y];
    if(!aux.defer_hd || y == 0u || y - 1u >= hd.frame_visible_lines) continue;
    const auto luma_row = std::span<const std::uint32_t>(
        hd.luma.data() + static_cast<std::size_t>(aux.brightness) * kMode7LumaTableSize, kMode7LumaTableSize);
    const std::uint32_t above_bg = luma_row[aux.cgram[0] & 0x7fffu];
    std::array<std::uint32_t, kMode7MaxScale> bg_fixed{};
    for(std::uint32_t y_sub = 0; y_sub < scale; ++y_sub)
      bg_fixed[y_sub] = avg_hd_bg_color(grad_span, y, scale, hd.frame_settings.bg_grad, y_sub, luma_row);
    const bool use_hd_win = hd.frame_settings.wind_rad > 0u &&
        render_hd_color_windows(win_span, y, scale, hd.frame_settings.wind_rad,
                                {hd.hd_win_above.get(), hd_line_pixels}, {hd.hd_win_below.get(), hd_line_pixels});

    if(aux.is_mode7_hd) {
      std::fill(hd.hd_above.begin(), hd.hd_above.end(), HdPixel{HdSource::COL, 0, above_bg});
      for(std::uint32_t y_sub = 0; y_sub < scale; ++y_sub) {
        const auto row_begin = hd.hd_below.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(y_sub) * hd.frame_width);
        std::fill(row_begin, row_begin + static_cast<std::ptrdiff_t>(hd.frame_width),
                  HdPixel{HdSource::COL, 0, aux.hires ? above_bg : bg_fixed[y_sub]});
      }
      if(should_render_mode7_hd(hd.lines[y], false, hd.frame_settings))
        render_mode7_hd_line(line_span, y, false, hd.frame_settings, hd.groups,
                             {hd.vram_buf, aux.cgram, luma_row, aux.bg1_win_above, aux.bg1_win_below, hd.hd_above, hd.hd_below});
      for(int x = 0; x < kMode7ScreenWidth; ++x) {
        const auto ux = static_cast<std::size_t>(x);
        if(aux.above[ux].priority)
          plot_mode7_hd(hd.hd_above, scale, x, {aux.above[ux].source, aux.above[ux].priority, luma_row[aux.above[ux].color]});
        if(aux.below[ux].priority)
          plot_mode7_hd(hd.hd_below, scale, x, {aux.below[ux].source, aux.below[ux].priority, luma_row[aux.below[ux].color]});
      }
      if(aux.extbg && should_render_mode7_hd(hd.lines[y], true, hd.frame_settings))
        render_mode7_hd_line(line_span, y, true, hd.frame_settings, hd.groups,
                             {hd.vram_buf, aux.cgram, luma_row, aux.bg2_win_above, aux.bg2_win_below, hd.hd_above, hd.hd_below});
      for(std::uint32_t y_sub = 0; y_sub < scale; ++y_sub) {
        const std::size_t src_row = static_cast<std::size_t>(y_sub) * hd.frame_width;
        const std::size_t dst_row = (static_cast<std::size_t>(y - 1u) * scale + y_sub) * hd.frame_width;
        for(std::uint32_t x_sub = 0; x_sub < hd.frame_width; ++x_sub) {
          const std::size_t idx = src_row + x_sub;
          const bool win_a = use_hd_win ? hd.hd_win_above[idx] : aux.col_win_above[x_sub / scale];
          const bool win_b = use_hd_win ? hd.hd_win_below[idx] : aux.col_win_below[x_sub / scale];
          hd.hd_pixels[dst_row + x_sub] =
              0xFF000000u | compose_hd_line_pixel(hd.grad[y].col, hd.hd_above[idx], hd.hd_below[idx], win_a, win_b, bg_fixed[y_sub]);
        }
      }
    } else {
      for(std::uint32_t y_sub = 0; y_sub < scale; ++y_sub) {
        const std::size_t src_row = static_cast<std::size_t>(y_sub) * hd.frame_width;
        const std::size_t dst_row = (static_cast<std::size_t>(y - 1u) * scale + y_sub) * hd.frame_width;
        const std::uint32_t below_bg = aux.hires ? above_bg : bg_fixed[y_sub];
        for(std::uint32_t x_sub = 0; x_sub < hd.frame_width; ++x_sub) {
          const std::size_t idx = src_row + x_sub;
          const std::size_t x = x_sub / scale;
          const auto& sa = aux.above[x];
          const auto& sb = aux.below[x];
          HdPixel a_px{sa.source, sa.priority, sa.source == HdSource::COL ? above_bg : luma_row[sa.color]};
          HdPixel b_px{sb.source, sb.priority, sb.source == HdSource::COL ? below_bg : luma_row[sb.color]};
          if(aux.hires && scale > 1u && (x_sub % scale) < (scale / 2u)) std::swap(a_px, b_px);
          const bool win_a = use_hd_win ? hd.hd_win_above[idx] : aux.col_win_above[x];
          const bool win_b = use_hd_win ? hd.hd_win_below[idx] : aux.col_win_below[x];
          hd.hd_pixels[dst_row + x_sub] =
              0xFF000000u | compose_hd_line_pixel(hd.grad[y].col, a_px, b_px, win_a, win_b, bg_fixed[y_sub]);
        }
      }
    }
  }
  hd.line_start = hd.line_count = 0;
}

auto hd_scanline(void* ctx, AresPPU& ppu) -> void {
  auto& hd = static_cast<HeadlessPlatform*>(ctx)->hd;
  if(!hd.frame_prepared) hd_begin_frame(ctx, ppu);
  const std::uint32_t y = ppu.vcounter();
  if(y == 0u || y >= static_cast<std::uint32_t>(kMode7ScanlineCount)) return;
  if(hd.line_count > 0u && y != hd.line_start + hd.line_count) hd_flush(ctx, ppu);
  if(hd.line_count == 0u) hd.line_start = y;

  auto snap_bg = [](const AresPPU::Background::IO& io) -> HdMode7LineState::IO::Background {
    return {static_cast<bool>(io.aboveEnable), static_cast<bool>(io.belowEnable), static_cast<std::uint8_t>(io.mode),
            {static_cast<std::uint8_t>(io.priority[0]), static_cast<std::uint8_t>(io.priority[1])},
            static_cast<bool>(io.mosaicEnable)};
  };
  HdMode7LineState& line = hd.lines[y];
  line.y = y;
  line.io.displayDisable = static_cast<bool>(ppu.io.displayDisable);
  line.io.mode7 = {
    static_cast<std::uint16_t>(ppu.mode7.a), static_cast<std::uint16_t>(ppu.mode7.b),
    static_cast<std::uint16_t>(ppu.mode7.c), static_cast<std::uint16_t>(ppu.mode7.d),
    static_cast<std::uint16_t>(ppu.mode7.hcenter), static_cast<std::uint16_t>(ppu.mode7.vcenter),
    static_cast<std::uint16_t>(ppu.mode7.hoffset), static_cast<std::uint16_t>(ppu.mode7.voffset),
    static_cast<bool>(ppu.mode7.hflip), static_cast<bool>(ppu.mode7.vflip), static_cast<std::uint8_t>(ppu.mode7.repeat),
  };
  line.io.bg1 = snap_bg(ppu.bg1.io);
  line.io.bg2 = snap_bg(ppu.bg2.io);
  line.io.col.directColor = static_cast<bool>(ppu.dac.io.directColor);
  line.io.mosaic.size = static_cast<std::uint8_t>(ppu.mosaic.size);
  hd.line_count++;

  if(ppu.io.displayDisable) {
    hd.grad[y] = {};
    hd.grad[y].display_disable = true;
    hd.win[y] = {};
    hd.win[y].display_disable = true;
    hd.aux[y].is_mode7_hd = false;
    hd.aux[y].defer_hd = false;
    return;
  }
  ensure_luma_table(hd, ppu);

  HdLineGradientState& grad = hd.grad[y];
  grad.display_disable = false;
  // Compute directly from dac.io because PPU::DAC::fixedColor() is inline in dac.cpp.
  grad.fixed_color = static_cast<std::uint16_t>((static_cast<std::uint16_t>(ppu.dac.io.colorRed) << 0) |
                                                (static_cast<std::uint16_t>(ppu.dac.io.colorGreen) << 5) |
                                                (static_cast<std::uint16_t>(ppu.dac.io.colorBlue) << 10));
  grad.col.blend_mode = static_cast<bool>(ppu.dac.io.blendMode);
  grad.col.halve = static_cast<bool>(ppu.dac.io.colorHalve);
  grad.col.math_mode = static_cast<bool>(ppu.dac.io.colorMode);
  for(std::size_t i = 0; i < grad.col.enable.size(); ++i) grad.col.enable[i] = static_cast<bool>(ppu.dac.io.colorEnable[i]);
  grad.bg_tile_mode = {static_cast<std::uint8_t>(ppu.bg1.io.mode), static_cast<std::uint8_t>(ppu.bg2.io.mode),
                       static_cast<std::uint8_t>(ppu.bg3.io.mode), static_cast<std::uint8_t>(ppu.bg4.io.mode)};

  hd.win[y] = {
    false,
    grad.col.halve,
    grad.col.math_mode,
    grad.col.blend_mode,
    static_cast<std::uint8_t>(ppu.window.io.oneLeft),
    static_cast<std::uint8_t>(ppu.window.io.oneRight),
    static_cast<std::uint8_t>(ppu.window.io.twoLeft),
    static_cast<std::uint8_t>(ppu.window.io.twoRight),
    {
      static_cast<bool>(ppu.dac.window.oneEnable),
      static_cast<bool>(ppu.dac.window.oneInvert),
      static_cast<bool>(ppu.dac.window.twoEnable),
      static_cast<bool>(ppu.dac.window.twoInvert),
      static_cast<std::uint8_t>(ppu.dac.window.mask),
      static_cast<std::uint8_t>(ppu.dac.window.aboveMask),
      static_cast<std::uint8_t>(ppu.dac.window.belowMask),
    },
  };

  if(ppu.io.bgMode != 7 && hd.frame_settings.bg_grad == 0u && hd.frame_settings.wind_rad == 0u) {
    hd.aux[y].is_mode7_hd = false;
    hd.aux[y].defer_hd = false;
    ppu.dac.prepare();
    ppu.bg1.render(); ppu.bg2.render(); ppu.bg3.render(); ppu.bg4.render(); ppu.obj.render();
    ppu.window.render(ppu.dac.window, ppu.dac.window.aboveMask, ppu.dac.windowAbove);
    ppu.window.render(ppu.dac.window, ppu.dac.window.belowMask, ppu.dac.windowBelow);
    if(y - 1u >= hd.frame_visible_lines) return;

    const std::uint32_t scale = hd.frame_settings.scale, left_w = scale / 2u;
    const std::size_t luma_base = static_cast<std::size_t>(ppu.io.displayBrightness) * kMode7LumaTableSize;
    const std::size_t row0 = static_cast<std::size_t>(y - 1u) * scale * hd.frame_width;
    const bool hires = ppu.hires();
    for(std::uint32_t x = 0; x < static_cast<std::uint32_t>(kMode7ScreenWidth); ++x) {
      const std::size_t x0 = row0 + static_cast<std::size_t>(x) * scale;
      if(!hires || scale == 1u) {
        const std::uint16_t c15 = ppu.dac.pixel(x, ppu.dac.above[x], ppu.dac.below[x]);
        std::fill_n(hd.hd_pixels.data() + x0, scale, 0xFF000000u | hd.luma[luma_base + (c15 & 0x7fffu)]);
      } else {
        const std::uint16_t cl = ppu.dac.pixel(x, ppu.dac.below[x], ppu.dac.above[x]);
        const std::uint16_t cr = ppu.dac.pixel(x, ppu.dac.above[x], ppu.dac.below[x]);
        std::fill_n(hd.hd_pixels.data() + x0, left_w, 0xFF000000u | hd.luma[luma_base + (cl & 0x7fffu)]);
        std::fill_n(hd.hd_pixels.data() + x0 + left_w, scale - left_w, 0xFF000000u | hd.luma[luma_base + (cr & 0x7fffu)]);
      }
    }
    for(std::uint32_t ys = 1u; ys < scale; ++ys)
      std::copy_n(hd.hd_pixels.data() + row0, hd.frame_width,
                  hd.hd_pixels.data() + row0 + static_cast<std::size_t>(ys) * hd.frame_width);
    return;
  }

  auto& aux = hd.aux[y];
  aux.defer_hd = true;
  aux.is_mode7_hd = (ppu.io.bgMode == 7);
  aux.hires = ppu.hires();
  aux.brightness = static_cast<std::uint8_t>(ppu.io.displayBrightness);
  aux.cgram[0] = static_cast<std::uint16_t>(ppu.dac.cgram[0] & 0x7fffu);
  capture_window(ppu, ppu.dac.window, static_cast<std::uint32_t>(ppu.dac.window.aboveMask), aux.col_win_above);
  capture_window(ppu, ppu.dac.window, static_cast<std::uint32_t>(ppu.dac.window.belowMask), aux.col_win_below);

  if(aux.is_mode7_hd) {
    aux.extbg = static_cast<bool>(ppu.io.extbg);
    for(std::size_t i = 1; i < kMode7CgramWords; ++i) aux.cgram[i] = static_cast<std::uint16_t>(ppu.dac.cgram[i] & 0x7fffu);
    capture_window(ppu, ppu.bg1.window, static_cast<bool>(ppu.bg1.window.aboveEnable), aux.bg1_win_above);
    capture_window(ppu, ppu.bg1.window, static_cast<bool>(ppu.bg1.window.belowEnable), aux.bg1_win_below);
    if(aux.extbg) {
      capture_window(ppu, ppu.bg2.window, static_cast<bool>(ppu.bg2.window.aboveEnable), aux.bg2_win_above);
      capture_window(ppu, ppu.bg2.window, static_cast<bool>(ppu.bg2.window.belowEnable), aux.bg2_win_below);
    }
    ppu.dac.prepare();
    if(!should_render_mode7_hd(line, false, hd.frame_settings)) ppu.bg1.render();
    if(ppu.io.extbg && !should_render_mode7_hd(line, true, hd.frame_settings)) ppu.bg2.render();
    ppu.obj.render();
  } else {
    ppu.dac.prepare();
    ppu.bg1.render(); ppu.bg2.render(); ppu.bg3.render(); ppu.bg4.render(); ppu.obj.render();
  }
  for(std::size_t x = 0; x < static_cast<std::size_t>(kMode7ScreenWidth); ++x) {
    aux.above[x] = {static_cast<std::uint8_t>(ppu.dac.above[x].source), static_cast<std::uint8_t>(ppu.dac.above[x].priority),
                    static_cast<std::uint16_t>(ppu.dac.above[x].color & 0x7fffu)};
    aux.below[x] = {static_cast<std::uint8_t>(ppu.dac.below[x].source), static_cast<std::uint8_t>(ppu.dac.below[x].priority),
                    static_cast<std::uint16_t>(ppu.dac.below[x].color & 0x7fffu)};
  }
}

auto hd_end_frame(void* ctx, const AresPPU& ppu) -> void {
  auto* p = static_cast<HeadlessPlatform*>(ctx);
  if(!p->hd.frame_prepared) hd_begin_frame(ctx, ppu);
  hd_flush(ctx, ppu);
  // run_frame() already holds platform->mutex across root->run(); do not re-lock.
  p->frame.width = p->hd.frame_width;
  p->frame.height = p->hd.frame_height;
  p->frame.pixels.swap(p->hd.hd_pixels);
  p->frame_ready = true;
  p->hd.frame_prepared = false;
}

auto hd_reset(void* ctx) -> void {
  auto& hd = static_cast<HeadlessPlatform*>(ctx)->hd;
  hd.line_start = hd.line_count = 0;
  hd.frame_prepared = false;
}

struct CartridgeInfo {
  Region region = Region::NTSC;
  Mapping mapping = Mapping::LoROM;
  std::size_t sram_size = 0;
};

constexpr std::size_t HeaderSize = 0x40;
constexpr std::size_t LoROMHeaderOffset = 0x7fc0;
constexpr std::size_t HiROMHeaderOffset = 0xffc0;
constexpr std::size_t ExHiROMHeaderOffset = 0x40ffc0;
constexpr std::size_t StateHeaderSize = 4 + 1 + 16 + 512 + 1;
constexpr const char* StateSerializerVersion = "v146";

auto read_le16(std::span<const u8> data, std::size_t offset) -> std::uint16_t {
  return (std::uint16_t)data[offset] | ((std::uint16_t)data[offset + 1] << 8);
}

auto read_le32(std::span<const std::uint8_t> data, std::size_t offset) -> std::uint32_t {
  return (std::uint32_t)data[offset]
       | ((std::uint32_t)data[offset + 1] << 8)
       | ((std::uint32_t)data[offset + 2] << 16)
       | ((std::uint32_t)data[offset + 3] << 24);
}

auto write_file_atomic(const std::string& path, std::span<const std::uint8_t> bytes) -> std::string {
  const std::filesystem::path target(path);
  const std::filesystem::path tmp = path + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if(!out) return "cannot open temporary file for write: " + tmp.string();
    if(!bytes.empty()) {
      out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    out.flush();
    if(!out) {
      std::error_code ec;
      std::filesystem::remove(tmp, ec);
      return "failed to write file: " + tmp.string();
    }
  }
  std::error_code ec;
  std::filesystem::rename(tmp, target, ec);
  if(ec) {
    std::error_code rm_ec;
    std::filesystem::remove(tmp, rm_ec);
    return "failed to replace file " + path + ": " + ec.message();
  }
  return {};
}

auto detect_sram_size(std::uint8_t cart_type, std::uint8_t ram_size_code) -> std::size_t {
  if(ram_size_code == 0 || ram_size_code > 8) return 0;
  const std::uint8_t low = cart_type & 0x0f;
  if(low == 0x01 || low == 0x02 || low == 0x05 || low == 0x06 || low == 0x09 || low == 0x0a) {
    return std::size_t{1024} << ram_size_code;
  }
  return 0;
}

auto strip_copier_header(std::span<const u8> rom) -> std::span<const u8> {
  if(rom.size() > 512 && (rom.size() % 1024) == 512) return rom.subspan(512);
  return rom;
}

auto is_pal_region(std::uint8_t code) -> bool {
  return (code >= 0x02 && code <= 0x0c) || code == 0x11;
}

auto valid_ascii_title(std::span<const u8> title) -> bool {
  bool has_visible = false;
  for(u8 byte : title) {
    if(byte == 0x00) continue;
    if(byte < 0x20 || byte > 0x7e) return false;
    if(byte != ' ') has_visible = true;
  }
  return has_visible;
}

auto score_header(std::span<const u8> rom, std::size_t offset, Mapping mapping) -> int {
  if(offset + HeaderSize > rom.size()) return -1;
  const auto h = rom.subspan(offset, HeaderSize);

  int score = 0;
  if((read_le16(h, 0x1c) ^ read_le16(h, 0x1e)) == 0xffff) score += 4;

  const u8 mode = h[0x15];
  const u8 base_mode = mode & 0xef;
  if(mapping == Mapping::LoROM && (base_mode == 0x20 || base_mode == 0x22 || base_mode == 0x23)) {
    score += 2;
  } else if(mapping == Mapping::HiROM && base_mode == 0x21) {
    score += 2;
  } else if(mapping == Mapping::ExHiROM && base_mode == 0x25) {
    score += 3;
  } else if((mode & 0xe0) != 0x20) {
    score -= 2;
  }

  const auto reset = read_le16(h, 0x3c);
  if(reset >= 0x8000 && reset != 0xffff) score += 2;
  else if(reset < 0x8000) score -= 2;

  if(valid_ascii_title(h.subspan(0, 21))) score += 2;
  if(h[0x17] >= 0x05 && h[0x17] <= 0x0d) score += 1;
  if(h[0x19] <= 0x14) score += 1;
  return score;
}

auto detect_cartridge(std::span<const u8> rom) -> CartridgeInfo {
  struct Candidate {
    std::size_t offset;
    Mapping mapping;
  };
  static constexpr Candidate candidates[] = {
    {LoROMHeaderOffset, Mapping::LoROM},
    {HiROMHeaderOffset, Mapping::HiROM},
    {ExHiROMHeaderOffset, Mapping::ExHiROM},
  };

  int best_score = 3;  // require a plausible header before overriding NTSC/LoROM defaults
  std::size_t best_offset = LoROMHeaderOffset;
  Mapping best_mapping = Mapping::LoROM;
  bool found = false;

  for(const auto& candidate : candidates) {
    const int score = score_header(rom, candidate.offset, candidate.mapping);
    if(score > best_score) {
      best_score = score;
      best_offset = candidate.offset;
      best_mapping = candidate.mapping;
      found = true;
    }
  }

  if(!found) return {};
  const std::size_t sram_size = detect_sram_size(rom[best_offset + 0x16], rom[best_offset + 0x18]);
  return {is_pal_region(rom[best_offset + 0x19]) ? Region::PAL : Region::NTSC, best_mapping, sram_size};
}

auto board_name(Mapping mapping, bool has_ram) -> const char* {
  switch(mapping) {
  case Mapping::LoROM: return has_ram ? "LOROM-RAM" : "LOROM";
  case Mapping::HiROM: return has_ram ? "HIROM-RAM" : "HIROM";
  case Mapping::ExHiROM: return has_ram ? "EXHIROM-RAM" : "EXHIROM";
  }
  return has_ram ? "LOROM-RAM" : "LOROM";
}

auto make_system_pak() -> std::shared_ptr<nall::vfs::directory> {
  static constexpr char boards[] =
    "database\n"
    "  revision: 2026-11-14\n"
    "board: LOROM\n"
    "  memory type=ROM content=Program\n"
    "    map address=00-7d,80-ff:8000-ffff mask=0x8000\n"
    "board: LOROM-RAM\n"
    "  memory type=ROM content=Program\n"
    "    map address=00-7d,80-ff:8000-ffff mask=0x8000\n"
    "  memory type=RAM content=Save\n"
    "    map address=70-7d,f0-ff:0000-7fff mask=0x8000\n"
    "board: HIROM\n"
    "  memory type=ROM content=Program\n"
    "    map address=00-3f,80-bf:8000-ffff\n"
    "    map address=40-7d,c0-ff:0000-ffff\n"
    "board: HIROM-RAM\n"
    "  memory type=ROM content=Program\n"
    "    map address=00-3f,80-bf:8000-ffff\n"
    "    map address=40-7d,c0-ff:0000-ffff\n"
    "  memory type=RAM content=Save\n"
    "    map address=20-3f,a0-bf:6000-7fff mask=0xe000\n"
    "board: EXHIROM\n"
    "  memory type=ROM content=Program\n"
    "    map address=80-bf:8000-ffff size=0x400000\n"
    "    map address=c0-ff:0000-ffff size=0x400000\n"
    "    map address=00-3f:8000-ffff base=0x400000\n"
    "    map address=40-7d:0000-ffff base=0x400000\n"
    "board: EXHIROM-RAM\n"
    "  memory type=ROM content=Program\n"
    "    map address=80-bf:8000-ffff size=0x400000\n"
    "    map address=c0-ff:0000-ffff size=0x400000\n"
    "    map address=00-3f:8000-ffff base=0x400000\n"
    "    map address=40-7d:0000-ffff base=0x400000\n"
    "  memory type=RAM content=Save\n"
    "    map address=20-3f,a0-bf:6000-7fff mask=0xe000\n";

  auto pak = std::make_shared<nall::vfs::directory>();
  pak->append("boards.bml", std::span<const u8>((const u8*)boards, sizeof(boards) - 1));
  return pak;
}

auto make_cartridge_pak(std::span<const u8> rom, const CartridgeInfo& info) -> std::shared_ptr<nall::vfs::directory> {
  auto pak = std::make_shared<nall::vfs::directory>();
  pak->setAttribute("title", "snes2dhd");
  pak->setAttribute("region", info.region == Region::PAL ? "PAL" : "NTSC");
  // shortcut: standard LoROM/HiROM/ExHiROM + plain SRAM only, no coprocessors; upgrade when a game needs special chips
  pak->setAttribute("board", board_name(info.mapping, info.sram_size > 0));
  pak->append("program.rom", rom);
  if(info.sram_size > 0) {
    std::vector<u8> initial_ram(info.sram_size, 0xff);
    pak->append("save.ram", initial_ram);
  }
  return pak;
}

}  // namespace

std::string load(const std::string& rom_path) {
  const HdMode7Settings preserved_hd = hd_mode7_settings;
  unload();

  std::ifstream file(rom_path, std::ios::binary);
  if(!file) return "cannot open ROM: " + rom_path;
  std::vector<u8> raw_rom((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  if(raw_rom.empty()) return "empty ROM: " + rom_path;

  // Restore pre-load HD settings only after early ROM file checks pass; later failures call unload().
  hd_mode7_settings = preserved_hd;

  const auto rom = strip_copier_header(raw_rom);
  const auto info = detect_cartridge(rom);

  instance = std::make_unique<HeadlessPlatform>();
  instance->detected_region = info.region;
  instance->detected_mapping = info.mapping;
  instance->system_pak = make_system_pak();
  instance->cartridge_pak = make_cartridge_pak(rom, info);
  ares::platform = instance.get();

  // Selects the PPU implementation; must run before System::load maps the bus.
  ares::SuperFamicom::option("Pixel Accuracy", "false");

  const char* system_name = info.region == Region::PAL
    ? "[Nintendo] Super Famicom (PAL)"
    : "[Nintendo] Super Famicom (NTSC)";
  if(!ares::SuperFamicom::load(root, system_name)) {
    unload();
    return "ares: failed to load the Super Famicom system";
  }

  auto slot = root->find<ares::Node::Port>("Cartridge Slot");
  if(!slot) {
    unload();
    return "ares: no cartridge slot";
  }
  slot->allocate();
  slot->connect();
  if(!slot->connected()) {
    unload();
    return "ares: failed to connect the cartridge";
  }

  // Fixed controller 1 keyboard input: attach the Gamepad before powering so the
  // unchanged power sequence sees the final node tree.
  auto port = root->find<ares::Node::Port>("Controller Port 1");
  if(!port) {
    unload();
    return "ares: no controller port 1";
  }
  auto gamepad = port->allocate("Gamepad");
  if(!gamepad || port->connected().get() != gamepad.get()) {
    unload();
    return "ares: failed to connect the gamepad";
  }

  static constexpr const char* names[] = {
    "B", "Y", "Select", "Start", "Up", "Down", "Left", "Right", "A", "X", "L", "R",
  };
  for(std::size_t bit = 0; bit < instance->buttons.size(); bit++) {
    auto button = gamepad->find<ares::Node::Input::Button>(names[bit]);
    if(!button) {
      unload();
      return "ares: gamepad is missing a button";
    }
    instance->buttons[bit] = button;
  }

  // System::power seeds from the clock and fills chip RAM before a seed can be
  // set, so run its single power pass here from a fixed seed. Calling it twice
  // would leave one unconsumed Thread entry per chip after the first run.
  for(auto& setting : root->find<ares::Node::Setting::Setting>()) setting->setLatch();
  ares::SuperFamicom::random.entropy(ares::Random::Entropy::Low);
  ares::SuperFamicom::random.seed(ares::Random::Default);
  ares::SuperFamicom::cpu.power(false);
  ares::SuperFamicom::smp.power(false);
  ares::SuperFamicom::dsp.power(false);
  ares::SuperFamicom::ppuPerformanceImpl.hdHook = {
    instance.get(), &hd_active, &hd_begin_frame, &hd_scanline, &hd_flush, &hd_end_frame, &hd_reset};
  ares::SuperFamicom::ppu.power(false);
  ares::SuperFamicom::cartridge.power(false);
  ares::SuperFamicom::scheduler.power(ares::SuperFamicom::cpu);

  return {};
}

Region region() {
  return instance ? instance->detected_region : Region::NTSC;
}

Mapping mapping() {
  return instance ? instance->detected_mapping : Mapping::LoROM;
}

void set_buttons(std::uint16_t buttons) {
  if(!instance) return;  // nothing loaded: no-op, nothing retained
  instance->button_mask = buttons & 0x0fff;
}

const Frame& run_frame() {
  std::unique_lock lock(instance->mutex);
  instance->frame_ready = false;
  instance->audio_samples.clear();
  root->run();
  instance->frame_condition.wait(lock, [&] { return instance->frame_ready; });
  // shortcut: per-scanline ares PPU tap writes attach when the patches/ares/ hook lands
  instance->tap.begin_frame(
      instance->frame_index++,
      static_cast<std::uint16_t>(instance->frame.width),
      static_cast<std::uint16_t>(instance->frame.height));
  return instance->frame;
}

const FrameState& last_frame_state() {
  static const FrameState empty{};
  return instance ? instance->tap.finish_frame() : empty;
}

std::span<const std::int16_t> audio_samples() {
  if(!instance) return {};
  return {instance->audio_samples.data(), instance->audio_samples.size()};
}

std::vector<std::uint8_t> save_state() {
  if(!root || !instance) return {};
  auto serialized = root->serialize(true);
  if(!serialized.data() || serialized.size() == 0) return {};
  instance->expected_state_size = serialized.size();
  return {serialized.data(), serialized.data() + serialized.size()};
}

std::string load_state(std::span<const std::uint8_t> data) {
  if(!root || !instance) return "cannot load state: no ROM loaded";
  if(data.size() < StateHeaderSize) return "invalid save state: empty or truncated header";

  // Validate header fields and exact byte length before calling ares's unserializer,
  // because nall::serializer silently zero-extends reads past the end of a short buffer.
  if(read_le32(data, 0) != ares::SerializerSignature) {
    return "invalid save state: bad signature";
  }
  // Only accept synchronized states; unsynchronized states embed raw host cothread stacks.
  if(data[4] != 1) {
    return "invalid save state: unsynchronized state is not supported";
  }
  char version[17] = {};
  std::memcpy(version, data.data() + 5, 16);
  if(std::strcmp(version, StateSerializerVersion) != 0) {
    return "invalid save state: unsupported serializer version";
  }
  const bool ppu_accurate = data[533] != 0;
  if(data[533] > 1 || ppu_accurate != ares::SuperFamicom::ppu.accurate) {
    return "invalid save state: PPU mode mismatch";
  }

  if(instance->expected_state_size == 0) {
    instance->expected_state_size = root->serialize(true).size();
  }
  if(data.size() != instance->expected_state_size) {
    return "invalid save state: unexpected byte size";
  }

  serializer s(data.data(), static_cast<u32>(data.size()));
  if(!root->unserialize(s)) {
    return "invalid save state: ares rejected state buffer";
  }
  return {};
}

bool has_sram() {
  return instance && root && ares::SuperFamicom::cartridge.ram.size() > 0;
}

std::string load_sram(const std::string& path) {
  if(!has_sram()) return "cannot load SRAM: cartridge has no save RAM";
  std::ifstream in(path, std::ios::binary);
  if(!in) return "cannot open SRAM file: " + path;
  std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if(in.bad()) return "failed to read SRAM file: " + path;
  if(bytes.empty()) return "empty SRAM file: " + path;

  auto& ram = ares::SuperFamicom::cartridge.ram;
  const std::size_t count = std::min<std::size_t>(bytes.size(), ram.size());
  std::memcpy(ram.data(), bytes.data(), count);
  return {};
}

std::string save_sram(const std::string& path) {
  if(!has_sram()) return "cannot save SRAM: cartridge has no save RAM";
  auto& ram = ares::SuperFamicom::cartridge.ram;
  const auto bytes = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(ram.data()), ram.size());
  return write_file_atomic(path, bytes);
}

void set_hd_mode7(const HdMode7Settings& settings) {
  const std::uint32_t scale = std::min<std::uint32_t>(settings.scale, 10);
  std::uint32_t supersample = std::clamp<std::uint32_t>(settings.supersample, 1, 10);
  if(scale > 0 && scale * supersample > 16) supersample = 16 / scale;
  hd_mode7_settings = {
    scale,
    supersample,
    std::min<std::uint32_t>(settings.perspective, 6),
    std::min<std::uint32_t>(settings.mosaic, 2),
    std::min<std::uint32_t>(settings.bg_grad, 8),
    std::min<std::uint32_t>(settings.wind_rad, 8),
  };
}

HdMode7Settings get_hd_mode7() {
  return hd_mode7_settings;
}

void unload() {
  // Clear hook before root->unload() and instance.reset() so no dangling context survives.
  ares::SuperFamicom::ppuPerformanceImpl.hdHook = {};
  if(root) root->unload();
  root.reset();
  ares::platform = nullptr;
  instance.reset();
  hd_mode7_settings = {};
}

}  // namespace snes2dhd
