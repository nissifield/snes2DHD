//license: GPLv3
//started: 2004-10-14
// Modified for snes2DHD on 2026-11-28: adapted from bsnes-hd
// (https://github.com/DerKoun/bsnes-hd, commit fc26b25ea236f0f877f0265d2a2c37dfd93dfde9,
// bsnes/sfc/ppu-fast/line.cpp, bsnes/sfc/ppu-fast/window.cpp, and bsnes/sfc/ppu-fast/ppu.hpp).
// Copyright (c) 2004-2021 Near, DerKoun.
// Released under GNU General Public License v3.0 (combined under GPLv3 §13 / AGPLv3 §13).

#pragma once

#include <cstdint>
#include <span>
#include "core/bsnes_hd_mode7.hpp"
#include "core/bsnes_hd_widescreen.hpp"

namespace snes2dhd {

inline constexpr int kHdWindowThreshold = 4;

struct HdColorWindow {
  bool one_enable = false;
  bool one_invert = false;
  bool two_enable = false;
  bool two_invert = false;
  std::uint8_t mask = 0;        // 0=OR, 1=AND, 2=XOR, 3=XNOR
  std::uint8_t above_mask = 0;  // 0=always, 1=inside, 2=outside, 3=never
  std::uint8_t below_mask = 0;  // 0=always, 1=inside, 2=outside, 3=never
  bool operator==(const HdColorWindow&) const = default;
};

struct HdWindowLineState {
  bool display_disable = false;
  bool col_halve = false;
  bool col_math_mode = false;
  bool col_blend_mode = false;
  std::uint8_t one_left = 0;
  std::uint8_t one_right = 0;
  std::uint8_t two_left = 0;
  std::uint8_t two_right = 0;
  HdColorWindow window{};
};

struct HdWindowBounds {
  int one_left = 0;
  int one_right = 0;
  int two_left = 0;
  int two_right = 0;
  bool operator==(const HdWindowBounds&) const = default;
};

bool smooth_hd_window_edges(std::span<const HdWindowLineState> lines, std::uint32_t y,
                            std::uint32_t scale, std::uint32_t wind_rad, std::uint32_t offset,
                            HdWindowBounds& out_bounds, std::uint32_t ws = 0, bool strwin = false);

bool render_hd_color_window_subline(const HdColorWindow& window, std::uint8_t mask,
                                    const HdWindowBounds& bounds, std::uint32_t scale,
                                    std::span<bool> output, std::uint32_t ws = 0);

bool render_hd_color_windows(std::span<const HdWindowLineState> lines, std::uint32_t y,
                             std::uint32_t scale, std::uint32_t wind_rad,
                             std::span<bool> window_above, std::span<bool> window_below,
                             std::uint32_t ws = 0, bool strwin = false);

}  // namespace snes2dhd
