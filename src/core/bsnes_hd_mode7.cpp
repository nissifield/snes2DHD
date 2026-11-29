//license: GPLv3
//started: 2004-10-14
// Modified for snes2DHD on 2026-11-28: adapted from bsnes-hd (incl. widescreen Mode 7)
// (https://github.com/DerKoun/bsnes-hd, commit fc26b25ea236f0f877f0265d2a2c37dfd93dfde9,
// bsnes/sfc/ppu-fast/mode7hd.cpp, bsnes/sfc/ppu-fast/mode7.cpp, bsnes/sfc/ppu-fast/line.cpp, and bsnes/sfc/ppu-fast/ppu.hpp).
// Released under GNU General Public License v3.0 (combined under GPLv3 §13 / AGPLv3 §13).

#include "core/bsnes_hd_mode7.hpp"
#include "core/bsnes_hd_widescreen.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace snes2dhd {

bool is_line_mode7(const HdMode7LineState& line) {
  return line.io.bg1.tileMode == HdTileMode::Mode7 && !line.io.displayDisable &&
         (line.io.bg1.aboveEnable || line.io.bg1.belowEnable);
}

void cache_mode7_hd(std::span<const HdMode7LineState> lines, std::uint32_t line_start,
                    std::uint32_t line_count, const HdMode7Settings& settings,
                    HdMode7LineGroups& groups) {
  groups.count = 0;
  if (settings.perspective < 1u || settings.perspective > 6u || lines.empty() ||
      lines.size() > static_cast<std::size_t>(kMode7ScanlineCount) || line_count == 0u ||
      static_cast<std::size_t>(line_start) >= lines.size()) {
    return;
  }
  const std::size_t start = static_cast<std::size_t>(line_start);
  const std::size_t end =
      start + std::min<std::size_t>(lines.size() - start, static_cast<std::size_t>(line_count));
  for (std::size_t idx = start; idx < end; ++idx) {
    if (static_cast<std::size_t>(lines[idx].y) != idx) return;
  }
  const int divisor = (settings.perspective == 1u || settings.perspective == 4u)
                          ? 8
                          : ((settings.perspective == 2u || settings.perspective == 5u) ? 4 : 2);
  auto close_group = [&](int end_line) {
    groups.endLine[groups.count] = end_line;
    const int offset = (end_line - groups.startLine[groups.count]) / divisor;
    groups.startLerpLine[groups.count] = groups.startLine[groups.count] + offset;
    groups.endLerpLine[groups.count] = end_line - offset;
    ++groups.count;
  };
  bool state = false;
  for (std::size_t idx = start; idx < end; ++idx) {
    if (state != is_line_mode7(lines[idx])) {
      state = !state;
      if (state) {
        groups.startLine[groups.count] = static_cast<int>(lines[idx].y);
      } else {
        close_group(static_cast<int>(lines[idx].y) - 1);
      }
    }
  }
  if (state) {
    // Close trailing group at end - 1 to avoid upstream out-of-bounds read at lines[end].
    close_group(static_cast<int>(lines[end - 1].y));
  }
  if (settings.perspective > 3u) return;
  auto step_axis = [](std::uint16_t raw, int& prev, bool& var, bool& inc) {
    const int cur = static_cast<int>(static_cast<std::int16_t>(raw));
    if (prev > 0 && cur > 0 && cur != prev) {
      if (!var) {
        var = true;
        inc = cur > prev;
      } else if (inc != (cur > prev)) {
        return false;
      }
    }
    prev = cur;
    return true;
  };
  for (int i = 0; i < groups.count; ++i) {
    int a_prev = -1, b_prev = -1, c_prev = -1, d_prev = -1;
    bool a_var = false, b_var = false, c_var = false, d_var = false;
    bool a_inc = false, b_inc = false, c_inc = false, d_inc = false;
    for (int y = groups.startLerpLine[i]; y <= groups.endLerpLine[i]; ++y) {
      const auto& m = lines[static_cast<std::size_t>(y)].io.mode7;
      // Check d != dPrev instead of upstream's d != bPrev typo at mode7hd.cpp:82.
      if (!step_axis(m.a, a_prev, a_var, a_inc) || !step_axis(m.b, b_prev, b_var, b_inc) ||
          !step_axis(m.c, c_prev, c_var, c_inc) || !step_axis(m.d, d_prev, d_var, d_inc)) {
        groups.startLerpLine[i] = -1;
        groups.endLerpLine[i] = -1;
        break;
      }
    }
  }
}

