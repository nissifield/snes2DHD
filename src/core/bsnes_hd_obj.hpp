//license: GPLv3
//started: 2004-10-14
// Modified for snes2DHD on 2026-11-28: adapted from bsnes-hd
// (https://github.com/DerKoun/bsnes-hd, commit fc26b25ea236f0f877f0265d2a2c37dfd93dfde9,
// bsnes/sfc/ppu-fast/object.cpp and bsnes/sfc/ppu-fast/ppu.hpp).
// Copyright (c) 2004-2021 Near, DerKoun.
// Released under GNU General Public License v3.0 (combined under GPLv3 §13 / AGPLv3 §13).

#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include "core/bsnes_hd_widescreen.hpp"

namespace snes2dhd {
struct HdOamObject {
  std::uint16_t x = 0;  // 9-bit (0..511)
  std::uint8_t y = 0;   // already +1-shifted (ares/bsnes-hd OAM::write); pass raw OAM Y + 1 mod 256
  std::uint8_t character = 0;
  bool nameselect = false, hflip = false, vflip = false, size = false;
  std::uint8_t priority = 0, palette = 0;  // 0..3, 0..7
};
struct HdObjLineState {
  std::uint32_t y = 0;  // scanline 0..255
  bool interlace = false, display_interlace = false;  // SETINI bit 1 (OBJ), bit 0 (display -> plot_mode7_hd)
  bool field = false, line_hires = false, above_enable = false, below_enable = false;
  std::uint8_t base_size = 0, nameselect = 0, first = 0;  // 0..7, 0..3, 0..127
  std::uint16_t tiledata_address = 0;
  std::array<std::uint8_t, 4> priority{};
  HdLayerWindow window{};
  bool window_above_enable = false, window_below_enable = false;
  std::uint8_t win_one_left = 0, win_one_right = 0, win_two_left = 0, win_two_right = 0;
};
struct HdObjWsOptions {
  std::uint32_t ws_ext = 0, wsobj = 0;  // 0..kHdMaxWidescreenExt; wsobj: 0=safe,1=unsafe,2=disable,3=clip
  bool ws_override = false, strwin = false;
  std::uint32_t igwin = 0, igwinx = 128;
  std::uint8_t col_above_mask = 0, col_below_mask = 0;
  std::uint32_t item_limit = 32, tile_limit = 34;  // 1..128
};
struct HdObjRenderBuffers {
  std::span<const HdOamObject> objects{};          // == 128
  std::span<const std::uint16_t> vram{}, cgram{};  // >= 32768 / >= 256
  std::span<const std::uint32_t> luma{};           // >= kMode7LumaTableSize
  std::span<HdPixel> above{}, below{};             // >= (256 + 2 * ws_ext) * scale * scale
  bool *out_range_over = nullptr, *out_time_over = nullptr;  // sticky |=
};
bool render_hd_obj_line(const HdObjLineState& state, std::uint32_t scale,
                        const HdObjWsOptions& opts, const HdObjRenderBuffers& buffers);
}  // namespace snes2dhd
