// SPDX-License-Identifier: AGPL-3.0-or-later

#include <array>
#include <cstdint>
#include <iostream>
#include <vector>
#include "core/bsnes_hd_window.hpp"

namespace {
using namespace snes2dhd;

bool check(bool cond, const char* msg) {
  if (!cond) std::cerr << "FAIL: " << msg << "\n";
  return cond;
}
HdWindowLineState line_of(std::uint8_t l1, std::uint8_t r1, std::uint8_t l2, std::uint8_t r2) {
  return {.one_left = l1, .one_right = r1, .two_left = l2, .two_right = r2};
}

bool test_bounds_validation() {
  HdWindowBounds b{};
  std::vector<HdWindowLineState> ok(4, line_of(10, 20, 30, 40)), big(kMode7ScanlineCount + 1);
  bool out[kMode7ScreenWidth * 2]{}, ab[kMode7ScreenWidth * 4]{}, bl[kMode7ScreenWidth * 4]{};
  auto bad_w = [&](HdColorWindow w) { auto l = ok; l[1].window = w; return !render_hd_color_windows(l, 1, 2, 1, ab, bl); };
  return check(!smooth_hd_window_edges({}, 0, 1, 1, 0, b) && !smooth_hd_window_edges(big, 0, 1, 1, 0, b) &&
               !smooth_hd_window_edges(ok, 4, 1, 1, 0, b) && !smooth_hd_window_edges(ok, 0, 0, 1, 0, b) &&
               !smooth_hd_window_edges(ok, 0, kMode7MaxScale + 1, 1, 0, b) && !smooth_hd_window_edges(ok, 0, 2, 1, 2, b), "smooth bounds") &&
         check(!render_hd_color_window_subline({}, 1, b, 0, out) && !render_hd_color_window_subline({}, 1, b, kMode7MaxScale + 1, out) &&
               !render_hd_color_window_subline({}, 4, b, 1, out) && !render_hd_color_window_subline({.mask = 4}, 1, b, 1, out) &&
               !render_hd_color_window_subline({}, 1, b, 2, {out, kMode7ScreenWidth * 2 - 1}), "sub bounds") &&
         check(!render_hd_color_windows({}, 0, 1, 1, ab, bl) && !render_hd_color_windows(big, 0, 1, 1, ab, bl) &&
               !render_hd_color_windows(ok, 4, 1, 1, ab, bl) && !render_hd_color_windows(ok, 0, 0, 1, ab, bl) &&
               !render_hd_color_windows(ok, 0, kMode7MaxScale + 1, 1, ab, bl) &&
               bad_w({.mask = 4}) && bad_w({.above_mask = 4}) && bad_w({.below_mask = 4}) &&
               !render_hd_color_windows(ok, 1, 2, 1, {ab, kMode7ScreenWidth * 4 - 1}, bl) &&
               !render_hd_color_windows(ok, 1, 2, 1, ab, {bl, kMode7ScreenWidth * 4 - 1}), "win bounds");
}

bool test_smoothing_and_edges() {
  std::array<HdWindowLineState, 5> ramp{};
  for (std::size_t k = 0; k < 5; ++k)
    ramp[k] = line_of(static_cast<std::uint8_t>(40 + 2 * k), static_cast<std::uint8_t>(80 + 4 * k), 100, 200);
  auto dis = ramp; dis[2].display_disable = true;
  std::array<HdWindowLineState, 3> e = {line_of(10, 50, 100, 150), line_of(14, 54, 104, 154), line_of(18, 58, 108, 158)};
  HdWindowBounds b{};
  auto eq = [&](std::span<const HdWindowLineState> l, std::uint32_t y, std::uint32_t s, std::uint32_t rad, std::uint32_t off, HdWindowBounds exp) {
    return smooth_hd_window_edges(l, y, s, rad, off, b) && b == exp;
  };
  return check(eq(ramp, 2, 2, 1, 0, {87, 175, 200, 401}) && eq(ramp, 2, 2, 1, 1, {88, 178, 200, 401}) &&
               eq(ramp, 2, 2, 0, 0, {88, 177, 200, 401}) && eq(dis, 2, 2, 1, 0, {88, 177, 200, 401}), "ramp") &&
         check(eq(e, 0, 4, 1, 0, {40, 203, 400, 603}) && eq(e, 0, 2, 1, 1, {22, 103, 202, 303}) &&
               eq(e, 2, 2, 1, 1, {36, 117, 216, 317}) && eq(e, 2, 2, 1, 0, {33, 114, 213, 314}), "edges");
}

bool test_breaks_clamps_and_overflow() {
  HdWindowBounds b{};
  const auto base = line_of(50, 100, 120, 180), deg = line_of(10, 11, 20, 21);
  std::uint8_t HdWindowLineState::*edges[4] = {&HdWindowLineState::one_left, &HdWindowLineState::one_right,
                                               &HdWindowLineState::two_left, &HdWindowLineState::two_right};
  for (auto edge : edges)
    for (std::size_t n : {std::size_t{0}, std::size_t{2}})
      for (int d : {4, -4, 5, -5}) {
        std::array<HdWindowLineState, 3> l = {base, base, base};
        l[n].*edge = static_cast<std::uint8_t>(static_cast<int>(l[n].*edge) + d);
        const bool want_diff = (d == 4 || d == -4);
        if (!check(smooth_hd_window_edges(l, 1, 1, 1, 0, b) && ((b != HdWindowBounds{50, 100, 120, 180}) == want_diff), "thresh 4/5")) return false;
      }
  for (std::size_t n : {std::size_t{0}, std::size_t{2}}) {
    std::array<HdWindowLineState, 3> l1 = {deg, deg, deg}, l2 = {deg, deg, deg};
    l1[n].one_right = 10; l2[n].two_right = 20;
    if (!check(smooth_hd_window_edges(l1, 1, 1, 1, 0, b) && b == HdWindowBounds{10, 11, 20, 21} &&
               smooth_hd_window_edges(l2, 1, 1, 1, 0, b) && b == HdWindowBounds{10, 11, 20, 21}, "deg flip")) return false;
  }
  std::array<HdWindowLineState, 3> st = {line_of(53, 100, 120, 180), base, line_of(53, 100, 120, 180)};
  if (!check(smooth_hd_window_edges(st, 1, 1, 1, 0, b) && b.one_left == 52, "state match")) return false;
  auto mm = [&](auto fn) {
    for (std::size_t n : {std::size_t{0}, std::size_t{2}}) {
      auto t = st; fn(t[n]);
      if (!smooth_hd_window_edges(t, 1, 1, 1, 0, b) || b.one_left != 50) return false;
    }
    return true;
  };
  if (!check(mm([](auto& x) { x.display_disable = true; }) && mm([](auto& x) { x.col_halve = true; }) &&
             mm([](auto& x) { x.col_math_mode = true; }) && mm([](auto& x) { x.col_blend_mode = true; }) &&
             mm([](auto& x) { x.window.one_enable = true; }) && mm([](auto& x) { x.window.one_invert = true; }) &&
             mm([](auto& x) { x.window.two_enable = true; }) && mm([](auto& x) { x.window.two_invert = true; }) &&
             mm([](auto& x) { x.window.mask = 1; }) && mm([](auto& x) { x.window.above_mask = 1; }) &&
             mm([](auto& x) { x.window.below_mask = 1; }), "state mismatch")) return false;
  std::array<HdWindowLineState, 2> cl = {line_of(0, 1, 254, 255), line_of(1, 0, 255, 254)};
  return check(smooth_hd_window_edges(cl, 0, 2, 0, 0, b) && b == HdWindowBounds{-20, 3, 508, 530} &&
               smooth_hd_window_edges(cl, 1, 2, 0, 0, b) && b == HdWindowBounds{2, -20, 530, 509} &&
               smooth_hd_window_edges(st, 1, 2, 0xFFFFFFFFu, 0, b), "clamp/overflow");
}

bool test_rendering() {
  std::array<bool, kMode7ScreenWidth * 2> row{};
  const HdWindowBounds cb{-20, 530, 10, 20}, sb{10, 20, 30, 40}, db{10, 30, 20, 40};
  for (std::uint8_t m = 0; m < 4; ++m) {
    if (!check(render_hd_color_window_subline({}, m, cb, 1, row), "none")) return false;
    for (int x = 0; x < kMode7ScreenWidth; ++x)
      if (!check(row[static_cast<std::size_t>(x)] == (m == 0 || m == 2), "none px")) return false;
  }
  for (bool two : {false, true})
    for (bool inv : {false, true})
      for (std::uint8_t m : {std::uint8_t{1}, std::uint8_t{2}}) {
        HdColorWindow w = two ? HdColorWindow{.two_enable = true, .two_invert = inv} : HdColorWindow{.one_enable = true, .one_invert = inv};
        const int l = two ? 30 : 10, r = two ? 40 : 20;
        if (!check(render_hd_color_window_subline(w, m, sb, 1, row), "single")) return false;
        for (int x : {l - 1, l, r, r + 1})
          if (!check(row[static_cast<std::size_t>(x)] == (m == 1 ? ((x >= l && x <= r) != inv) : ((x >= l && x <= r) == inv)), "single px")) return false;
      }
  if (!check(render_hd_color_window_subline({.one_enable = true}, 1, cb, 2, row) && row[0] && row[511], "clamped")) return false;
  for (std::uint8_t wm = 0; wm < 4; ++wm)
    for (std::uint8_t m : {std::uint8_t{1}, std::uint8_t{2}})
      for (int inv = 0; inv < 4; ++inv) {
        HdColorWindow w{.one_enable = true, .one_invert = (inv & 1) != 0, .two_enable = true, .two_invert = (inv & 2) != 0, .mask = wm};
        if (!check(render_hd_color_window_subline(w, m, db, 1, row), "dual")) return false;
        for (int x : {5, 15, 35, 25}) {
          const bool o = (x >= 10 && x <= 30) != w.one_invert, t = (x >= 20 && x <= 40) != w.two_invert;
          const bool c = wm == 0 ? (o || t) : wm == 1 ? (o && t) : wm == 2 ? (o != t) : (o == t);
          if (!check(row[static_cast<std::size_t>(x)] == (m == 1 ? c : !c), "dual px")) return false;
        }
      }
  std::array<HdWindowLineState, 5> ramp{};
  for (std::size_t k = 0; k < 5; ++k) {
    ramp[k] = line_of(static_cast<std::uint8_t>(40 + 2 * k), static_cast<std::uint8_t>(80 + 4 * k), 100, 200);
    ramp[k].window = {.one_enable = true, .above_mask = 1, .below_mask = 2};
  }
  std::array<bool, kMode7ScreenWidth * 4> above{}, below{};
  if (!check(render_hd_color_windows(ramp, 2, 2, 1, above, below), "full")) return false;
  for (int x = 0; x < 512; ++x)
    if (!check(above[static_cast<std::size_t>(x)] == (x >= 87 && x <= 175) &&
               above[static_cast<std::size_t>(512 + x)] == (x >= 88 && x <= 178) &&
               below[static_cast<std::size_t>(x)] == !above[static_cast<std::size_t>(x)] &&
               below[static_cast<std::size_t>(512 + x)] == !above[static_cast<std::size_t>(512 + x)], "full px")) return false;
  return true;
}
}  // namespace

int main() {
  if (!test_bounds_validation() || !test_smoothing_and_edges() || !test_breaks_clamps_and_overflow() || !test_rendering()) return 1;
  std::cout << "bsnes_hd_window: ok\n";
  return 0;
}