HdMode7LerpLines resolve_mode7_lerp_lines(std::span<const HdMode7LineState> lines,
                                          std::uint32_t y, const HdMode7Settings& settings,
                                          const HdMode7LineGroups& groups) {
  if (lines.empty() || lines.size() > static_cast<std::size_t>(kMode7ScanlineCount) ||
      static_cast<std::size_t>(y) >= lines.size()) {
    return {-1, -1};
  }
  int y_a = -1;
  int y_b = -1;
  if (settings.perspective >= 1u && settings.perspective <= 6u && groups.count > 0 &&
      groups.count <= kMode7ScanlineCount) {
    for (int i = 0; i < groups.count; ++i) {
      if (groups.startLine[i] < 0 || groups.endLine[i] < groups.startLine[i] ||
          static_cast<std::size_t>(groups.endLine[i]) >= lines.size()) {
        break;
      }
      if (static_cast<int>(y) >= groups.startLine[i] && static_cast<int>(y) <= groups.endLine[i]) {
        if (groups.startLerpLine[i] >= 0 && groups.endLerpLine[i] >= groups.startLerpLine[i] &&
            static_cast<std::size_t>(groups.endLerpLine[i]) < lines.size()) {
          y_a = groups.startLerpLine[i];
          y_b = groups.endLerpLine[i];
        }
        break;
      }
    }
  }
  if (y_a == -1 || y_b == -1) {
    y_a = static_cast<int>(y);
    y_b = static_cast<int>(y);
    if (y_a > 1 && is_line_mode7(lines[static_cast<std::size_t>(y_a)])) --y_a;
    if (y_b < kMode7ScanlineCount - 1 && static_cast<std::size_t>(y_b + 1) < lines.size() &&
        is_line_mode7(lines[static_cast<std::size_t>(y_b)])) {
      ++y_b;
    }
  }
  return {y_a, y_b};
}

float lerp_mode7(float pa, float va, float pb, float vb, float pr) {
  // Return va when pa == pb so degenerate equal positions stay finite.
  if (va == vb || pr == pa || pa == pb) return va;
  if (pr == pb) return vb;
  return va + (vb - va) / (pb - pa) * (pr - pa);
}

std::uint16_t direct_color_mode7(std::uint32_t palette_index, std::uint32_t palette_color) {
  return static_cast<std::uint16_t>(
      ((palette_color << 2) & 0x001cu) + ((palette_index << 1) & 0x0002u) +
      ((palette_color << 4) & 0x0380u) + ((palette_index << 5) & 0x0040u) +
      ((palette_color << 7) & 0x6000u) + ((palette_index << 10) & 0x1000u));
}

