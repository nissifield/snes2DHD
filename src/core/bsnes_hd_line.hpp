//license: GPLv3
//started: 2004-10-14
// Modified for snes2DHD on 2026-11-28: adapted from bsnes-hd
// (https://github.com/DerKoun/bsnes-hd, commit fc26b25ea236f0f877f0265d2a2c37dfd93dfde9,
// bsnes/sfc/ppu-fast/line.cpp and bsnes/sfc/ppu-fast/ppu.hpp).
// Copyright (c) 2004-2021 Near, DerKoun.
// Released under GNU General Public License v3.0 (combined under GPLv3 §13 / AGPLv3 §13).

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include "core/bsnes_hd_mode7.hpp"

namespace snes2dhd {

inline constexpr int kHdBgGradThreshold = 76;

struct HdLineColorMath {
  bool blend_mode = false;       // false = fixed color, true = subscreen pixel
  bool halve = false;
  bool math_mode = false;        // false = add, true = sub
  std::array<bool, 7> enable{};  // indexed by HdSource::{BG1..COL}
  bool operator==(const HdLineColorMath&) const = default;
};

struct HdLineGradientState {
  bool display_disable = false;
  std::uint16_t fixed_color = 0;               // 15-bit BGR555
  HdLineColorMath col{};
  std::array<std::uint8_t, 4> bg_tile_mode{};  // BG1..BG4 HdTileMode
  bool operator==(const HdLineGradientState&) const = default;
};

std::uint32_t blend_hd_color(std::uint32_t x, std::uint32_t y, bool math_mode, bool halve);

std::uint32_t compose_hd_line_pixel(const HdLineColorMath& math, HdPixel above, HdPixel below,
                                    bool window_above, bool window_below,
                                    std::uint32_t bg_fixed_color);

std::uint32_t avg_hd_bg_color(std::span<const HdLineGradientState> lines, std::uint32_t y,
                              std::uint32_t scale, std::uint32_t dist, std::uint32_t offset,
                              std::span<const std::uint32_t> luma);

}  // namespace snes2dhd
