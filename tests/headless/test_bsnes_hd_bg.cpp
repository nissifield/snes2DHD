// SPDX-License-Identifier: AGPL-3.0-or-later

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <vector>
#include "core/bsnes_hd_bg.hpp"

namespace {
using namespace snes2dhd;
bool check(bool cond, const char* msg) { if (!cond) std::cerr << "FAIL: " << msg << "\n"; return cond; }

struct Env {
  std::vector<std::uint16_t> vram = std::vector<std::uint16_t>(kHdVramWords, 0), cgram = std::vector<std::uint16_t>(kMode7CgramWords, 0);
  std::vector<std::uint32_t> luma = std::vector<std::uint32_t>(kMode7LumaTableSize, 0);
  std::vector<HdPixel> above, below;
  Env(std::uint32_t ws = 0, std::uint32_t sc = 1) { for (std::uint32_t i = 0; i < kMode7LumaTableSize; ++i) luma[i] = 0x100000u | i; resize(ws, sc); }
  void resize(std::uint32_t ws, std::uint32_t sc, HdPixel fill = {}) { const std::size_t n = (static_cast<std::size_t>(kMode7ScreenWidth) + 2u * ws) * sc * sc; above.assign(n, fill); below.assign(n, fill); }
  HdBgRenderBuffers bufs() { return {vram, cgram, luma, above, below}; }
  HdPixel at(const std::vector<HdPixel>& buf, int x, std::uint32_t ws, std::uint32_t sc, std::uint32_t sx = 0, std::uint32_t sy = 0) const {
    return buf[sy * (static_cast<std::size_t>(kMode7ScreenWidth) + 2u * ws) * sc + static_cast<std::size_t>(x + static_cast<int>(ws)) * sc + sx];
  }
  void row(std::uint32_t base, std::uint32_t r, std::uint8_t planes, const std::uint8_t px[8]) {
    for (std::uint32_t p = 0; p < planes; ++p) {
      std::uint16_t w = 0;
      for (int i = 0; i < 8; ++i) w |= static_cast<std::uint16_t>((((px[i] >> (2u * p)) & 1u) << (7 - i)) | (((px[i] >> (2u * p + 1u)) & 1u) << (15 - i)));
      vram[(base + r + p * 8u) & 0x7fffu] = w;
    }
  }
};

bool test_guards_and_early_exits() {
  Env e(64, 2);
  const HdPixel kSent{9, 9, 0x123456u}; e.resize(64, 2, kSent);
  auto same = [&] {
    return std::all_of(e.above.begin(), e.above.end(), [&](HdPixel p) { return p == kSent; }) &&
           std::all_of(e.below.begin(), e.below.end(), [&](HdPixel p) { return p == kSent; });
  };
  HdBgLineState line{}, l8{.bg_mode = 8};
  auto lb = line; lb.bg3.screen_size = 4; auto lm0 = line; lm0.mosaic_size = 0; auto lm17 = line; lm17.mosaic_size = 17;
  HdBgLayerState lay{.above_enable = true, .tile_mode = HdTileMode::BPP2, .priority = {2, 5}};
  auto s4 = lay; s4.screen_size = 4; auto t5 = lay; t5.tile_mode = 5; auto m4 = lay; m4.window.mask = 4;
  HdBgWsOptions ws{.ws_ext = 64}, w385{.ws_ext = 385}, w14{.ws_ext = 64, .ws_conf = 14};
  auto b = e.bufs(), sv = b, sc = b, sl = b, sa = b, sb = b;
  sv.vram = sv.vram.first(kHdVramWords - 1); sc.cgram = sc.cgram.first(kMode7CgramWords - 1);
  sl.luma = sl.luma.first(kMode7LumaTableSize - 1); sa.above = sa.above.first(sa.above.size() - 1); sb.below = sb.below.first(sb.below.size() - 1);
  auto fail = [&](HdBgLineState l, HdBgLayerState g, std::uint8_t s, std::uint32_t k, HdBgWsOptions o, HdBgRenderBuffers r) { return !render_hd_bg_line(l, g, s, k, o, r) && same(); };
  if (!check(fail(line, lay, 0, 0, ws, b) && fail(line, lay, 0, 11, ws, b) && fail(line, lay, 4, 2, ws, b) &&
             fail(l8, lay, 0, 2, ws, b) && fail(lb, lay, 0, 2, ws, b) && fail(lm0, lay, 0, 2, ws, b) &&
             fail(lm17, lay, 0, 2, ws, b) && fail(line, s4, 0, 2, ws, b) && fail(line, t5, 0, 2, ws, b) &&
             fail(line, m4, 0, 2, ws, b) && fail(line, lay, 0, 2, w385, b) && fail(line, lay, 0, 2, ws, sv) &&
             fail(line, lay, 0, 2, ws, sc) && fail(line, lay, 0, 2, ws, sl) && fail(line, lay, 0, 2, ws, sa) &&
             fail(line, lay, 0, 2, ws, sb), "guards")) return false;
  auto no = lay; no.above_enable = false; auto m7 = lay; m7.tile_mode = HdTileMode::Mode7; auto in = lay; in.tile_mode = HdTileMode::Inactive;
  return check(render_hd_bg_line(line, no, 0, 2, ws, b) && render_hd_bg_line(line, m7, 0, 2, ws, b) &&
               render_hd_bg_line(line, in, 0, 2, ws, b) && render_hd_bg_line(line, lay, 0, 2, w14, b) && same(), "early");
}

bool test_planar_flips_and_wrap() {
  Env e;
  const std::uint8_t p2[8] = {0, 1, 2, 3, 0, 3, 2, 1}, p2y[8] = {0, 3, 1, 2, 0, 1, 3, 2}, p4[8] = {0, 5, 10, 15, 0, 0, 0, 0}, p8[8] = {0, 0xa5u, 0xffu, 0, 0, 0, 0, 0};
  e.row(0x7ff8u, 1, 1, p2); e.row(0x7ff8u, 6, 1, p2y);  // BPP2 tile 0x0fff (+8/16/24 wrap)
  e.vram[0] = (2u << 10u) | 0x03ffu; e.vram[1] = 0xe000u | (2u << 10u) | 0x03ffu;
  e.cgram[41] = 0x1111u; e.cgram[42] = 0x2222u; e.cgram[43] = 0x3333u;
  HdBgLayerState lay{.tiledata_address = 0x6000u, .above_enable = true, .below_enable = true, .tile_mode = HdTileMode::BPP2, .priority = {3, 7}};
  if (!check(render_hd_bg_line({.y = 1, .bg_mode = 0}, lay, HdSource::BG2, 1, {}, e.bufs()) && e.above[0] == HdPixel{} &&
             e.above[1] == HdPixel{HdSource::BG2, 3, 0x101111u} && e.below[1] == e.above[1] && e.above[3] == HdPixel{HdSource::BG2, 3, 0x103333u} &&
             e.above[8] == HdPixel{HdSource::BG2, 7, 0x102222u} && e.above[11] == HdPixel{} && e.above[14] == HdPixel{HdSource::BG2, 7, 0x103333u} && e.above[15] == HdPixel{}, "bpp2")) return false;
  e.resize(0, 1); e.row(0x7ff0u, 2, 2, p4); e.vram[0] = (3u << 10u) | 0x01ffu;  // BPP4 tile 0x07ff (+16/24 wrap)
  e.cgram[53] = 0x0405u; e.cgram[63] = 0x040fu; lay.tile_mode = HdTileMode::BPP4; lay.below_enable = false;
  if (!check(render_hd_bg_line({.y = 2, .bg_mode = 1}, lay, HdSource::BG1, 1, {}, e.bufs()) && e.above[0] == HdPixel{} &&
             e.above[1] == HdPixel{HdSource::BG1, 3, 0x100405u} && e.above[3] == HdPixel{HdSource::BG1, 3, 0x10040fu}, "bpp4")) return false;
  e.resize(0, 1); e.row(0x0800u, 0, 4, p8); e.vram[0] = 0x0040u; e.cgram[0xa5] = 0x1234u; e.cgram[0xff] = 0x5678u;
  lay.tiledata_address = 0; lay.tile_mode = HdTileMode::BPP8;
  return check(render_hd_bg_line({.y = 0, .bg_mode = 3}, lay, HdSource::BG1, 1, {}, e.bufs()) &&
               e.above[1] == HdPixel{HdSource::BG1, 3, 0x101234u} && e.above[2] == HdPixel{HdSource::BG1, 3, 0x105678u}, "bpp8");
}

bool test_16x16_ws_crop_and_windows() {
  Env e;
  const std::uint8_t px[8] = {0xb3u, 0, 0, 0, 0, 0, 0, 0}, solid[8] = {1, 1, 1, 1, 1, 1, 1, 1};
  const std::uint8_t ac0[8] = {2, 2, 2, 2, 2, 2, 2, 2}, ac1[8] = {2, 2, 2, 1, 2, 0, 2, 2}, atr[8] = {2, 2, 2, 2, 2, 2, 2, 0};
  e.row(33u * 32u, 0, 4, px); e.vram[0x1000u] = (5u << 10u) | 16u; e.cgram[0xb3] = 0x0123u;
  HdBgLayerState lay{.screen_size = 3, .screen_address = 0x0400u, .tile_size = true, .hoffset = 512, .voffset = 512, .above_enable = true, .tile_mode = HdTileMode::BPP8, .priority = {4, 6}};
  const std::uint32_t dc = e.luma[direct_color_mode7(5u, 0xb3u) & 0x7fffu];
  if (!check(render_hd_bg_line({.y = 8, .bg_mode = 3, .direct_color = true}, lay, HdSource::BG1, 1, {}, e.bufs()) &&
             e.above[0] == HdPixel{} && e.above[8] == HdPixel{HdSource::BG1, 4, dc}, "16x16/64x64/direct")) return false;
  e.resize(0, 1);
  if (!check(render_hd_bg_line({.y = 8, .bg_mode = 3, .direct_color = true}, lay, HdSource::BG2, 1, {}, e.bufs()) && e.above[8] == HdPixel{HdSource::BG2, 4, 0x100123u}, "direct bg1")) return false;
  e.resize(64, 2); e.row(0x1010u, 0, 1, solid); e.row(0x1018u, 0, 1, ac0); e.row(0x1020u, 0, 1, ac1); e.row(0x1028u, 0, 1, atr);
  for (std::uint32_t i = 0; i < 32u; ++i) e.vram[i] = 2u;
  e.cgram[1] = 0x07e0u; e.cgram[2] = 0u;
  lay = {.tiledata_address = 0x1000u, .above_enable = true, .below_enable = true, .tile_mode = HdTileMode::BPP2, .priority = {2, 5}};
  if (!check(render_hd_bg_line({.y = 0, .bg_mode = 1}, lay, HdSource::BG1, 2, {.ws_ext = 64, .ws_conf = 1}, e.bufs()) &&
             e.at(e.above, -64, 64, 2, 0, 0) == HdPixel{HdSource::BG1, 2, 0x1007e0u} && e.at(e.above, -64, 64, 2, 1, 1) == HdPixel{HdSource::BG1, 2, 0x1007e0u} &&
             e.at(e.above, 319, 64, 2, 1, 1) == HdPixel{HdSource::BG1, 2, 0x1007e0u}, "ws wings")) return false;
  e.resize(64, 1); lay.hoffset = 3;
  if (!check(render_hd_bg_line({.y = 0, .bg_mode = 1}, lay, HdSource::BG1, 1, {.ws_ext = 64, .ws_conf = 12}, e.bufs()) &&
             e.at(e.above, 7, 64, 1) == HdPixel{} && e.at(e.above, 8, 64, 1).priority == 2 && e.at(e.above, 247, 64, 1).priority == 2 && e.at(e.above, 248, 64, 1) == HdPixel{}, "ws12")) return false;
  e.resize(64, 1); lay.hoffset = 0; e.vram[0] = 3u; e.vram[1] = 4u; e.vram[30] = 3u; e.vram[31] = 3u;
  if (!check(render_hd_bg_line({.y = 0, .bg_mode = 1}, lay, HdSource::BG1, 1, {.ws_ext = 64, .ws_conf = 13}, e.bufs()) &&
             e.at(e.above, 0, 64, 1) == HdPixel{} && e.at(e.above, 10, 64, 1) == HdPixel{} && e.at(e.above, 11, 64, 1).priority == 2 &&
             e.at(e.above, 12, 64, 1).priority == 2 && e.at(e.above, 247, 64, 1).priority == 2 && e.at(e.above, 248, 64, 1) == HdPixel{}, "autoCrop")) return false;
  e.resize(64, 1); e.vram[0] = 5u;
  if (!check(render_hd_bg_line({.y = 0, .bg_mode = 1}, lay, HdSource::BG1, 1, {.ws_ext = 64, .ws_conf = 13}, e.bufs()) &&
             e.at(e.above, 6, 64, 1) == HdPixel{} && e.at(e.above, 8, 64, 1).priority == 2, "autoCrop transp")) return false;
  e.resize(64, 1); for (std::uint32_t i = 0; i < 32u; ++i) e.vram[i] = 2u;
  lay.window = {.one_enable = true}; lay.window_above_enable = true; lay.window_below_enable = false;
  if (!check(render_hd_bg_line({.y = 0, .bg_mode = 1, .win_one_left = 64, .win_one_right = 192}, lay, HdSource::BG1, 1, {.ws_ext = 64, .strwin = true}, e.bufs()) &&
             e.at(e.above, -1, 64, 1).priority == 2 && e.at(e.above, 0, 64, 1) == HdPixel{} && e.at(e.below, 0, 64, 1).priority == 2 &&
             e.at(e.above, 256, 64, 1) == HdPixel{} && e.at(e.above, 257, 64, 1).priority == 2, "strwin")) return false;
  e.resize(64, 1); lay.window_below_enable = true;
  return check(render_hd_bg_line({.y = 0, .bg_mode = 1, .win_one_left = 10, .win_one_right = 30}, lay, HdSource::BG1, 1,
                                 {.ws_ext = 64, .igwin = 1, .igwinx = 20, .col_above_mask = 2, .col_below_mask = 0}, e.bufs()) &&
               e.at(e.above, 50, 64, 1) == HdPixel{} && e.at(e.below, 50, 64, 1).priority == 2 && e.at(e.below, 20, 64, 1) == HdPixel{}, "igwin");
}

bool test_offset_per_tile() {
  Env e;
  for (std::uint8_t c = 1; c <= 5; ++c) {
    const std::uint8_t s[8] = {c, c, c, c, c, c, c, c};
    e.row(0x2000u + static_cast<std::uint32_t>(c) * 16u, 0, 2, s); e.cgram[c] = static_cast<std::uint16_t>(0x0111u * c);
  }
  e.vram[0] = 1u; e.vram[1] = 2u; e.vram[2] = 2u; e.vram[2u * 32u + 3u] = 3u; e.vram[3u * 32u + 4u] = 4u;
  e.vram[0x0800u] = 0x2000u | 16u; e.vram[0x0820u] = 0x2000u | 16u; e.vram[0x0801u] = 0x4000u | 16u; e.vram[0x0821u] = 0x4000u | 24u;
  HdBgLayerState lay{.tiledata_address = 0x2000u, .above_enable = true, .tile_mode = HdTileMode::BPP4, .priority = {2, 5}};
  HdBgLineState line{.y = 0, .bg_mode = 2}; line.bg3.screen_address = 0x0800u;
  if (!check(render_hd_bg_line(line, lay, HdSource::BG1, 1, {}, e.bufs()) && e.above[0] == HdPixel{HdSource::BG1, 2, 0x100111u} &&
             e.above[8] == HdPixel{HdSource::BG1, 2, 0x100333u} && e.above[16] == HdPixel{HdSource::BG1, 2, 0x100222u}, "opt mode2 bg1")) return false;
  e.resize(0, 1);
  if (!check(render_hd_bg_line(line, lay, HdSource::BG2, 1, {}, e.bufs()) && e.above[0] == HdPixel{HdSource::BG2, 2, 0x100111u} &&
             e.above[8] == HdPixel{HdSource::BG2, 2, 0x100222u} && e.above[16] == HdPixel{HdSource::BG2, 2, 0x100444u}, "opt mode2 bg2")) return false;
  e.resize(0, 1); line.bg_mode = 4; e.vram[3] = 3u; e.vram[3u * 32u + 2u] = 4u; e.vram[0x0801u] = 0x8000u | 0x2000u | 24u;
  if (!check(render_hd_bg_line(line, lay, HdSource::BG1, 1, {}, e.bufs()) && e.above[0] == HdPixel{HdSource::BG1, 2, 0x100111u} &&
             e.above[8] == HdPixel{HdSource::BG1, 2, 0x100333u} && e.above[16] == HdPixel{HdSource::BG1, 2, 0x100444u}, "opt mode4")) return false;
  e.resize(0, 2); line.bg_mode = 6;
  e.vram[0x0800u] = 0x2000u | 32u; e.vram[0x0820u] = 0x2000u | 16u; e.vram[0x0801u] = 0u; e.vram[0x0821u] = 0u;
  e.vram[1] = 1u; e.vram[2u * 32u + 2u] = 2u; e.vram[2u * 32u + 3u] = 4u;
  return check(render_hd_bg_line(line, lay, HdSource::BG1, 2, {}, e.bufs()) &&
               e.at(e.above, 0, 0, 2, 0, 0) == HdPixel{HdSource::BG1, 2, 0x100111u} && e.at(e.above, 4, 0, 2, 0, 0) == HdPixel{HdSource::BG1, 2, 0x100333u} &&
               e.at(e.above, 8, 0, 2, 0, 0) == HdPixel{HdSource::BG1, 2, 0x100444u} && e.at(e.above, 12, 0, 2, 0, 0) == HdPixel{HdSource::BG1, 2, 0x100222u}, "opt mode6");
}

bool test_mosaic() {
  Env e; e.cgram[1] = 0x0111u; e.cgram[2] = 0x0222u; e.cgram[3] = 0x0333u;
  const std::uint8_t r3a[8] = {1, 2, 3, 0, 2, 3, 1, 0}, r3b[8] = {0, 3, 3, 3, 3, 0, 0, 0}, decoy[8] = {3, 3, 3, 3, 3, 3, 3, 3}, r6[8] = {1, 2, 3, 3, 2, 1, 1, 1};
  e.row(0x1008u, 3, 1, r3a); e.row(0x1008u, 5, 1, decoy); e.row(0x1010u, 3, 1, r3b);
  e.row(0x1018u, 6, 1, r6); e.row(0x1018u, 0, 1, decoy); e.row(0x1020u, 1, 1, decoy);
  e.vram[0] = 1u; e.vram[1] = 2u; e.vram[32] = 3u; e.vram[64] = 4u;
  HdBgLayerState lay{.tiledata_address = 0x1000u, .above_enable = true, .tile_mode = HdTileMode::BPP2, .priority = {2, 5}, .mosaic_enable = true};
  if (!check(render_hd_bg_line({.y = 5, .bg_mode = 1, .mosaic_size = 4, .mosaic_counter = 2}, lay, HdSource::BG1, 1, {}, e.bufs()) &&
             e.above[0] == HdPixel{HdSource::BG1, 2, 0x100111u} && e.above[3] == HdPixel{HdSource::BG1, 2, 0x100111u} &&
             e.above[4] == HdPixel{HdSource::BG1, 2, 0x100222u} && e.above[7] == HdPixel{HdSource::BG1, 2, 0x100222u} &&
             e.above[8] == HdPixel{} && e.above[11] == HdPixel{} &&
             e.above[12] == HdPixel{HdSource::BG1, 2, 0x100333u} && e.above[15] == HdPixel{HdSource::BG1, 2, 0x100333u}, "mosaic hv")) return false;
  e.resize(0, 2);
  return check(render_hd_bg_line({.y = 10, .bg_mode = 5, .interlace = true, .field = true, .mosaic_size = 4, .mosaic_counter = 2}, lay, HdSource::BG1, 2, {}, e.bufs()) &&
               e.at(e.above, 0, 0, 2, 0, 0) == HdPixel{} && e.at(e.above, 0, 0, 2, 0, 1) == HdPixel{HdSource::BG1, 2, 0x100111u} &&
               e.at(e.above, 1, 0, 2, 1, 1) == HdPixel{HdSource::BG1, 2, 0x100111u} && e.at(e.above, 2, 0, 2, 0, 1) == HdPixel{HdSource::BG1, 2, 0x100222u}, "mosaic hires interlace");
}

bool test_hires_interlace_and_line_hires() {
  Env e(16, 2);
  for (std::uint8_t c = 1; c <= 4; ++c) e.cgram[c] = static_cast<std::uint16_t>(0x0111u * c);
  const std::uint8_t pos0[8] = {3, 4, 0, 0, 0, 0, 0, 0}, pos1[8] = {2, 1, 0, 0, 0, 0, 0, 0}, neg0[8] = {0, 0, 0, 0, 0, 0, 1, 2}, solid[8] = {1, 1, 1, 1, 1, 1, 1, 1};
  e.row(0x1010u, 0, 2, pos0); e.row(0x1010u, 1, 2, pos1); e.row(0x1030u, 0, 2, neg0); e.row(0x1040u, 0, 2, solid);
  e.vram[0] = 1u; e.vram[31] = 2u;
  HdBgLayerState lay{.tiledata_address = 0x1000u, .above_enable = true, .below_enable = true, .tile_mode = HdTileMode::BPP4, .priority = {2, 6}};
  if (!check(render_hd_bg_line({.y = 0, .bg_mode = 5}, lay, HdSource::BG1, 2, {.ws_ext = 16, .ws_conf = 1}, e.bufs()) &&
             e.at(e.above, -1, 16, 2, 0, 0) == HdPixel{HdSource::BG1, 2, 0x100111u} && e.at(e.above, -1, 16, 2, 1, 0) == HdPixel{HdSource::BG1, 2, 0x100222u} &&
             e.at(e.below, -1, 16, 2, 1, 0) == HdPixel{HdSource::BG1, 2, 0x100222u} &&
             e.at(e.above, 0, 16, 2, 0, 0) == HdPixel{HdSource::BG1, 2, 0x100333u} && e.at(e.above, 0, 16, 2, 1, 0) == HdPixel{HdSource::BG1, 2, 0x100444u}, "hires ws")) return false;
  e.resize(0, 4); lay.below_enable = false;
  if (!check(render_hd_bg_line({.y = 0, .bg_mode = 5, .interlace = true, .field = false}, lay, HdSource::BG1, 4, {}, e.bufs()) &&
             e.at(e.above, 0, 0, 4, 0, 0) == HdPixel{HdSource::BG1, 2, 0x100333u} && e.at(e.above, 0, 0, 4, 0, 1) == HdPixel{HdSource::BG1, 2, 0x100333u} &&
             e.at(e.above, 0, 0, 4, 0, 2) == HdPixel{} && e.at(e.above, 0, 0, 4, 0, 3) == HdPixel{} &&
             render_hd_bg_line({.y = 0, .bg_mode = 5, .interlace = true, .field = true}, lay, HdSource::BG1, 4, {}, e.bufs()) &&
             e.at(e.above, 0, 0, 4, 0, 0) == HdPixel{HdSource::BG1, 2, 0x100333u} &&
             e.at(e.above, 0, 0, 4, 0, 2) == HdPixel{HdSource::BG1, 2, 0x100222u} && e.at(e.above, 0, 0, 4, 0, 3) == HdPixel{HdSource::BG1, 2, 0x100222u}, "interlace")) return false;
  e.resize(0, 2); e.vram[0] = 0x2000u | 4u; e.vram[1] = 0x2000u | 4u;
  lay.window = {.one_enable = true}; lay.window_above_enable = true; lay.window_below_enable = false;
  return check(render_hd_bg_line({.y = 0, .bg_mode = 1, .win_one_left = 8, .win_one_right = 15, .line_hires = true}, lay, HdSource::BG1, 2, {}, e.bufs()) &&
               e.at(e.above, 0, 0, 2, 1, 0) == HdPixel{HdSource::BG1, 6, 0x100111u} && e.at(e.below, 0, 0, 2, 1, 0) == HdPixel{HdSource::BG1, 6, 0x100111u} &&
               e.at(e.above, 0, 0, 2, 0, 0) == HdPixel{HdSource::BG1, 2, 0x100111u} && e.at(e.below, 0, 0, 2, 0, 0) == HdPixel{HdSource::BG1, 2, 0x100111u} &&
               e.at(e.above, 8, 0, 2, 0, 0) == HdPixel{} && e.at(e.above, 8, 0, 2, 1, 0) == HdPixel{} &&
               e.at(e.below, 8, 0, 2, 0, 0) == HdPixel{} && e.at(e.below, 8, 0, 2, 1, 0) == HdPixel{}, "line_hires");
}
}  // namespace
int main() {
  if (!test_guards_and_early_exits() || !test_planar_flips_and_wrap() || !test_16x16_ws_crop_and_windows() ||
      !test_offset_per_tile() || !test_mosaic() || !test_hires_interlace_and_line_hires()) return 1;
  std::cout << "bsnes_hd_bg: base=ok opt_mosaic_hires=ok\n"; return 0;
}