bool sample_mode7_hd_coords(std::span<const HdMode7LineState> lines, std::uint32_t y,
                            HdMode7LerpLines lerp_lines, std::uint32_t eff_scale, int x,
                            std::uint32_t xs, std::uint32_t ys, HdMode7Coords& out_coords, std::uint32_t ws) {
  out_coords = {0, 0};
  if (ws > kHdMaxWidescreenExt || lines.empty() || lines.size() > static_cast<std::size_t>(kMode7ScanlineCount) ||
      static_cast<std::size_t>(y) >= lines.size() || lerp_lines.y_a < 0 || lerp_lines.y_b < 0 ||
      static_cast<std::size_t>(lerp_lines.y_a) >= lines.size() ||
      static_cast<std::size_t>(lerp_lines.y_b) >= lines.size() || eff_scale == 0u ||
      eff_scale > kMode7MaxEffScale || x < -static_cast<int>(ws) || x >= kMode7ScreenWidth + static_cast<int>(ws) ||
      xs >= eff_scale || ys >= eff_scale) {
    return false;
  }
  const auto& line = lines[y];
  const auto& line_a = lines[static_cast<std::size_t>(lerp_lines.y_a)];
  const auto& line_b = lines[static_cast<std::size_t>(lerp_lines.y_b)];
  auto s16f = [](std::uint16_t raw) { return static_cast<float>(static_cast<std::int16_t>(raw)); };
  auto s13 = [](std::uint16_t raw) {
    return ((static_cast<int>(raw) & 0x1fff) ^ 0x1000) - 0x1000;
  };
  const int hcenter = s13(line.io.mode7.x);
  const int vcenter = s13(line.io.mode7.y);
  const int hoffset = s13(line.io.mode7.hoffset);
  const int voffset = s13(line.io.mode7.voffset);
  int y_a = lerp_lines.y_a;
  int y_b = lerp_lines.y_b;
  if (line.io.mode7.vflip) {
    y_a = 255 - y_a;
    y_b = 255 - y_b;
  }
  const float scale_f = static_cast<float>(eff_scale);
  float yf = static_cast<float>(y) + static_cast<float>(ys) / scale_f - 0.5f;
  if (line.io.mode7.vflip) yf = 255.0f - yf;
  const float pa = static_cast<float>(y_a);
  const float pb = static_cast<float>(y_b);
  auto recip_lerp = [&](std::uint16_t raw_a, std::uint16_t raw_b) {
    const float va = s16f(raw_a);
    const float vb = s16f(raw_b);
    if (va == vb || yf == pa || pa == pb) return va;
    if (yf == pb) return vb;
    // Guard zero endpoints and zero/non-finite reciprocals against float-divide-by-zero UB.
    if (va == 0.0f || vb == 0.0f) return 0.0f;
    const float inv = lerp_mode7(pa, 1.0f / va, pb, 1.0f / vb, yf);
    if (inv == 0.0f || !std::isfinite(inv)) return 0.0f;
    const float res = 1.0f / inv;
    return std::isfinite(res) ? res : 0.0f;
  };
  const float a = recip_lerp(line_a.io.mode7.a, line_b.io.mode7.a);
  const float b = recip_lerp(line_a.io.mode7.b, line_b.io.mode7.b);
  const float c = recip_lerp(line_a.io.mode7.c, line_b.io.mode7.c);
  const float d = recip_lerp(line_a.io.mode7.d, line_b.io.mode7.d);
  const int ht = (hoffset - hcenter) % 1024;
  const float vty = static_cast<float>((voffset - vcenter) % 1024) + yf;
  const float origin_x = (a * static_cast<float>(ht)) + (b * vty) + static_cast<float>(hcenter * 256);
  const float origin_y = (c * static_cast<float>(ht)) + (d * vty) + static_cast<float>(vcenter * 256);
  float xf = static_cast<float>(x) + static_cast<float>(xs) / scale_f - 0.5f;
  if (line.io.mode7.hflip) xf = 255.0f - xf;
  auto to_int = [](float v) {
    // Guard NaN/Inf before clamp so float-to-int conversion stays UBSan-clean.
    if (!std::isfinite(v)) return 0;
    return static_cast<int>(std::clamp(v, -2147483520.0f, 2147483520.0f));
  };
  out_coords = {to_int((origin_x + a * xf) / 256.0f), to_int((origin_y + c * xf) / 256.0f)};
  return true;
}

bool sample_mode7_hd_texel(const HdMode7LineState& line, bool extbg, HdMode7Coords coords,
                           std::span<const std::uint16_t> vram,
                           std::span<const std::uint16_t> cgram, HdMode7Texel& out_texel) {
  out_texel = {};
  if (vram.size() < kMode7VramWords || cgram.size() < kMode7CgramWords ||
      line.io.mode7.repeat > 3u) {
    return false;
  }
  const bool out_of_bounds = ((coords.x | coords.y) & ~1023) != 0;
  const std::size_t tile_addr =
      static_cast<std::size_t>(((coords.y >> 3) & 127) * 128 + ((coords.x >> 3) & 127));
  const std::uint8_t tile = (line.io.mode7.repeat == 3u && out_of_bounds)
                                ? 0u
                                : static_cast<std::uint8_t>(vram[tile_addr] & 0xffu);
  const std::size_t palette_addr =
      static_cast<std::size_t>((((coords.y & 7) << 3) + (coords.x & 7)) +
                               (static_cast<int>(tile) << 6));
  std::uint8_t palette = (line.io.mode7.repeat == 2u && out_of_bounds)
                             ? 0u
                             : static_cast<std::uint8_t>((vram[palette_addr] >> 8) & 0xffu);
  std::uint8_t priority = 0;
  if (!extbg) {
    priority = line.io.bg1.priority[0];
  } else {
    priority = line.io.bg2.priority[(palette >> 7) & 1u];
    palette &= 0x7fu;
  }
  const bool skip = (palette == 0u);
  std::uint16_t color = 0;
  if (!skip) {
    color = (line.io.col.directColor && !extbg)
                ? direct_color_mode7(0u, palette)
                : static_cast<std::uint16_t>(cgram[palette] & 0x7fffu);
  }
  out_texel = {skip, tile, palette, priority, color};
  return true;
}

