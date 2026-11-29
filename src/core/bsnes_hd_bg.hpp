//license: GPLv3
//started: 2004-10-14
// Modified for snes2DHD on 2026-11-28: adapted from bsnes-hd
// (https://github.com/DerKoun/bsnes-hd, commit fc26b25ea236f0f877f0265d2a2c37dfd93dfde9,
// bsnes/sfc/ppu-fast/background.cpp, bsnes/sfc/ppu-fast/ppu.hpp, and bsnes/sfc/ppu-fast/line.cpp).
// Copyright (c) 2004-2021 Near, DerKoun.
// Released under GNU General Public License v3.0 (combined under GPLv3 §13 / AGPLv3 §13).

#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include "core/bsnes_hd_mode7.hpp"
#include "core/bsnes_hd_widescreen.hpp"

namespace snes2dhd {
inline constexpr std::size_t kHdVramWords = 32768;  // 64 KiB SNES VRAM (word mask 0x7fff)
struct HdBgLayerState {
  std::uint8_t screen_size = 0;  // 0..3 (bit0=H 64-tile, bit1=V 64-tile)
  std::uint16_t screen_address = 0, tiledata_address = 0;
  bool tile_size = false;        // false=8x8, true=16x16
  std::uint16_t hoffset = 0, voffset = 0;
  bool above_enable = false, below_enable = false;
  std::uint8_t tile_mode = HdTileMode::Inactive, priority[2]{};
  HdLayerWindow window{};
  bool window_above_enable = false, window_below_enable = false;
  bool mosaic_enable = false;
};
struct HdBgLineState {
  std::uint32_t y = 0;
  std::uint8_t bg_mode = 0;      // 0..7
  bool direct_color = false;
  std::uint8_t win_one_left = 0, win_one_right = 0, win_two_left = 0, win_two_right = 0;
  bool interlace = false, field = false, line_hires = false;  // line_hires matches ppufast.hires()
  std::uint8_t mosaic_size = 1, mosaic_counter = 0;           // mosaic_size: 1..16
  HdBgLayerState bg3{};                                       // offset-per-tile source for Modes 2/4/6
};
struct HdBgWsOptions {
  std::uint32_t ws_ext = 0, ws_conf = 1;
  bool ws_override = false, strwin = false;
  std::uint32_t igwin = 0, igwinx = 128;
  std::uint8_t col_above_mask = 0, col_below_mask = 0;
};
struct HdBgRenderBuffers {
  std::span<const std::uint16_t> vram{}, cgram{};  // >= 32768 / >= 256
  std::span<const std::uint32_t> luma{};           // >= 32768
  std::span<HdPixel> above{}, below{};             // >= (256 + 2 * ws_ext) * scale * scale
};
bool render_hd_bg_line(const HdBgLineState& line, const HdBgLayerState& self,
                       std::uint8_t source, std::uint32_t scale,
                       const HdBgWsOptions& ws_opts, const HdBgRenderBuffers& buffers);
}  // namespace snes2dhd
