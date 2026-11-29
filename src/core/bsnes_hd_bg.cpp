//license: GPLv3
//started: 2004-10-14
// Modified for snes2DHD on 2026-11-28: adapted from bsnes-hd
// (https://github.com/DerKoun/bsnes-hd, commit fc26b25ea236f0f877f0265d2a2c37dfd93dfde9,
// bsnes/sfc/ppu-fast/background.cpp, bsnes/sfc/ppu-fast/ppu.hpp, and bsnes/sfc/ppu-fast/line.cpp).
// Copyright (c) 2004-2021 Near, DerKoun.
// Released under GNU General Public License v3.0 (combined under GPLv3 §13 / AGPLv3 §13).

#include "core/bsnes_hd_bg.hpp"
#include <cstddef>
#include <cstdint>
#include <span>

namespace snes2dhd {
namespace {
using u32 = std::uint32_t;
std::uint16_t get_bg_tile(std::span<const std::uint16_t> vram, const HdBgLayerState& layer, bool hires, u32 hoffset, u32 voffset) {
  const u32 tile_height = 3u + static_cast<u32>(layer.tile_size), tile_width = !hires ? tile_height : 4u;
  const u32 screen_x = (layer.screen_size & 1u) ? (32u << 5u) : 0u;
  const u32 screen_y = (layer.screen_size & 2u) ? (32u << (5u + (layer.screen_size & 1u))) : 0u;
  const u32 tile_x = hoffset >> tile_width, tile_y = voffset >> tile_height;
  u32 offset = ((tile_y & 0x1fu) << 5u) | (tile_x & 0x1fu);
  if (tile_x & 0x20u) offset += screen_x;
  if (tile_y & 0x20u) offset += screen_y;
  return vram[(static_cast<u32>(layer.screen_address) + offset) & 0x7fffu];
}
}  // namespace

bool render_hd_bg_line(const HdBgLineState& line, const HdBgLayerState& self, std::uint8_t source,
                       u32 scale, const HdBgWsOptions& ws_opts, const HdBgRenderBuffers& buffers) {
  if (scale == 0u || scale > kMode7MaxScale || source > HdSource::BG4 || line.bg_mode > 7u ||
      self.screen_size > 3u || self.tile_mode > HdTileMode::Inactive || self.window.mask > 3u ||
      line.bg3.screen_size > 3u || line.mosaic_size == 0u || line.mosaic_size > 16u ||
      ws_opts.ws_ext > kHdMaxWidescreenExt) return false;
  const std::size_t hd_pixels = (static_cast<std::size_t>(kMode7ScreenWidth) + 2u * ws_opts.ws_ext) * scale * scale;
  if (buffers.vram.size() < kHdVramWords || buffers.cgram.size() < kMode7CgramWords ||
      buffers.luma.size() < kMode7LumaTableSize || buffers.above.size() < hd_pixels ||
      buffers.below.size() < hd_pixels) return false;
  if (!self.above_enable && !self.below_enable) return true;
  if (self.tile_mode == HdTileMode::Mode7 || self.tile_mode == HdTileMode::Inactive) return true;
  const HdBgWsDecision ws_dec = resolve_hd_bg_ws(ws_opts.ws_ext, ws_opts.ws_conf, ws_opts.ws_override,
                                                 line.y, self.tile_size, self.hoffset, self.voffset);
  if (ws_dec.disabled) return true;
  const int ws = ws_dec.ws;
  const bool auto_crop = ws_dec.auto_crop;
  // Window masks are always evaluated over ws_ext (matching bsnes-hd background.cpp:32-37).
  bool window_above[1024]{}, window_below[1024]{};
  render_hd_layer_window(self.window, self.window_above_enable, line.win_one_left, line.win_one_right, line.win_two_left, line.win_two_right, ws_opts.ws_ext, ws_opts.strwin, window_above);
  render_hd_layer_window(self.window, self.window_below_enable, line.win_one_left, line.win_one_right, line.win_two_left, line.win_two_right, ws_opts.ws_ext, ws_opts.strwin, window_below);

  const bool hires = line.bg_mode == 5u || line.bg_mode == 6u, offset_per_tile = line.bg_mode == 2u || line.bg_mode == 4u || line.bg_mode == 6u;
  const bool direct_color_mode = line.direct_color && source == HdSource::BG1 && (line.bg_mode == 3u || line.bg_mode == 4u);
  const u32 color_shift = 3u + self.tile_mode, tile_height = 3u + static_cast<u32>(self.tile_size), tile_width = !hires ? tile_height : 4u;
  const u32 tile_mask = 0x0fffu >> self.tile_mode, tiledata_index = static_cast<u32>(self.tiledata_address) >> color_shift;
  const u32 palette_base = line.bg_mode == 0u ? (static_cast<u32>(source) << 5u) : 0u, palette_shift = 2u << self.tile_mode;
  const int width = 256 << static_cast<int>(hires);
  u32 hscroll = self.hoffset, vscroll = self.voffset, y = line.y;
  const u32 hmask = (static_cast<u32>(width) << static_cast<u32>(self.tile_size) << static_cast<u32>((self.screen_size & 1u) != 0u)) - 1u;
  const u32 vmask = (static_cast<u32>(width) << static_cast<u32>(self.tile_size) << static_cast<u32>((self.screen_size & 2u) != 0u)) - 1u;
  if (self.mosaic_enable) y -= static_cast<u32>(line.mosaic_size) - line.mosaic_counter;
  if (hires) {
    hscroll <<= 1u;
    if (line.interlace) {
      y = (y << 1u) | static_cast<u32>(line.field);
      if (self.mosaic_enable) y -= static_cast<u32>(line.mosaic_size) - line.mosaic_counter + static_cast<u32>(line.field);
    }
  }
  u32 mosaic_counter = 1u, mosaic_palette = 0u;
  std::uint8_t mosaic_priority = 0u;
  std::uint16_t mosaic_color = 0u;
  bool last_cropped = false;
  int x = -static_cast<int>(hscroll & 7u) - ws;
  while (x < width + ws) {
    u32 hoffset = static_cast<u32>(x) + hscroll, voffset = y + vscroll;
    if (offset_per_tile) {
      const u32 valid_bit = 0x2000u << source, offset_x = static_cast<u32>(x) + (hscroll & 7u);
      if (offset_x >= 8u) {  // first column is exempt
        const u32 bg3_x = (offset_x - 8u) + (static_cast<u32>(line.bg3.hoffset) & ~7u);
        const u32 hlookup = get_bg_tile(buffers.vram, line.bg3, hires, bg3_x, line.bg3.voffset);
        if (line.bg_mode == 4u) {
          if (hlookup & valid_bit) {
            if (!(hlookup & 0x8000u)) hoffset = offset_x + (hlookup & ~7u);
            else voffset = y + hlookup;
          }
        } else {
          const u32 vlookup = get_bg_tile(buffers.vram, line.bg3, hires, bg3_x, static_cast<u32>(line.bg3.voffset) + 8u);
          if (hlookup & valid_bit) hoffset = offset_x + (hlookup & ~7u);
          if (vlookup & valid_bit) voffset = y + vlookup;
        }
      }
    }
    hoffset &= hmask; voffset &= vmask;
    u32 tile_number = get_bg_tile(buffers.vram, self, hires, hoffset, voffset);
    const u32 mirror_y = (tile_number & 0x8000u) ? 7u : 0u, mirror_x = (tile_number & 0x4000u) ? 7u : 0u;
    const std::uint8_t tile_priority = self.priority[(tile_number & 0x2000u) != 0u];
    const u32 palette_number = (tile_number >> 10u) & 7u;
    const u32 palette_index = (palette_base + (palette_number << palette_shift)) & 0xffu;
    if (tile_width == 4u && (((hoffset & 8u) != 0u) ^ (mirror_x != 0u))) tile_number += 1u;
    if (tile_height == 4u && (((voffset & 8u) != 0u) ^ (mirror_y != 0u))) tile_number += 16u;
    tile_number = ((tile_number & 0x03ffu) + tiledata_index) & tile_mask;
    // Mask every plane read to 32K words so BPP2/BPP4 boundary tiles wrap safely.
    const u32 address = ((tile_number << color_shift) + ((voffset & 7u) ^ mirror_y)) & 0x7fffu;
    const std::uint64_t data = static_cast<std::uint64_t>(buffers.vram[address]) |
        (static_cast<std::uint64_t>(buffers.vram[(address + 8u) & 0x7fffu]) << 16u) |
        (static_cast<std::uint64_t>(buffers.vram[(address + 16u) & 0x7fffu]) << 32u) |
        (static_cast<std::uint64_t>(buffers.vram[(address + 24u) & 0x7fffu]) << 48u);
    for (u32 tile_x = 0; tile_x < 8u; ++tile_x, ++x) {
      if (x < -ws || x >= width + ws) continue;
      if (--mosaic_counter == 0u) {
        const u32 shift = mirror_x ? tile_x : 7u - tile_x;
        u32 color = static_cast<u32>(((data >> shift) & 1u) + ((data >> (shift + 7u)) & 2u));
        if (self.tile_mode >= HdTileMode::BPP4)
          color += static_cast<u32>(((data >> (shift + 14u)) & 4u) + ((data >> (shift + 21u)) & 8u));
        if (self.tile_mode >= HdTileMode::BPP8)
          color += static_cast<u32>(((data >> (shift + 28u)) & 16u) + ((data >> (shift + 35u)) & 32u) +
                                    ((data >> (shift + 42u)) & 64u) + ((data >> (shift + 49u)) & 128u));
        mosaic_counter = self.mosaic_enable ? line.mosaic_size : 1u;
        mosaic_palette = color; mosaic_priority = tile_priority;
        mosaic_color = direct_color_mode ? direct_color_mode7(palette_number, mosaic_palette)
                                         : buffers.cgram[(palette_index + mosaic_palette) & 0xffu];
      }
      if (mosaic_palette == 0u) { last_cropped = false; continue; }
      if (auto_crop && (last_cropped || x < 8 || x > 247) && mosaic_color == 0u) { last_cropped = true; continue; }
      last_cropped = false;
      const u32 mctc = buffers.luma[mosaic_color & 0x7fffu];
      auto plot = [&](std::span<HdPixel> buf, int px, std::uint8_t prio, bool hr, bool sub) {
        plot_mode7_hd(buf, scale, px, {source, prio, mctc}, hr, sub, line.interlace, line.field, ws_opts.ws_ext);
      };
      // C++20 arithmetic right shift floors negative x so hires left-wing x == -1 never collides with px == 0.
      const int px = hires ? (x >> 1) : x;
      const bool abv_ok = self.above_enable && !window_above[hd_win_x_ad(px, ws_opts.ws_ext, ws_opts.igwin, ws_opts.igwinx, ws_opts.col_above_mask)];
      const bool blw_ok = self.below_enable && !window_below[hd_win_x_ad(px, ws_opts.ws_ext, ws_opts.igwin, ws_opts.igwinx, ws_opts.col_below_mask)];
      if (!hires && line.line_hires) {
        if (abv_ok) {
          plot(buffers.above, px, mosaic_priority, true, true); plot(buffers.below, px, mosaic_priority, true, true);
          plot(buffers.above, px, self.priority[0], true, false); plot(buffers.below, px, self.priority[0], true, false);
        }
      } else {
        const bool sub = hires && ((x & 1) != 0);
        if (abv_ok) plot(buffers.above, px, mosaic_priority, hires, sub);
        if (blw_ok) plot(buffers.below, px, mosaic_priority, hires, sub);
      }
    }
  }
  return true;
}
}  // namespace snes2dhd