bool should_render_mode7_hd(const HdMode7LineState& line, bool extbg,
                            const HdMode7Settings& settings) {
  if (settings.scale == 0u || settings.scale > kMode7MaxScale || settings.mosaic > 2u) return false;
  const auto& bg = extbg ? line.io.bg2 : line.io.bg1;
  return settings.mosaic != 0u || !bg.mosaicEnable || line.io.mosaic.size <= 1u;
}

bool plot_mode7_hd(std::span<HdPixel> target, std::uint32_t scale, int x, HdPixel pixel,
                   bool hires, bool subpixel, bool interlace, bool field, std::uint32_t ws) {
  if (ws > kHdMaxWidescreenExt || scale == 0u || scale > kMode7MaxScale ||
      x < -static_cast<int>(ws) || x >= kMode7ScreenWidth + static_cast<int>(ws)) return false;
  const std::size_t stride =
      (static_cast<std::size_t>(kMode7ScreenWidth) + 2u * static_cast<std::size_t>(ws)) * scale;
  if (target.size() < stride * scale) return false;
  const int s = static_cast<int>(scale);
  const int split = s / 2 + ((((s & 1) == 1) && ((x & 1) == 1)) ? 1 : 0);
  const int xss = (hires && subpixel) ? split : 0, xsm = (hires && !subpixel) ? split : s;
  const int ys = (interlace && field) ? (s / 2) : 0, ysm = (interlace && !field) ? (s / 2) : s;
  // Guard empty sub-ranges at scale == 1 to avoid out-of-bounds read past x == 255.
  if (xss >= xsm || ys >= ysm) return true;
  const std::size_t xbase = static_cast<std::size_t>(x + static_cast<int>(ws)) * scale;
  if (pixel.priority > target[static_cast<std::size_t>(ys) * stride + xbase + static_cast<std::size_t>(xss)].priority) {
    for (int yst = ys; yst < ysm; ++yst) {
      const std::size_t row = static_cast<std::size_t>(yst) * stride + xbase;
      for (int xs = xss; xs < xsm; ++xs) target[row + static_cast<std::size_t>(xs)] = pixel;
    }
  }
  return true;
}

