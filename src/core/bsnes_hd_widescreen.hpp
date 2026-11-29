//license: GPLv3
//started: 2004-10-14
// Modified for snes2DHD on 2026-11-28: adapted from bsnes-hd
// (https://github.com/DerKoun/bsnes-hd, commit fc26b25ea236f0f877f0265d2a2c37dfd93dfde9,
// bsnes/emulator/hdtoolkit.hpp, bsnes/sfc/ppu-fast/ppu.cpp, bsnes/sfc/ppu-fast/background.cpp,
// bsnes/sfc/ppu-fast/window.cpp, bsnes/sfc/ppu-fast/line.cpp, and bsnes/sfc/ppu-fast/ppu.hpp).
// Copyright (c) 2004-2021 Near, DerKoun.
// Released under GNU General Public License v3.0 (combined under GPLv3 §13 / AGPLv3 §13).

#pragma once
#include <cstdint>
#include <span>
#include "core/bsnes_hd_mode7.hpp"

namespace snes2dhd {
inline constexpr std::uint32_t kHdMaxWidescreenExt = 384;  // 256 + 2 * 384 = 1024
struct HdBgWsDecision {
  int ws = 0;
  bool auto_crop = false, disabled = false;
  bool operator==(const HdBgWsDecision&) const = default;
};
struct HdLayerWindow {
  bool one_enable = false, one_invert = false, two_enable = false, two_invert = false;
  std::uint8_t mask = 0;  // 0=OR, 1=AND, 2=XOR, 3=XNOR
  bool operator==(const HdLayerWindow&) const = default;
};
std::uint32_t determine_hd_ws_ext(std::uint32_t ws, bool overscan, bool aspect_correction);
bool hd_ws_override(std::uint32_t ws_mode, int mode7_group_count);
bool hd_ws_bg_col(std::uint32_t ws_bg_col, bool ws_override);
std::uint32_t hd_win_x_ad(int x, std::uint32_t ws, std::uint32_t igwin, std::uint32_t igwinx, std::uint8_t col_mask);
std::uint32_t hd_win_x_ad_hd(std::uint32_t x_sub, std::uint32_t scale, std::uint32_t igwin, std::uint32_t igwinx, std::uint8_t col_mask);
HdBgWsDecision resolve_hd_bg_ws(std::uint32_t ws_ext, std::uint32_t ws_conf, bool ws_override,
                                std::uint32_t y, bool tile_size, std::uint16_t hoffset, std::uint16_t voffset);
std::uint32_t apply_hd_ws_marker(std::uint32_t color, std::uint32_t x_sub, std::uint32_t y,
                                 std::uint32_t scale, std::uint32_t ws, std::uint32_t wsm, std::uint32_t wsma);
bool render_hd_layer_window(const HdLayerWindow& win, bool enable, std::uint8_t one_left, std::uint8_t one_right,
                            std::uint8_t two_left, std::uint8_t two_right, std::uint32_t ws, bool stretch, std::span<bool> output);
}  // namespace snes2dhd
