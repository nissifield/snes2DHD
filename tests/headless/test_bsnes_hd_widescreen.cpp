// SPDX-License-Identifier: AGPL-3.0-or-later

#include <array>
#include <cstdint>
#include <iostream>
#include "core/bsnes_hd_widescreen.hpp"
#include "core/bsnes_hd_window.hpp"

namespace {
using namespace snes2dhd;
bool check(bool cond, const char* msg) { if (!cond) std::cerr << "FAIL: " << msg << "\n"; return cond; }

bool test_ws_ext_and_flags() {
  auto e = determine_hd_ws_ext;
  bool ok = check(e(0, false, false) == 0 && e(0, true, false) == 0 && e(4, false, false) == 0 && e(4, true, false) == 8 &&
                  e(64, false, false) == 64 && e(200, false, false) == 200 && e(1609, false, false) == 64 &&
                  e(1609, true, false) == 72 && e(1609, false, true) == 40 && e(1609, true, true) == 48 &&
                  e(403, false, false) == 16 && e(403, false, true) == 0 && e(300, false, false) == 0 &&
                  e(1600, true, true) == 0 && e(9901, false, false) == 384 && e(0xFFFFFFFFu, true, false) == 384, "ws_ext");
  for (std::uint32_t m = 0; m < 3; ++m)
    for (int g : {-1, 0, 1}) ok = ok && check(hd_ws_override(m, g) == (m == 1u && g < 1), "ws_override");
  for (std::uint32_t c = 0; c < 3; ++c)
    for (bool ov : {false, true}) ok = ok && check(hd_ws_bg_col(c, ov) == (c == 2u || (c == 1u && ov)), "ws_bg_col");
  return ok;
}

bool test_igwin_and_bg_ws() {
  for (std::uint32_t ig = 0; ig < 4; ++ig)
    for (std::uint8_t cm = 0; cm < 4; ++cm) {
      const bool act = ig == 3u || (ig == 2u && (cm == 0u || cm == 2u)) || (ig == 1u && cm == 2u);
      if (!check(hd_win_x_ad(10, 64, ig, 20, cm) == (act ? 84u : 74u) &&
                 hd_win_x_ad_hd(123, 3, ig, 20, cm) == (act ? 60u : 123u), "igwin matrix")) return false;
    }
  if (!check(hd_win_x_ad(-64, 64, 0, 0, 0) == 0u && hd_win_x_ad(319, 64, 0, 0, 0) == 383u &&
             hd_win_x_ad(-999, 64, 0, 0, 0) == 0u && hd_win_x_ad(999, 64, 0, 0, 0) == 383u &&
             hd_win_x_ad(10, 64, 3, 999, 0) == 319u && hd_win_x_ad_hd(7, 3, 3, 999, 0) == 765u &&
             hd_win_x_ad_hd(7, 0, 3, 20, 0) == 0u, "igwin clamp")) return false;
  using D = HdBgWsDecision;
  auto bg = [](std::uint32_t w, std::uint32_t c, bool ov = false, std::uint32_t y = 0, bool ts = false, std::uint16_t h = 0, std::uint16_t v = 0) { return resolve_hd_bg_ws(w, c, ov, y, ts, h, v); };
  bool ok = check(bg(0, 14) == D{0, false, true} && bg(0, 1) == D{0, false, false} && bg(64, 1, true) == D{0, false, false} &&
                  bg(64, 12, true) == D{0, false, false} && bg(64, 13, true) == D{0, false, false} && bg(64, 14, true) == D{0, false, true} &&
                  bg(64, 0) == D{0, false, false} && bg(64, 1) == D{64, false, false} && bg(64, 12) == D{-8, false, false} &&
                  bg(64, 13) == D{0, true, false} && bg(64, 15) == D{0, false, false} && bg(64, 15, false, 0, true) == D{64, false, false} &&
                  bg(64, 15, false, 0, false, 1) == D{64, false, false} && bg(64, 16) == D{0, false, false} &&
                  bg(64, 16, false, 0, false, 0, 1) == D{64, false, false} && bg(64, 1040, false, 39).ws == 64 && bg(64, 1040, false, 40).ws == 0 &&
                  bg(64, 2040, false, 39).ws == 0 && bg(64, 2040, false, 40).ws == 64 && bg(64, 3000, false, 40).ws == 64, "bg_ws");
  for (std::uint32_t c = 2; c <= 11; ++c) {
    const std::uint32_t sp = (c / 2u) * 40u;
    const bool odd = (c % 2u) != 0u;
    ok = ok && check(bg(64, c, false, sp - 1).ws == (odd ? 0 : 64) && bg(64, c, false, sp).ws == (odd ? 64 : 0), "bg_ws split");
  }
  return ok;
}
bool test_marker_and_layer_window() {
  auto mk = apply_hd_ws_marker;
  const std::uint32_t c = 0xFF804020u, m0 = 0x00804020u;
  if (!check(mk(c, 126, 0, 0, 64, 1, 0) == m0 && mk(c, 0, 0, 2, 0, 1, 0) == m0 && mk(c, 0, 0, 2, 385, 1, 0) == m0 &&
             mk(c, 126, 0, 2, 64, 0, 0) == m0 && mk(c, 126, 0, 2, 64, 1, 0) == 0u && mk(c, 126, 4, 2, 64, 1, 0) == 0xFFFFFFu &&
             mk(c, (384 + 320) * 2, 0, 2, 64, 1, 1) == 0x402010u && mk(c, 124, 0, 2, 64, 1, 0) == m0 && mk(c, 128, 0, 2, 64, 1, 0) == m0 &&
             mk(c, 0, 4, 2, 64, 2, 1) == 0x402010u && mk(c, 766, 4, 2, 64, 2, 0) == 0u && mk(c, 128, 4, 2, 64, 2, 0) == m0 &&
             mk(c, 126, 4, 2, 64, 1, 0xFFFFFFFFu) == m0 && mk(c, 126, 0, 2, 64, 1, 0xFFFFFFFFu) == 0x7F3F1Fu, "marker")) return false;
  std::array<bool, 384> out{};
  auto lw = render_hd_layer_window;
  out.fill(true);
  if (!check(!lw({}, true, 0, 0, 0, 0, 385, false, out) && !lw({.mask = 4}, true, 0, 0, 0, 0, 64, false, out) &&
             !lw({}, true, 0, 0, 0, 0, 64, false, std::span<bool>(out.data(), 383)) &&
             lw({.one_enable = true}, false, 0, 255, 0, 0, 64, false, out) && !out[0] && !out[383], "lw bounds/dis")) return false;
  out.fill(true);
  if (!check(lw({}, true, 0, 255, 0, 0, 64, false, out) && !out[0] && !out[383] &&
             lw({.one_enable = true}, true, 0, 255, 0, 0, 64, false, out) && out[0] && out[383] &&
             lw({.one_enable = true}, true, 10, 20, 0, 0, 64, false, out) && !out[73] && out[74] && out[84] && !out[85] &&
             lw({.one_enable = true}, true, 64, 192, 0, 0, 64, true, out) && !out[63] && out[64] && out[320] && !out[321] &&
             lw({.one_enable = true, .one_invert = true}, true, 10, 20, 0, 0, 64, false, out) && out[73] && !out[74] &&
             lw({.two_enable = true}, true, 0, 0, 30, 40, 64, false, out) && !out[93] && out[94] && out[104] &&
             lw({.two_enable = true, .two_invert = true}, true, 0, 0, 30, 40, 64, false, out) && out[93] && !out[94], "lw single")) return false;
  for (std::uint8_t m = 0; m < 4; ++m) {
    if (!check(lw({.one_enable = true, .two_enable = true, .mask = m}, true, 10, 30, 20, 40, 64, false, out), "lw dual")) return false;
    for (int x : {69, 79, 89, 99}) {
      const bool o = x >= 74 && x <= 94, t = x >= 84 && x <= 104;
      if (!check(out[static_cast<std::size_t>(x)] == (m == 0 ? (o || t) : m == 1 ? (o && t) : m == 2 ? (o != t) : (o == t)), "lw dual px")) return false;
    }
  }
  return true;
}

bool test_extended_hd_window() {
  std::array<HdWindowLineState, 3> lines{};
  for (auto& l : lines) { l = {.one_left = 0, .one_right = 20, .two_left = 10, .two_right = 255}; l.window = {.one_enable = true, .above_mask = 1, .below_mask = 2}; }
  HdWindowBounds b{};
  std::array<bool, 384 * 2> sub{};
  std::array<bool, 384 * 4> ab{}, bl{};
  if (!check(!smooth_hd_window_edges(lines, 1, 2, 0, 0, b, 385, false) && !render_hd_color_window_subline(lines[1].window, 1, b, 2, sub, 385) &&
             !render_hd_color_windows(lines, 1, 2, 0, ab, bl, 385, false) && !render_hd_color_window_subline(lines[1].window, 1, b, 2, std::span<bool>(sub.data(), 767), 64) &&
             !render_hd_color_windows(lines, 1, 2, 0, std::span<bool>(ab.data(), 1535), bl, 64, false) &&
             !render_hd_color_windows(lines, 1, 2, 0, ab, std::span<bool>(bl.data(), 1535), 64, false) &&
             smooth_hd_window_edges(lines, 1, 2, 0, 0, b, 64, false) && b == HdWindowBounds{-20, 169, 148, 786} &&
             smooth_hd_window_edges(lines, 1, 2, 0, 0, b, 64, true) && b == HdWindowBounds{-128, -47, -88, 893} &&
             render_hd_color_windows(lines, 1, 2, 0, ab, bl, 64, false) && ab[0] && ab[169] && !ab[170] && ab[768] && ab[937] && !ab[938] && !bl[0] && bl[170], "ext")) return false;
  lines[1].one_left = 64; lines[1].one_right = 192;
  return check(render_hd_color_windows(lines, 1, 2, 0, ab, bl, 64, true) && !ab[127] && ab[128] && ab[641] && !ab[642] && bl[127] && !bl[128], "ext strwin");
}
}  // namespace

int main() {
  if (!test_ws_ext_and_flags() || !test_igwin_and_bg_ws() || !test_marker_and_layer_window() || !test_extended_hd_window()) return 1;
  std::cout << "bsnes_hd_widescreen: ok\n";
  return 0;
}