bool render_mode7_hd_line(std::span<const HdMode7LineState> lines, std::uint32_t y, bool extbg,
                          const HdMode7Settings& settings, const HdMode7LineGroups& groups,
                          const HdMode7RenderBuffers& buffers, const HdMode7WsOptions& ws_opts) {
  if (ws_opts.ws > kHdMaxWidescreenExt || lines.empty() || lines.size() > static_cast<std::size_t>(kMode7ScanlineCount) ||
      static_cast<std::size_t>(y) >= lines.size() || settings.scale == 0u || settings.scale > kMode7MaxScale ||
      settings.supersample == 0u || settings.supersample > kMode7MaxScale ||
      settings.scale * settings.supersample > kMode7MaxEffScale || settings.mosaic > 2u) return false;
  const auto& line = lines[y];
  const std::uint32_t ws = ws_opts.ws;
  const std::size_t width = static_cast<std::size_t>(kMode7ScreenWidth) + 2u * static_cast<std::size_t>(ws);
  const std::size_t row_stride = width * settings.scale, hd_pixels = row_stride * settings.scale;
  if (!should_render_mode7_hd(line, extbg, settings) || line.io.mode7.repeat > 3u ||
      buffers.vram.size() < kMode7VramWords || buffers.cgram.size() < kMode7CgramWords ||
      buffers.luma.size() < kMode7LumaTableSize ||
      (!buffers.window_above.empty() && buffers.window_above.size() < width) ||
      (!buffers.window_below.empty() && buffers.window_below.size() < width) ||
      buffers.above.size() < hd_pixels || buffers.below.size() < hd_pixels) return false;
  const auto& bg = extbg ? line.io.bg2 : line.io.bg1;
  const std::uint8_t source = extbg ? HdSource::BG2 : HdSource::BG1;
  if (line.io.displayDisable || (!bg.aboveEnable && !bg.belowEnable)) return true;
  const bool mos_sing = bg.mosaicEnable && line.io.mosaic.size > 1u && settings.mosaic == 1u;
  const std::uint32_t samp_scale = mos_sing ? 1u : settings.supersample;
  const std::uint32_t eff_scale = mos_sing ? 1u : (settings.scale * samp_scale);
  const HdMode7LerpLines lerp_lines = resolve_mode7_lerp_lines(lines, y, settings, groups);
  if (lerp_lines.y_a < 0 || lerp_lines.y_b < 0) return false;
  std::vector<std::uint32_t> samp_tmp;
  if (samp_scale > 1u) samp_tmp.assign(row_stride * 4u, 0u);
  HdPixel pixel{};
  auto emit = [&](std::uint32_t ys_cur, std::size_t x_ws, std::uint32_t xs_cur, HdPixel px,
                  bool skip, bool do_above, bool do_below) {
    const std::size_t out_idx = static_cast<std::size_t>(ys_cur / samp_scale) * row_stride +
                                x_ws * settings.scale + static_cast<std::size_t>(xs_cur / samp_scale);
    if (!skip && do_above && (!extbg || px.priority > buffers.above[out_idx].priority)) buffers.above[out_idx] = px;
    if (!skip && do_below && (!extbg || px.priority > buffers.below[out_idx].priority)) buffers.below[out_idx] = px;
  };
  const int x_min = -static_cast<int>(ws);
  const int x_max = kMode7ScreenWidth + static_cast<int>(ws);
  int pixel_yp = std::numeric_limits<int>::min();
  for (std::uint32_t ys = 0; ys < eff_scale; ++ys) {
    int pixel_xp = std::numeric_limits<int>::min();
    for (int x = x_min; x < x_max; ++x) {
      const std::size_t x_ws = static_cast<std::size_t>(x - x_min);
      const bool do_above = bg.aboveEnable && (buffers.window_above.empty() ||
          !buffers.window_above[hd_win_x_ad(x, ws, ws_opts.igwin, ws_opts.igwinx, ws_opts.col_above_mask)]);
      const bool do_below = bg.belowEnable && (buffers.window_below.empty() ||
          !buffers.window_below[hd_win_x_ad(x, ws, ws_opts.igwin, ws_opts.igwinx, ws_opts.col_below_mask)]);
      for (std::uint32_t xs = 0; xs < eff_scale; ++xs) {
        HdMode7Coords coords{};
        if (!sample_mode7_hd_coords(lines, y, lerp_lines, eff_scale, x, xs, ys, coords, ws)) return false;
        bool skip = false;
        if (coords.x != pixel_xp || coords.y != pixel_yp) {
          HdMode7Texel texel{};
          if (!sample_mode7_hd_texel(line, extbg, coords, buffers.vram, buffers.cgram, texel)) return false;
          skip = texel.skip;
          if (!skip) {
            pixel = {source, texel.priority, buffers.luma[texel.color & 0x7fffu]};
            pixel_xp = coords.x; pixel_yp = coords.y;
          }
        }
        if (mos_sing) {
          // Guard !skip so transparent texels do not smear cached pixels across 1x mosaic blocks.
          if (!skip && do_above) plot_mode7_hd(buffers.above, settings.scale, x, pixel, false, false, false, false, ws);
          if (!skip && do_below) plot_mode7_hd(buffers.below, settings.scale, x, pixel, false, false, false, false, ws);
        } else if (samp_scale == 1u) {
          emit(ys, x_ws, xs, pixel, skip, do_above, do_below);
        } else {
          const std::size_t p = (x_ws * settings.scale + static_cast<std::size_t>(xs / samp_scale)) * 4u;
          samp_tmp[p + 0] += pixel.priority;
          samp_tmp[p + 1] += (pixel.color >> 16) & 0xffu;
          samp_tmp[p + 2] += (pixel.color >> 8) & 0xffu;
          samp_tmp[p + 3] += pixel.color & 0xffu;
          if ((ys + 1u) % samp_scale == 0u && (xs + 1u) % samp_scale == 0u) {
            const std::uint32_t denom = samp_scale * samp_scale;
            const std::uint8_t avg_prio = static_cast<std::uint8_t>(samp_tmp[p + 0] / denom);
            const std::uint32_t avg_color = ((samp_tmp[p + 1] / denom) << 16) |
                                            ((samp_tmp[p + 2] / denom) << 8) | (samp_tmp[p + 3] / denom);
            emit(ys, x_ws, xs, {source, avg_prio, avg_color}, skip, do_above, do_below);
            samp_tmp[p + 0] = samp_tmp[p + 1] = samp_tmp[p + 2] = samp_tmp[p + 3] = 0u;
          }
        }
      }
    }
  }
  return true;
}

}  // namespace snes2dhd
