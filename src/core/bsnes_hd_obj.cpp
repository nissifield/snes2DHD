//license: GPLv3
//started: 2004-10-14
// Modified for snes2DHD on 2026-11-28: adapted from bsnes-hd
// (https://github.com/DerKoun/bsnes-hd, commit fc26b25ea236f0f877f0265d2a2c37dfd93dfde9,
// bsnes/sfc/ppu-fast/object.cpp and bsnes/sfc/ppu-fast/ppu.hpp).
// Copyright (c) 2004-2021 Near, DerKoun.
// Released under GNU General Public License v3.0 (combined under GPLv3 §13 / AGPLv3 §13).

#include "core/bsnes_hd_obj.hpp"

namespace snes2dhd {
namespace {
using u8 = std::uint8_t; using u16 = std::uint16_t; using u32 = std::uint32_t;
struct ObjItem { bool valid = false; u8 index = 0, width = 0, height = 0; };
struct ObjTile { bool valid = false; u16 x = 0; u8 priority = 0, palette = 0; bool hflip = false; u32 data = 0; };
}  // namespace

bool render_hd_obj_line(const HdObjLineState& state, u32 scale,
                        const HdObjWsOptions& opts, const HdObjRenderBuffers& buffers) {
  if (scale == 0u || scale > kMode7MaxScale || opts.ws_ext > kHdMaxWidescreenExt || opts.wsobj > 3u ||
      opts.item_limit == 0u || opts.item_limit > 128u || opts.tile_limit == 0u || opts.tile_limit > 128u ||
      state.y > 255u || state.base_size > 7u || state.nameselect > 3u || state.first > 127u ||
      state.window.mask > 3u || buffers.objects.size() != 128u || buffers.vram.size() < 32768u ||
      buffers.cgram.size() < 256u || buffers.luma.size() < kMode7LumaTableSize) return false;
  const std::size_t width = static_cast<std::size_t>(kMode7ScreenWidth) + 2u * static_cast<std::size_t>(opts.ws_ext);
  const std::size_t hd_pixels = width * static_cast<std::size_t>(scale) * static_cast<std::size_t>(scale);
  if (buffers.above.size() < hd_pixels || buffers.below.size() < hd_pixels) return false;
  if ((!state.above_enable && !state.below_enable) || opts.wsobj == 2u) return true;

  const u32 eff_wsobj = opts.ws_override ? 3u : opts.wsobj;
  std::array<bool, 1024> win_above{}, win_below{};
  auto win = [&](bool en, std::span<bool> out) {
    return render_hd_layer_window(state.window, en, state.win_one_left, state.win_one_right,
                                  state.win_two_left, state.win_two_right, opts.ws_ext, opts.strwin, out);
  };
  if (!win(state.window_above_enable, win_above) || !win(state.window_below_enable, win_below)) return false;

  std::array<ObjItem, 128> items{};
  std::array<ObjTile, 128> tiles{};
  u32 item_count = 0, tile_count = 0;
  static constexpr u8 kSmallW[8] = {8, 8, 8, 16, 16, 32, 16, 16}, kSmallH[8] = {8, 8, 8, 16, 16, 32, 32, 32};
  static constexpr u8 kLargeW[8] = {16, 32, 64, 32, 64, 64, 32, 32}, kLargeH[8] = {16, 32, 64, 32, 64, 64, 64, 32};
  for (u32 n = 0; n < 128u; ++n) {
    const u8 idx = static_cast<u8>((state.first + n) & 127u);
    const HdOamObject& obj = buffers.objects[idx];
    const u8 w = obj.size ? kLargeW[state.base_size] : kSmallW[state.base_size];
    u8 h = obj.size ? kLargeH[state.base_size] : kSmallH[state.base_size];
    if (!obj.size && state.interlace && state.base_size >= 6u) h = 16u;  // hardware quirk
    const u32 ox = obj.x & 511u;
    if ((eff_wsobj == 0u || eff_wsobj == 3u) && ox > 256u && ox + w - 1u < 512u) continue;
    const u32 eff_h = h >> (state.interlace ? 1u : 0u), oy = obj.y;
    if ((state.y >= oy && state.y < oy + eff_h) || (oy + eff_h >= 256u && state.y < ((oy + eff_h) & 255u))) {
      if (item_count++ >= opts.item_limit) break;
      items[item_count - 1u] = {true, idx, w, h};
    }
  }
  for (u32 rn = opts.item_limit; rn-- > 0u;) {
    const ObjItem& item = items[rn];
    if (!item.valid) continue;
    const HdOamObject& obj = buffers.objects[item.index];
    const u32 tile_width = static_cast<u32>(item.width) >> 3u, x = obj.x & 511u;
    int y = static_cast<int>((state.y - obj.y) & 0xffu);
    if (state.interlace) y <<= 1;
    if (obj.vflip) {
      const int iw = item.width, ih = item.height;
      y = (iw == ih) ? (ih - 1 - y) : (y < iw ? (iw - 1 - y) : (iw + (iw - 1) - (y - iw)));
    }
    if (state.interlace) y = !obj.vflip ? (y + (state.field ? 1 : 0)) : (y - (state.field ? 1 : 0));
    const u32 uy = static_cast<u32>(y) & 255u;
    const u16 td_addr = static_cast<u16>(state.tiledata_address + (obj.nameselect ? ((1u + state.nameselect) << 12u) : 0u));
    const u32 char_x = obj.character & 15u, char_y = (((static_cast<u32>(obj.character) >> 4u) + (uy >> 3u)) & 15u) << 4u;
    for (u32 tx = 0; tx < tile_width; ++tx) {
      const u32 mirror_x = !obj.hflip ? tx : (tile_width - 1u - tx);
      const u32 addr = ((static_cast<u32>(td_addr) + ((char_y + ((char_x + mirror_x) & 15u)) << 4u)) & 0x7ff0u) + (uy & 7u);
      const u32 data = static_cast<u32>(buffers.vram[addr & 0x7fffu]) | (static_cast<u32>(buffers.vram[(addr + 8u) & 0x7fffu]) << 16u);
      if (tile_count++ >= opts.tile_limit) break;
      tiles[tile_count - 1u] = {true, static_cast<u16>((x + (tx << 3u)) & 511u), static_cast<u8>(obj.priority & 3u),
                                static_cast<u8>(128u + ((obj.palette & 7u) << 4u)), obj.hflip, data};
    }
  }
  if (buffers.out_range_over != nullptr) *buffers.out_range_over |= (item_count > opts.item_limit);
  if (buffers.out_time_over != nullptr) *buffers.out_time_over |= (tile_count > opts.tile_limit);

  std::array<u8, 512> palette{}, priority{};
  for (u32 n = 0; n < opts.tile_limit; ++n) {
    const ObjTile& tile = tiles[n];
    if (!tile.valid) continue;
    for (u32 px = 0; px < 8u; ++px) {
      const u32 tx = (tile.x + px) & 511u, shift = tile.hflip ? px : (7u - px);
      const u32 color = ((tile.data >> (shift + 0u)) & 1u) + ((tile.data >> (shift + 7u)) & 2u) +
                        ((tile.data >> (shift + 14u)) & 4u) + ((tile.data >> (shift + 21u)) & 8u);
      if (color != 0u) { palette[tx] = static_cast<u8>(tile.palette + color); priority[tx] = state.priority[tile.priority]; }
    }
  }
  const int wsl = -static_cast<int>(opts.ws_ext), wsr = kMode7ScreenWidth + static_cast<int>(opts.ws_ext);
  for (u32 x = 0; x < 512u; ++x) {
    if (priority[x] == 0u) continue;
    const int xc = x > 352u ? static_cast<int>(x) - 512 : static_cast<int>(x);
    if (xc < wsl || xc >= wsr || (eff_wsobj == 3u && (xc < 0 || xc >= kMode7ScreenWidth))) continue;
    const HdPixel px{palette[x] < 192u ? HdSource::OBJ1 : HdSource::OBJ2, priority[x],
                     buffers.luma[buffers.cgram[palette[x]] & 0x7fffu]};
    const bool above_ok = state.above_enable && !win_above[hd_win_x_ad(xc, opts.ws_ext, opts.igwin, opts.igwinx, opts.col_above_mask)];
    const bool below_ok = state.below_enable && !win_below[hd_win_x_ad(xc, opts.ws_ext, opts.igwin, opts.igwinx, opts.col_below_mask)];
    auto plot = [&](std::span<HdPixel> t, bool hi, bool sub) { plot_mode7_hd(t, scale, xc, px, hi, sub, state.display_interlace, state.field, opts.ws_ext); };
    if (state.line_hires) {
      if (above_ok) { plot(buffers.above, true, false); plot(buffers.above, true, true); plot(buffers.below, true, false); plot(buffers.below, true, true); }
    } else {
      if (above_ok) plot(buffers.above, false, false);
      if (below_ok) plot(buffers.below, false, false);
    }
  }
  return true;
}
}  // namespace snes2dhd
