//license: GPLv3
//started: 2004-10-14
// Modified for snes2DHD on 2026-11-28: adapted from bsnes-hd
// (https://github.com/DerKoun/bsnes-hd, commit fc26b25ea236f0f877f0265d2a2c37dfd93dfde9,
// bsnes/sfc/ppu-fast/line.cpp, bsnes/sfc/ppu-fast/window.cpp, and bsnes/sfc/ppu-fast/ppu.hpp).
// Copyright (c) 2004-2021 Near, DerKoun.
// Released under GNU General Public License v3.0 (combined under GPLv3 §13 / AGPLv3 §13).

#include "core/bsnes_hd_window.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <utility>

namespace snes2dhd {
namespace {
bool valid_scanline(std::span<const HdWindowLineState> lines, std::uint32_t y, std::uint32_t scale) {
  return !lines.empty() && lines.size() <= static_cast<std::size_t>(kMode7ScanlineCount) &&
         static_cast<std::size_t>(y) < lines.size() && scale > 0u && scale <= kMode7MaxScale;
}
}  // namespace

bool smooth_hd_window_edges(std::span<const HdWindowLineState> lines, std::uint32_t y,
                            std::uint32_t scale, std::uint32_t wind_rad, std::uint32_t offset,
                            HdWindowBounds& out_bounds, std::uint32_t ws, bool strwin) {
  if (!valid_scanline(lines, y, scale) || offset >= scale || ws > kHdMaxWidescreenExt) return false;
  const HdWindowLineState& cur = lines[y];
  std::uint64_t one_l = cur.one_left, one_r = cur.one_right, two_l = cur.two_left, two_r = cur.two_right, count = 1u;
  if (!cur.display_disable && wind_rad > 0u) {
    const bool one_ge = cur.one_left >= cur.one_right, two_ge = cur.two_left >= cur.two_right;
    const std::size_t hd_y = static_cast<std::size_t>(y) * scale + offset;
    const std::size_t max_steps = static_cast<std::size_t>(std::min<std::uint64_t>(
        static_cast<std::uint64_t>(wind_rad) * scale, static_cast<std::uint64_t>(lines.size()) * scale));
    auto far = [](std::uint8_t a, std::uint8_t b) {
      return std::abs(static_cast<int>(a) - static_cast<int>(b)) > kHdWindowThreshold;
    };
    auto breaks = [&](const HdWindowLineState& n) {
      return n.display_disable || cur.col_halve != n.col_halve ||
             cur.col_math_mode != n.col_math_mode || cur.col_blend_mode != n.col_blend_mode ||
             one_ge != (n.one_left >= n.one_right) || two_ge != (n.two_left >= n.two_right) ||
             cur.window != n.window || far(n.one_left, cur.one_left) || far(n.one_right, cur.one_right) ||
             far(n.two_left, cur.two_left) || far(n.two_right, cur.two_right);
    };
    for (std::size_t i = 1; i <= max_steps; ++i) {
      // Avoid negative-division truncation toward zero at scanline 0.
      if (hd_y < i) break;
      const std::size_t u_y = (hd_y - i) / scale, d_y = (hd_y + i) / scale;
      if (d_y >= lines.size()) break;
      const HdWindowLineState& u = lines[u_y], & d = lines[d_y];
      if (breaks(u) || breaks(d)) break;
      one_l += static_cast<std::uint64_t>(d.one_left) + u.one_left;
      one_r += static_cast<std::uint64_t>(d.one_right) + u.one_right;
      two_l += static_cast<std::uint64_t>(d.two_left) + u.two_left;
      two_r += static_cast<std::uint64_t>(d.two_right) + u.two_right;
      count += 2u;
    }
  }
  if (strwin) { one_l *= 2u; one_r *= 2u; two_l *= 2u; two_r *= 2u; }
  const int s = static_cast<int>(scale), ws_px = static_cast<int>(ws) * s;
  const int lw = -s * 10, l = ws_px + s, r = ws_px + 255 * s, rw = r + ws_px + s * 10;
  auto fin = [&](std::uint64_t sum, int extra) {
    const int e = static_cast<int>((sum * scale) / count) + ws_px + extra;
    return strwin ? (e - 128 * s) : (e < l ? lw : (e >= r ? rw : e));
  };
  out_bounds = {fin(one_l, 0), fin(one_r, s - 1), fin(two_l, 0), fin(two_r, s - 1)};
  return true;
}

bool render_hd_color_window_subline(const HdColorWindow& window, std::uint8_t mask,
                                    const HdWindowBounds& bounds, std::uint32_t scale,
                                    std::span<bool> output, std::uint32_t ws) {
  if (scale == 0u || scale > kMode7MaxScale || mask > 3u || window.mask > 3u || ws > kHdMaxWidescreenExt) return false;
  const std::size_t width = (static_cast<std::size_t>(kMode7ScreenWidth) + 2u * static_cast<std::size_t>(ws)) * scale;
  if (output.size() < width) return false;
  if (mask == 0u || mask == 3u) { std::fill_n(output.data(), width, mask == 0u); return true; }
  bool set = (mask == 1u), clear = !set;
  if (!window.one_enable && !window.two_enable) { std::fill_n(output.data(), width, clear); return true; }
  if (window.one_enable != window.two_enable) {
    const int left = window.one_enable ? bounds.one_left : bounds.two_left;
    const int right = window.one_enable ? bounds.one_right : bounds.two_right;
    if (window.one_enable ? window.one_invert : window.two_invert) std::swap(set, clear);
    for (int x = 0; x < static_cast<int>(width); ++x)
      output[static_cast<std::size_t>(x)] = (x >= left && x <= right) ? set : clear;
    return true;
  }
  for (int x = 0; x < static_cast<int>(width); ++x) {
    const bool o = (x >= bounds.one_left && x <= bounds.one_right) != window.one_invert;
    const bool t = (x >= bounds.two_left && x <= bounds.two_right) != window.two_invert;
    const bool active = window.mask == 0 ? (o || t) : window.mask == 1 ? (o && t)
                      : window.mask == 2 ? (o != t) : (o == t);
    output[static_cast<std::size_t>(x)] = active ? set : clear;
  }
  return true;
}

bool render_hd_color_windows(std::span<const HdWindowLineState> lines, std::uint32_t y,
                             std::uint32_t scale, std::uint32_t wind_rad,
                             std::span<bool> window_above, std::span<bool> window_below,
                             std::uint32_t ws, bool strwin) {
  if (!valid_scanline(lines, y, scale) || ws > kHdMaxWidescreenExt) return false;
  const HdColorWindow& win = lines[y].window;
  if (win.mask > 3u || win.above_mask > 3u || win.below_mask > 3u) return false;
  const std::size_t row_w = (static_cast<std::size_t>(kMode7ScreenWidth) + 2u * static_cast<std::size_t>(ws)) * scale, total = row_w * scale;
  if (window_above.size() < total || window_below.size() < total) return false;
  for (std::uint32_t offset = 0; offset < scale; ++offset) {
    HdWindowBounds bounds{};
    if (!smooth_hd_window_edges(lines, y, scale, wind_rad, offset, bounds, ws, strwin) ||
        !render_hd_color_window_subline(win, win.above_mask, bounds, scale, window_above.subspan(offset * row_w, row_w), ws) ||
        !render_hd_color_window_subline(win, win.below_mask, bounds, scale, window_below.subspan(offset * row_w, row_w), ws))
      return false;
  }
  return true;
}

}  // namespace snes2dhd
