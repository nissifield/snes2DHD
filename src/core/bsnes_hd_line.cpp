//license: GPLv3
//started: 2004-10-14
// Modified for snes2DHD on 2026-11-28: adapted from bsnes-hd
// (https://github.com/DerKoun/bsnes-hd, commit fc26b25ea236f0f877f0265d2a2c37dfd93dfde9,
// bsnes/sfc/ppu-fast/line.cpp and bsnes/sfc/ppu-fast/ppu.hpp).
// Copyright (c) 2004-2021 Near, DerKoun.
// Released under GNU General Public License v3.0 (combined under GPLv3 §13 / AGPLv3 §13).

#include "core/bsnes_hd_line.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>

namespace snes2dhd {

std::uint32_t blend_hd_color(std::uint32_t x, std::uint32_t y, bool math_mode, bool halve) {
  x &= 0x00FFFFFFu;
  y &= 0x00FFFFFFu;
  if (!math_mode) {
    if (!halve) {
      const std::uint32_t sum = x + y;
      const std::uint32_t carry = (sum - ((x ^ y) & 0x00010101u)) & 0x01010100u;
      return (sum - carry) | (carry - (carry >> 8));
    }
    return (x + y - ((x ^ y) & 0x00010101u)) >> 1;
  }
  const std::uint32_t diff = (x + 0x01010100u) - y;
  const std::uint32_t borrow = (diff - ((x ^ y) & 0x01010100u)) & 0x01010100u;
  if (!halve) return (diff - borrow) & (borrow - (borrow >> 8));
  return (((diff - borrow) & (borrow - (borrow >> 8))) & 0x00fefefeu) >> 1;
}

std::uint32_t compose_hd_line_pixel(const HdLineColorMath& math, HdPixel above, HdPixel below,
                                    bool window_above, bool window_below,
                                    std::uint32_t bg_fixed_color) {
  const std::uint32_t above_color = window_above ? (above.color & 0x00FFFFFFu) : 0u;
  if (!window_below || above.source >= math.enable.size() || !math.enable[above.source]) {
    return above_color;
  }
  if (!math.blend_mode) {
    return blend_hd_color(above_color, bg_fixed_color, math.math_mode, math.halve && window_above);
  }
  return blend_hd_color(above_color, below.color, math.math_mode,
                        math.halve && window_above && below.source != HdSource::COL);
}

std::uint32_t avg_hd_bg_color(std::span<const HdLineGradientState> lines, std::uint32_t y,
                              std::uint32_t scale, std::uint32_t dist, std::uint32_t offset,
                              std::span<const std::uint32_t> luma) {
  if (lines.empty() || lines.size() > static_cast<std::size_t>(kMode7ScanlineCount) ||
      static_cast<std::size_t>(y) >= lines.size() || scale == 0u || scale > kMode7MaxScale ||
      offset >= scale || luma.size() < kMode7LumaTableSize) {
    return 0u;
  }

  const HdLineGradientState& cur = lines[y];
  const std::uint32_t base = luma[cur.fixed_color & 0x7fffu] & 0x00FFFFFFu;
  if (dist == 0u || cur.display_disable) return base;

  auto unpack = [](std::uint32_t rgb) {
    return std::array<int, 3>{static_cast<int>((rgb >> 16) & 255u),
                              static_cast<int>((rgb >> 8) & 255u), static_cast<int>(rgb & 255u)};
  };
  const auto bc = unpack(base);
  std::uint32_t a = static_cast<std::uint32_t>(bc[0]);
  std::uint32_t b = static_cast<std::uint32_t>(bc[1]);
  std::uint32_t c = static_cast<std::uint32_t>(bc[2]);
  std::uint32_t count = 1u;

  const std::size_t hd_y = static_cast<std::size_t>(y) * scale + offset;
  const std::size_t max_steps = static_cast<std::size_t>(std::min<std::uint64_t>(
      static_cast<std::uint64_t>(dist) * scale, static_cast<std::uint64_t>(lines.size()) * scale));

  for (std::size_t i = 1; i <= max_steps; ++i) {
    // Guard against unsigned underflow (and upstream's truncating negative division at y == 0).
    if (hd_y < i) break;
    const std::size_t u_y = (hd_y - i) / scale;
    const std::size_t d_y = (hd_y + i) / scale;
    if (d_y >= lines.size()) break;

    const HdLineGradientState& u_line = lines[u_y];
    const HdLineGradientState& d_line = lines[d_y];
    if (u_line.display_disable || d_line.display_disable || u_line.col != cur.col ||
        d_line.col != cur.col || u_line.bg_tile_mode != cur.bg_tile_mode ||
        d_line.bg_tile_mode != cur.bg_tile_mode) {
      break;
    }

    const auto u = unpack(luma[u_line.fixed_color & 0x7fffu] & 0x00FFFFFFu);
    const auto d = unpack(luma[d_line.fixed_color & 0x7fffu] & 0x00FFFFFFu);
    if ((std::abs(u[0] - bc[0]) + std::abs(u[1] - bc[1]) + std::abs(u[2] - bc[2]) >
         kHdBgGradThreshold) ||
        (std::abs(d[0] - bc[0]) + std::abs(d[1] - bc[1]) + std::abs(d[2] - bc[2]) >
         kHdBgGradThreshold)) {
      break;
    }

    a += static_cast<std::uint32_t>(u[0] + d[0]);
    b += static_cast<std::uint32_t>(u[1] + d[1]);
    c += static_cast<std::uint32_t>(u[2] + d[2]);
    count += 2u;
  }

  return ((a / count) << 16) | ((b / count) << 8) | (c / count);
}

}  // namespace snes2dhd
