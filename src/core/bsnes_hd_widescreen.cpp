//license: GPLv3
//started: 2004-10-14
// Modified for snes2DHD on 2026-11-28: adapted from bsnes-hd
// (https://github.com/DerKoun/bsnes-hd, commit fc26b25ea236f0f877f0265d2a2c37dfd93dfde9,
// bsnes/emulator/hdtoolkit.hpp, bsnes/sfc/ppu-fast/ppu.cpp, bsnes/sfc/ppu-fast/background.cpp,
// bsnes/sfc/ppu-fast/window.cpp, bsnes/sfc/ppu-fast/line.cpp, and bsnes/sfc/ppu-fast/ppu.hpp).
// Copyright (c) 2004-2021 Near, DerKoun.
// Released under GNU General Public License v3.0 (combined under GPLv3 §13 / AGPLv3 §13).

#include "core/bsnes_hd_widescreen.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace snes2dhd {
namespace {
bool igwin_active(std::uint32_t igwin, std::uint8_t col_mask) {
  return igwin != 0u && (igwin >= 3u || (igwin >= 2u && col_mask == 0u) || (igwin >= 1u && col_mask == 2u));
}
}  // namespace

std::uint32_t determine_hd_ws_ext(std::uint32_t ws, bool overscan, bool aspect_correction) {
  double val = static_cast<double>(ws);
  if (ws > 200u) {
    const std::uint32_t w = ws / 100u, h = ws % 100u;
    if (h == 0u) return 0u;
    val = (overscan ? 224.0 : 216.0) * static_cast<double>(w) / static_cast<double>(h);
    if (aspect_correction) val = val * 7.0 / 8.0;
    if (val <= 256.0) return 0u;
    val = (val - 256.0) / 2.0;
  }
  val /= 8.0;
  if (overscan || aspect_correction) val += 0.5;
  if (val <= 0.0) return 0u;
  return val >= static_cast<double>(kHdMaxWidescreenExt / 8u) ? kHdMaxWidescreenExt : static_cast<std::uint32_t>(val) * 8u;
}
bool hd_ws_override(std::uint32_t ws_mode, int mode7_group_count) { return mode7_group_count < 1 && ws_mode == 1u; }
bool hd_ws_bg_col(std::uint32_t ws_bg_col, bool ws_override) { return ws_bg_col == 2u || (ws_bg_col == 1u && ws_override); }

std::uint32_t hd_win_x_ad(int x, std::uint32_t ws, std::uint32_t igwin, std::uint32_t igwinx, std::uint8_t col_mask) {
  const std::int64_t w = std::min(ws, kHdMaxWidescreenExt), width = 256 + 2 * w;
  const std::int64_t base = igwin_active(igwin, col_mask) ? static_cast<std::int64_t>(std::min<std::uint32_t>(igwinx, 255u)) : x;
  return static_cast<std::uint32_t>(std::clamp<std::int64_t>(base + w, 0, width - 1));
}
std::uint32_t hd_win_x_ad_hd(std::uint32_t x_sub, std::uint32_t scale, std::uint32_t igwin, std::uint32_t igwinx, std::uint8_t col_mask) {
  return igwin_active(igwin, col_mask) ? std::min<std::uint32_t>(igwinx, 255u) * std::min(scale, kMode7MaxScale) : x_sub;
}

HdBgWsDecision resolve_hd_bg_ws(std::uint32_t ws_ext, std::uint32_t ws_conf, bool ws_override,
                                std::uint32_t y, bool tile_size, std::uint16_t hoffset, std::uint16_t voffset) {
  if (ws_conf == 14u) return {0, false, true};
  int ws = static_cast<int>(std::min(ws_ext, kHdMaxWidescreenExt));
  bool auto_crop = false;
  if (ws > 0) {
    if (ws_override) ws = 0;
    else if (ws_conf == 12u) ws = -8;
    else if (ws_conf == 13u) { ws = 0; auto_crop = true; }
    else if (ws_conf == 15u) { if (!tile_size && hoffset == 0u) ws = 0; }
    else if (ws_conf == 16u) { if (!tile_size && hoffset == 0u && voffset == 0u) ws = 0; }
    else if (ws_conf == 0u ||
             (ws_conf >= 2u && ws_conf <= 11u && (((ws_conf % 2u) != 0u) == (y < (ws_conf / 2u) * 40u))) ||
             (ws_conf >= 1000u && ws_conf < 3000u && ((ws_conf < 2000u) != (y < (ws_conf % 1000u))))) ws = 0;
  }
  return {ws, auto_crop, false};
}

std::uint32_t apply_hd_ws_marker(std::uint32_t color, std::uint32_t x_sub, std::uint32_t y,
                                 std::uint32_t scale, std::uint32_t ws, std::uint32_t wsm, std::uint32_t wsma) {
  const std::uint32_t r = color & 0x00FFFFFFu;
  if (scale == 0u || ws == 0u || ws > kHdMaxWidescreenExt || wsm == 0u) return r;
  const std::uint32_t x = (x_sub / scale) % (256u + 2u * ws);
  if (x == ws - 1u || x == ws + 256u || (wsm == 2u && (x <= ws - 1u || x >= ws + 256u))) {
    const std::uint64_t b = (wsm == 2u || ((y / 4u) % 2u) == 0u) ? 0u : 255u, a = wsma, d = a + 1u;
    auto ch = [&](int s) { return static_cast<std::uint32_t>((((r >> s) & 0xFFu) * a + b) / d) << s; };
    return ch(16) | ch(8) | ch(0);
  }
  return r;
}

bool render_hd_layer_window(const HdLayerWindow& win, bool enable, std::uint8_t one_left, std::uint8_t one_right,
                            std::uint8_t two_left, std::uint8_t two_right, std::uint32_t ws, bool stretch, std::span<bool> output) {
  if (ws > kHdMaxWidescreenExt || win.mask > 3u) return false;
  const std::size_t width = 256u + 2u * static_cast<std::size_t>(ws);
  if (output.size() < width) return false;
  if (!enable || (!win.one_enable && !win.two_enable)) { std::fill_n(output.data(), width, false); return true; }
  auto adj = [&](std::uint8_t v) {
    return stretch ? (static_cast<int>(v) << 1) - 128 + static_cast<int>(ws)
                   : (v == 0 ? -1 : (v == 255 ? static_cast<int>(width) : static_cast<int>(v) + static_cast<int>(ws)));
  };
  const int l1 = adj(one_left), r1 = adj(one_right), l2 = adj(two_left), r2 = adj(two_right);
  for (int x = 0; x < static_cast<int>(width); ++x) {
    const bool one = (x >= l1 && x <= r1) != win.one_invert, two = (x >= l2 && x <= r2) != win.two_invert;
    output[static_cast<std::size_t>(x)] = !win.two_enable ? one : !win.one_enable ? two
        : win.mask == 0 ? (one || two) : win.mask == 1 ? (one && two) : win.mask == 2 ? (one != two) : (one == two);
  }
  return true;
}
}  // namespace snes2dhd
