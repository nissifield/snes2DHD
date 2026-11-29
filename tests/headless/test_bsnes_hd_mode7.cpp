// SPDX-License-Identifier: AGPL-3.0-or-later

#include "core/bsnes_hd_mode7.hpp"
#include "core/bsnes_hd_widescreen.hpp"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <span>
#include <vector>

namespace {
using namespace snes2dhd;
using FrameLines = std::array<HdMode7LineState, kMode7ScanlineCount>;

bool fail(const char* fn, int line, const char* expr) {
  std::fprintf(stderr, "bsnes_hd_mode7 FAIL (%s:%d): %s\n", fn, line, expr);
  return false;
}
#define CHECK(cond) do { if (!(cond)) return fail(__func__, __LINE__, #cond); } while (false)

FrameLines make_frame(bool all_active = false) {
  FrameLines lines{};
  for (int i = 0; i < kMode7ScanlineCount; ++i) {
    const bool a = all_active || (i >= 16 && i <= 95);
    const bool b = !a && i >= 120;
    const auto mode = static_cast<std::uint8_t>((a || b) ? HdTileMode::Mode7 : HdTileMode::Inactive);
    lines[i] = {static_cast<std::uint32_t>(i),
                {!(a || b), {static_cast<std::uint16_t>(100 + i), 50, 50, static_cast<std::uint16_t>(200 + i)}, {a, b, mode}}};
  }
  return lines;
}

int cached_count(std::span<const HdMode7LineState> s, std::uint32_t start, std::uint32_t count, std::uint32_t persp = 1) {
  HdMode7LineGroups g{};
  cache_mode7_hd(s, start, count, {0, 1, persp, 1}, g);
  return g.count;
}

HdMode7LerpLines group0_lerp(const FrameLines& lines, std::uint32_t perspective) {
  HdMode7LineGroups g{};
  cache_mode7_hd(lines, 0, kMode7ScanlineCount, {0, 1, perspective, 1}, g);
  return {g.startLerpLine[0], g.endLerpLine[0]};
}

HdMode7LerpLines resolve(std::span<const HdMode7LineState> s, std::uint32_t y, std::uint32_t persp, const HdMode7LineGroups& g) {
  return resolve_mode7_lerp_lines(s, y, {0, 1, persp, 1}, g);
}

bool test_groups() {
  const auto lines = make_frame();
  CHECK(!is_line_mode7(lines[0]) && is_line_mode7(lines[16]) && is_line_mode7(lines[120]));
  CHECK(!is_line_mode7({16, {true, {}, {true, false, HdTileMode::Mode7}}}));
  CHECK(!is_line_mode7({16, {false, {}, {true, false, HdTileMode::BPP4}}}));
  CHECK(!is_line_mode7({16, {false, {}, {false, false, HdTileMode::Mode7}}}));
  HdMode7LineGroups groups{};
  cache_mode7_hd(lines, 0, kMode7ScanlineCount, {0, 1, 1, 1}, groups);
  CHECK(groups.count == 2 && groups.startLine[0] == 16 && groups.endLine[0] == 95);
  CHECK(groups.startLine[1] == 120 && groups.endLine[1] == 239);
  cache_mode7_hd(lines, 100, std::numeric_limits<std::uint32_t>::max(), {0, 1, 1, 1}, groups);
  CHECK(groups.count == 1 && groups.startLine[0] == 120 && groups.endLine[0] == 239);
  cache_mode7_hd(lines, 20, 30, {0, 1, 1, 1}, groups);
  CHECK(groups.count == 1 && groups.startLine[0] == 20 && groups.endLine[0] == 49);
  std::array<HdMode7LineState, 241> oversized{};
  CHECK(cached_count(lines, 0, kMode7ScanlineCount, 0) == 0 && cached_count(lines, 0, kMode7ScanlineCount, 7) == 0);
  CHECK(cached_count({}, 0, kMode7ScanlineCount) == 0 && cached_count(oversized, 0, kMode7ScanlineCount) == 0);
  CHECK(cached_count(lines, 0, 0) == 0 && cached_count(lines, 240, 1) == 0);
  auto bad_y = lines;
  bad_y[120].y = 119;
  CHECK(cached_count(bad_y, 100, 50) == 0);
  return true;
}

bool test_offsets() {
  const auto lines = make_frame();
  CHECK((group0_lerp(lines, 1) == HdMode7LerpLines{25, 86}) && (group0_lerp(lines, 4) == HdMode7LerpLines{25, 86}));
  CHECK((group0_lerp(lines, 2) == HdMode7LerpLines{35, 76}) && (group0_lerp(lines, 5) == HdMode7LerpLines{35, 76}));
  CHECK((group0_lerp(lines, 3) == HdMode7LerpLines{55, 56}) && (group0_lerp(lines, 6) == HdMode7LerpLines{55, 56}));
  return true;
}

bool test_monotonic_abcd() {
  for (int which = 0; which < 3; ++which) {
    auto f = make_frame();
    if (which == 0) f[40].io.mode7.a = 50;
    if (which == 1) f[36].io.mode7.b = 80;
    if (which == 2) f[36].io.mode7.c = 80;
    CHECK((group0_lerp(f, 1) == HdMode7LerpLines{-1, -1}) && (group0_lerp(f, 2) == HdMode7LerpLines{-1, -1}));
    CHECK((group0_lerp(f, 4) == HdMode7LerpLines{25, 86}) && (group0_lerp(f, 5) == HdMode7LerpLines{35, 76}));
  }
  auto d_fn = make_frame();
  for (auto& line : d_fn) line.io.mode7 = {10, 100, 10, 100};
  d_fn[26].io.mode7.d = 120;
  d_fn[36].io.mode7.d = 120;
  CHECK((group0_lerp(d_fn, 1) == HdMode7LerpLines{-1, -1}) && (group0_lerp(d_fn, 2) == HdMode7LerpLines{-1, -1}));
  CHECK((group0_lerp(d_fn, 4) == HdMode7LerpLines{25, 86}) && (group0_lerp(d_fn, 5) == HdMode7LerpLines{35, 76}));
  CHECK((group0_lerp(d_fn, 6) == HdMode7LerpLines{55, 56}));
  auto d_fp = make_frame();
  for (int i = 0; i < kMode7ScanlineCount; ++i) {
    d_fp[i].io.mode7 = {10, 50, 10, static_cast<std::uint16_t>(i <= 35 ? 100 : 120)};
  }
  CHECK((group0_lerp(d_fp, 1) == HdMode7LerpLines{25, 86}) && (group0_lerp(d_fp, 2) == HdMode7LerpLines{35, 76}));
  CHECK((group0_lerp(d_fp, 3) == HdMode7LerpLines{55, 56}));
  auto neg_s16 = make_frame();
  neg_s16[36].io.mode7 = {0xFF00u, 0xFF00u, 0xFF00u, 0xFF00u};
  neg_s16[37].io.mode7 = {0xFE00u, 0xFE00u, 0xFE00u, 0xFE00u};
  neg_s16[38].io.mode7 = {0xFF80u, 0xFF80u, 0xFF80u, 0xFF80u};
  CHECK((group0_lerp(neg_s16, 1) == HdMode7LerpLines{25, 86}) && (group0_lerp(neg_s16, 2) == HdMode7LerpLines{35, 76}));
  return true;
}

bool test_fallback() {
  const auto lines = make_frame();
  HdMode7LineGroups groups{};
  cache_mode7_hd(lines, 0, kMode7ScanlineCount, {0, 1, 1, 1}, groups);
  CHECK((resolve(lines, 40, 1, groups) == HdMode7LerpLines{25, 86}) && (resolve(lines, 5, 1, groups) == HdMode7LerpLines{5, 5}));
  CHECK((resolve(lines, 40, 0, groups) == HdMode7LerpLines{39, 41}) && (resolve(lines, 40, 7, groups) == HdMode7LerpLines{39, 41}));
  const auto all_active = make_frame(true);
  CHECK((resolve(all_active, 0, 0, groups) == HdMode7LerpLines{0, 1}) && (resolve(all_active, 1, 0, groups) == HdMode7LerpLines{1, 2}));
  CHECK((resolve(all_active, 239, 0, groups) == HdMode7LerpLines{238, 239}));
  const std::span<const HdMode7LineState> short_span(all_active.data(), 10);
  CHECK((resolve(short_span, 9, 0, groups) == HdMode7LerpLines{8, 9}));
  const HdMode7LineGroups bad_groups[] = {
      {1, {16}, {95}, {-1}, {-1}}, {-5, {16}, {95}, {25}, {86}},  {241, {16}, {95}, {25}, {86}},
      {1, {16}, {95}, {-2}, {86}}, {1, {16}, {95}, {60}, {50}},   {1, {16}, {95}, {25}, {240}},
      {1, {16}, {240}, {25}, {86}},
  };
  for (const auto& bg : bad_groups) {
    CHECK((resolve(lines, 40, 1, bg) == HdMode7LerpLines{39, 41}));
  }
  CHECK((resolve(short_span, 9, 1, {1, {0}, {9}, {1}, {10}}) == HdMode7LerpLines{8, 9}));
  std::array<HdMode7LineState, 241> oversized{};
  CHECK((resolve({}, 0, 1, groups) == HdMode7LerpLines{-1, -1}) && (resolve(oversized, 0, 1, groups) == HdMode7LerpLines{-1, -1}));
  CHECK((resolve(lines, 240, 1, groups) == HdMode7LerpLines{-1, -1}) && (resolve(short_span, 10, 1, groups) == HdMode7LerpLines{-1, -1}));
  return true;
}

bool test_lerp() {
  CHECK(lerp_mode7(10.0f, 100.0f, 20.0f, 200.0f, 10.0f) == 100.0f && lerp_mode7(10.0f, 100.0f, 20.0f, 200.0f, 20.0f) == 200.0f);
  CHECK(lerp_mode7(10.0f, 150.0f, 20.0f, 150.0f, 17.0f) == 150.0f);
  const float degen = lerp_mode7(10.0f, 125.0f, 10.0f, 250.0f, 15.0f);
  CHECK(std::isfinite(degen) && degen == 125.0f);
  CHECK(lerp_mode7(10.0f, 100.0f, 20.0f, 200.0f, 15.0f) == 150.0f && lerp_mode7(10.0f, 100.0f, 20.0f, 200.0f, 25.0f) == 250.0f);
  const float recip = 1.0f / lerp_mode7(20.0f, 1.0f / 100.0f, 60.0f, 1.0f / 200.0f, 40.0f);
  CHECK(std::fabs(recip - (400.0f / 3.0f)) < 1e-4f);
  return true;
}

bool test_direct_color() {
  CHECK(direct_color_mode7(0u, 0u) == 0u && direct_color_mode7(0u, 0x07u) == 0x001cu);
  CHECK(direct_color_mode7(0u, 0x38u) == 0x0380u && direct_color_mode7(0u, 0xc0u) == 0x6000u);
  CHECK(direct_color_mode7(0x07u, 0x00u) == 0x1042u && direct_color_mode7(0x07u, 0xffu) == 0x73deu);
  return true;
}

bool test_coords() {
  auto lines = make_frame(true);
  for (auto& l : lines) l.io.mode7 = {256, 0, 0, 256, 10, 20, 30, 50, false, false, 0};
  HdMode7Coords c{7, 9};
  CHECK(sample_mode7_hd_coords(lines, 40, {20, 60}, 1, 100, 0, 0, c) && (c == HdMode7Coords{129, 89}));
  CHECK(sample_mode7_hd_coords(lines, 40, {20, 60}, 2, 100, 1, 1, c) && (c == HdMode7Coords{130, 90}));
  CHECK(sample_mode7_hd_coords(lines, 40, {20, 60}, 4, 100, 1, 3, c) && (c == HdMode7Coords{129, 90}));
  CHECK(sample_mode7_hd_coords(lines, 40, {20, 60}, 4, 100, 3, 1, c) && (c == HdMode7Coords{130, 89}));

  // Reciprocal perspective interpolation across distinct scanlines (yf=40, xf=100).
  for (auto& l : lines) l.io.mode7 = {};
  lines[20].io.mode7 = {256, 0, 128, 0};
  lines[60].io.mode7 = {512, 0, 256, 0};
  const int exp_x = static_cast<int>((1.0f / lerp_mode7(20.0f, 1.0f / 256.0f, 60.0f, 1.0f / 512.0f, 40.0f) * 100.0f) / 256.0f);
  const int exp_y = static_cast<int>((1.0f / lerp_mode7(20.0f, 1.0f / 128.0f, 60.0f, 1.0f / 256.0f, 40.0f) * 100.0f) / 256.0f);
  CHECK(exp_x == 133 && exp_y == 66 && sample_mode7_hd_coords(lines, 40, {20, 60}, 2, 100, 1, 1, c) && (c == HdMode7Coords{exp_x, exp_y}));

  // Guarded reciprocal-lerp branches: zero endpoint, opposing-sign zero crossing, pa==pb, yf==pb.
  lines[20].io.mode7 = {0, 0, 256, 0};
  lines[60].io.mode7 = {256, 0, 0, 0};
  CHECK(sample_mode7_hd_coords(lines, 40, {20, 60}, 2, 100, 1, 1, c) && (c == HdMode7Coords{0, 0}));
  lines[20].io.mode7 = {static_cast<std::uint16_t>(-256), 0, 0, 0};
  CHECK(sample_mode7_hd_coords(lines, 40, {20, 60}, 2, 100, 1, 1, c) && (c == HdMode7Coords{0, 0}));
  lines[20].io.mode7 = {256, 0, 0, 0};
  CHECK(sample_mode7_hd_coords(lines, 40, {20, 20}, 2, 100, 1, 1, c) && (c == HdMode7Coords{100, 0}));
  lines[60].io.mode7 = {512, 0, 256, 0};
  CHECK(sample_mode7_hd_coords(lines, 60, {20, 60}, 2, 100, 1, 1, c) && (c == HdMode7Coords{200, 100}));

  // hflip and vflip (y_a=10 flips to 245 >= 240, proving endpoints are fetched before vflip).
  lines[40].io.mode7 = {256, 0, 0, 256, 0, 0, 0, 0, true, false, 0};
  CHECK(sample_mode7_hd_coords(lines, 40, {40, 40}, 2, 10, 1, 1, c) && (c == HdMode7Coords{245, 40}));
  lines[10].io.mode7 = {256, 0, 0, 256};
  lines[50].io.mode7 = {512, 0, 0, 256};
  lines[20].io.mode7 = {0, 0, 0, 0, 0, 0, 0, 0, false, true, 0};
  CHECK(sample_mode7_hd_coords(lines, 20, {10, 50}, 2, 100, 1, 1, c) && (c == HdMode7Coords{114, 235}));

  // Signed 13-bit registers (0x1ff0=-16, -1030%1024=-6) and signed 16-bit matrix (-256).
  lines[10].io.mode7 = {0xff00u, 0, 0, 0xff00u, 0x1ff0u, 0x1ff8u, 0x1beau, 0x1bf2u, false, false, 0};
  CHECK(sample_mode7_hd_coords(lines, 10, {10, 10}, 2, 10, 1, 1, c) && (c == HdMode7Coords{-20, -12}));
  lines[40].io.mode7 = {256, 128, 0xff80u, 256, 10, 20, 18, 24, false, false, 0};
  CHECK(sample_mode7_hd_coords(lines, 40, {40, 40}, 2, 100, 1, 1, c) && (c == HdMode7Coords{140, 10}));

  std::array<HdMode7LineState, 241> oversized{};
  auto bad = [&](std::span<const HdMode7LineState> s, std::uint32_t y, HdMode7LerpLines ll,
                 std::uint32_t scale, int x, std::uint32_t xs, std::uint32_t ys) {
    HdMode7Coords out{7, 9};
    return !sample_mode7_hd_coords(s, y, ll, scale, x, xs, ys, out) && (out == HdMode7Coords{0, 0});
  };
  CHECK(bad({}, 0, {0, 0}, 1, 0, 0, 0) && bad(oversized, 0, {0, 0}, 1, 0, 0, 0) && bad(lines, 240, {0, 0}, 1, 0, 0, 0));
  CHECK(bad(lines, 10, {-1, 10}, 1, 0, 0, 0) && bad(lines, 10, {10, -1}, 1, 0, 0, 0));
  CHECK(bad(lines, 10, {240, 10}, 1, 0, 0, 0) && bad(lines, 10, {10, 240}, 1, 0, 0, 0));
  CHECK(bad(lines, 10, {10, 10}, 0, 0, 0, 0) && bad(lines, 10, {10, 10}, 17, 0, 0, 0));
  CHECK(bad(lines, 10, {10, 10}, 2, -1, 0, 0) && bad(lines, 10, {10, 10}, 2, 256, 0, 0));
  CHECK(bad(lines, 10, {10, 10}, 2, 0, 2, 0) && bad(lines, 10, {10, 10}, 2, 0, 0, 2));
  return true;
}

bool test_texel() {
  std::vector<std::uint16_t> vram(kMode7VramWords, 0);
  std::array<std::uint16_t, kMode7CgramWords> cgram{};
  auto set_tile = [&](int tx, int ty, std::uint8_t tile) {
    auto& w = vram[static_cast<std::size_t>((ty & 127) * 128 + (tx & 127))];
    w = static_cast<std::uint16_t>((w & 0xff00u) | tile);
  };
  auto set_px = [&](std::uint8_t tile, int px, int py, std::uint8_t pal) {
    auto& w = vram[static_cast<std::size_t>((static_cast<int>(tile) << 6) + ((py & 7) << 3) + (px & 7))];
    w = static_cast<std::uint16_t>((w & 0x00ffu) | (static_cast<std::uint16_t>(pal) << 8));
  };
  set_tile(2, 3, 5);   set_px(5, 4, 6, 0x2au); set_px(5, 5, 6, 0xc5u); set_px(5, 6, 6, 0x80u);
  set_tile(0, 0, 11);  set_px(11, 0, 7, 0x15u);
  set_tile(127, 127, 12); set_px(12, 7, 7, 0x16u);
  set_tile(127, 126, 13); set_px(13, 7, 7, 0x17u);
  set_px(0, 7, 7, 0x18u); set_px(0, 1, 1, 0x19u);
  cgram[0x15u] = 0x2222u; cgram[0x16u] = 0x3333u; cgram[0x17u] = 0x4444u; cgram[0x18u] = 0x5555u;
  cgram[0x19u] = 0x6666u; cgram[0x2au] = 0x9234u; cgram[0x45u] = 0x1111u; cgram[0xc5u] = 0xabcdu;

  HdMode7LineState line{};
  line.io.bg1.priority[0] = 6;
  line.io.bg2.priority[0] = 3;
  line.io.bg2.priority[1] = 9;
  HdMode7Texel t{};

  CHECK(sample_mode7_hd_texel(line, false, {20, 30}, vram, cgram, t) && (t == HdMode7Texel{false, 5, 0x2au, 6, 0x1234u}));
  for (std::uint8_t rep : {std::uint8_t{0}, std::uint8_t{1}}) {
    line.io.mode7.repeat = rep;
    CHECK(sample_mode7_hd_texel(line, false, {1024, 1031}, vram, cgram, t) && (t == HdMode7Texel{false, 11, 0x15u, 6, 0x2222u}));
    CHECK(sample_mode7_hd_texel(line, false, {-1, -1}, vram, cgram, t) && (t == HdMode7Texel{false, 12, 0x16u, 6, 0x3333u}));
    CHECK(sample_mode7_hd_texel(line, false, {-1, -9}, vram, cgram, t) && (t == HdMode7Texel{false, 13, 0x17u, 6, 0x4444u}));
  }
  line.io.mode7.repeat = 2;
  CHECK(sample_mode7_hd_texel(line, false, {-1, 10}, vram, cgram, t) && t.skip && t.palette == 0u && t.color == 0u);
  CHECK(sample_mode7_hd_texel(line, false, {10, 1024}, vram, cgram, t) && t.skip && t.palette == 0u && t.color == 0u);
  CHECK(sample_mode7_hd_texel(line, false, {20, 30}, vram, cgram, t) && (t == HdMode7Texel{false, 5, 0x2au, 6, 0x1234u}));
  line.io.mode7.repeat = 3;
  CHECK(sample_mode7_hd_texel(line, false, {-1, -1}, vram, cgram, t) && (t == HdMode7Texel{false, 0, 0x18u, 6, 0x5555u}));
  CHECK(sample_mode7_hd_texel(line, false, {1025, 1025}, vram, cgram, t) && (t == HdMode7Texel{false, 0, 0x19u, 6, 0x6666u}));
  CHECK(sample_mode7_hd_texel(line, false, {20, 30}, vram, cgram, t) && (t == HdMode7Texel{false, 5, 0x2au, 6, 0x1234u}));

  // BG1 bit-7 palette preserves bit 7 in both CGRAM and directColor; EXTBG splits bit 7 and ignores directColor.
  line.io.mode7.repeat = 0;
  line.io.col.directColor = false;
  CHECK(sample_mode7_hd_texel(line, false, {21, 30}, vram, cgram, t) && (t == HdMode7Texel{false, 5, 0xc5u, 6, 0x2bcdu}));
  line.io.col.directColor = true;
  CHECK(sample_mode7_hd_texel(line, false, {21, 30}, vram, cgram, t) &&
        (t == HdMode7Texel{false, 5, 0xc5u, 6, direct_color_mode7(0u, 0xc5u)}));
  CHECK(sample_mode7_hd_texel(line, true, {20, 30}, vram, cgram, t) && (t == HdMode7Texel{false, 5, 0x2au, 3, 0x1234u}));
  CHECK(sample_mode7_hd_texel(line, true, {21, 30}, vram, cgram, t) && (t == HdMode7Texel{false, 5, 0x45u, 9, 0x1111u}));
  CHECK(sample_mode7_hd_texel(line, true, {22, 30}, vram, cgram, t) && (t == HdMode7Texel{true, 5, 0u, 9, 0u}));

  auto bad = [&](const HdMode7LineState& ln, std::span<const std::uint16_t> vr, std::span<const std::uint16_t> cg) {
    HdMode7Texel out{false, 9, 9, 9, 9};
    return !sample_mode7_hd_texel(ln, false, {20, 30}, vr, cg, out) && (out == HdMode7Texel{});
  };
  CHECK(bad(line, std::span<const std::uint16_t>(vram).first(kMode7VramWords - 1), cgram));
  CHECK(bad(line, vram, std::span<const std::uint16_t>(cgram).first(kMode7CgramWords - 1)));
  line.io.mode7.repeat = 4;
  CHECK(bad(line, vram, cgram));
  return true;
}

bool test_dispatch() {
  HdMode7LineState line{};
  line.io.bg1.mosaicEnable = true; line.io.mosaic.size = 4;
  CHECK(!should_render_mode7_hd(line, false, {0, 1, 1, 1}) && !should_render_mode7_hd(line, false, {11, 1, 1, 1}));
  CHECK(!should_render_mode7_hd(line, false, {2, 1, 1, 3}));
  for (std::uint32_t s : {1u, 2u, 10u}) {
    CHECK(!should_render_mode7_hd(line, false, {s, 1, 1, 0}) && should_render_mode7_hd(line, true, {s, 1, 1, 0}));
    CHECK(should_render_mode7_hd(line, false, {s, 1, 1, 1}) && should_render_mode7_hd(line, false, {s, 1, 1, 2}));
  }
  for (std::uint8_t sz : {std::uint8_t{0}, std::uint8_t{1}}) { line.io.mosaic.size = sz; CHECK(should_render_mode7_hd(line, false, {2, 1, 1, 0})); }
  line.io.mosaic.size = 2; CHECK(!should_render_mode7_hd(line, false, {2, 1, 1, 0}));
  line.io.bg1.mosaicEnable = false; line.io.bg2.mosaicEnable = true;
  CHECK(should_render_mode7_hd(line, false, {2, 1, 1, 0}) && !should_render_mode7_hd(line, true, {2, 1, 1, 0}));
  return true;
}

bool test_plot_hd() {
  const HdPixel bg{HdSource::COL, 1, 0x111111u}, p4{HdSource::BG2, 4, 0x444444u},
      p5{HdSource::BG1, 5, 0x112233u}, p5b{HdSource::BG2, 5, 0x555555u}, p6{HdSource::BG2, 6, 0x667788u};
  constexpr std::size_t w2 = static_cast<std::size_t>(kMode7ScreenWidth) * 2u, w3 = static_cast<std::size_t>(kMode7ScreenWidth) * 3u;
  std::vector<HdPixel> b2(w2 * 2u, bg), b3(w3 * 3u, bg), b1(static_cast<std::size_t>(kMode7ScreenWidth), bg);
  CHECK(plot_mode7_hd(b2, 2, 10, p5));
  std::size_t hits = 0;
  for (const auto& px : b2) hits += (px == p5) ? 1u : 0u;
  CHECK(hits == 4u && b2[20] == p5 && b2[21] == p5 && b2[w2 + 20] == p5 && b2[w2 + 21] == p5);
  CHECK(plot_mode7_hd(b2, 2, 10, p4) && plot_mode7_hd(b2, 2, 10, p5b) && b2[20] == p5 && b2[w2 + 21] == p5);
  CHECK(plot_mode7_hd(b2, 2, 10, p6) && b2[20] == p6 && b2[21] == p6 && b2[w2 + 20] == p6 && b2[w2 + 21] == p6);
  b2.assign(w2 * 2u, bg);
  CHECK(plot_mode7_hd(b2, 2, 10, p5, true, false) && b2[20] == p5 && b2[w2 + 20] == p5 && b2[21] == bg && b2[w2 + 21] == bg);
  CHECK(plot_mode7_hd(b2, 2, 10, p6, true, true) && b2[20] == p5 && b2[21] == p6 && b2[w2 + 21] == p6);
  CHECK(plot_mode7_hd(b3, 3, 4, p5, true, false) && plot_mode7_hd(b3, 3, 4, p6, true, true));
  CHECK(plot_mode7_hd(b3, 3, 5, p5, true, false) && plot_mode7_hd(b3, 3, 5, p6, true, true));
  for (std::size_t r = 0; r < 3u; ++r) {
    CHECK(b3[r * w3 + 12] == p5 && b3[r * w3 + 13] == p6 && b3[r * w3 + 14] == p6);
    CHECK(b3[r * w3 + 15] == p5 && b3[r * w3 + 16] == p5 && b3[r * w3 + 17] == p6);
  }
  CHECK(plot_mode7_hd(b1, 1, 255, p6, true, true) && b1[255] == bg);
  b2.assign(w2 * 2u, bg);
  CHECK(plot_mode7_hd(b2, 2, 8, p5, false, false, true, false) && b2[16] == p5 && b2[17] == p5 && b2[w2 + 16] == bg);
  CHECK(plot_mode7_hd(b2, 2, 8, p6, false, false, true, true) && b2[16] == p5 && b2[w2 + 16] == p6 && b2[w2 + 17] == p6);
  CHECK(plot_mode7_hd(b1, 1, 8, p6, false, false, true, false) && b1[8] == bg);
  const auto snap = b2;
  CHECK(!plot_mode7_hd(b2, 0, 0, p6) && !plot_mode7_hd(b2, 11, 0, p6) && !plot_mode7_hd(b2, 2, -1, p6));
  CHECK(!plot_mode7_hd(b2, 2, 256, p6) && !plot_mode7_hd(std::span<HdPixel>(b2).first(b2.size() - 1u), 2, 0, p6) && b2 == snap);
  return true;
}

bool test_render_line() {
  std::vector<std::uint16_t> vram(kMode7VramWords, 0u);
  std::array<std::uint16_t, kMode7CgramWords> cgram{};
  std::vector<std::uint32_t> luma(kMode7LumaTableSize, 0u);
  auto set_px = [&](int px, int py, std::uint8_t pal) {
    vram[static_cast<std::size_t>(64 + ((py & 7) << 3) + (px & 7))] = static_cast<std::uint16_t>(pal) << 8;
  };
  vram[0] = 1u;  // Tile (0,0) -> tile 1.
  vram[128] = 1u;  // Tile (0,1) -> tile 1 for row-1 supersample=2 coverage.
  for (int py : {1, 2}) { set_px(0, py, 0x12u); set_px(1, py, 0x91u); set_px(2, py, 0x00u); }
  for (int py : {0, 1}) { set_px(6, py, 0xa4u); set_px(7, py, 0xa4u); }
  set_px(6, 6, 0x21u); set_px(7, 6, 0x22u); set_px(6, 7, 0x23u); set_px(7, 7, 0xa4u);
  cgram[0x12u] = 0x102u; luma[0x102u] = 0x405060u; cgram[0x91u] = 0x101u; luma[0x101u] = 0x102030u;
  cgram[0x11u] = 0x103u; luma[0x103u] = 0x778899u; cgram[0x21u] = 0x21u;  luma[0x21u] = 0x112233u;
  cgram[0x22u] = 0x22u;  luma[0x22u] = 0x213243u;  cgram[0x23u] = 0x23u;  luma[0x23u] = 0x314253u;
  cgram[0x24u] = 0x24u;  cgram[0xa4u] = 0x24u;     luma[0x24u] = 0x445566u;

  auto lines = make_frame(true);
  for (auto& l : lines) {
    l.io.mode7 = {128, 0, 0, 256};
    l.io.bg1 = {true, true, HdTileMode::Mode7, {4, 0}, false};
    l.io.bg2 = {true, true, HdTileMode::Mode7, {2, 8}, false};
  }
  const HdMode7LineGroups groups{};
  constexpr std::size_t w2 = static_cast<std::size_t>(kMode7ScreenWidth) * 2u;
  const HdPixel hi{HdSource::OBJ1, 10, 0xabcdefu}, lo{HdSource::COL, 2, 0x111111u},
      bg1_a{HdSource::BG1, 4, 0x405060u}, bg1_b{HdSource::BG1, 4, 0x102030u}, bg2_hi{HdSource::BG2, 8, 0x778899u};
  std::vector<HdPixel> above(w2 * 2u, hi), below(w2 * 2u, hi);
  std::array<bool, kMode7ScreenWidth> win_a{}, win_b{};
  win_a[3] = true; win_b[2] = true;
  HdMode7RenderBuffers bufs{vram, cgram, luma, win_a, win_b, above, below};

  // scale=2, supersample=1 BG1: overwrites higher prio, respects windows, caches a=128, skips pal==0.
  CHECK(render_mode7_hd_line(lines, 2, false, {2, 1, 1, 1}, groups, bufs));
  CHECK(above[4] == bg1_a && below[4] == hi && above[5] == bg1_b && below[5] == hi);
  CHECK(above[6] == hi && above[7] == hi && below[6] == bg1_b && below[7] == bg1_b);
  CHECK(above[8] == bg1_b && below[8] == bg1_b && above[9] == hi && below[9] == hi);
  bufs.window_above = {}; bufs.window_below = {};
  lines[2].io.bg1.aboveEnable = false; above.assign(w2 * 2u, hi); below.assign(w2 * 2u, hi);
  CHECK(render_mode7_hd_line(lines, 2, false, {2, 1, 1, 1}, groups, bufs) && above[4] == hi && below[4] == bg1_a);
  lines[2].io.bg1.aboveEnable = true;

  // EXTBG compares priority > target.priority; supersample=2 averages channels + EXTBG prio (15/4=3).
  above.assign(w2 * 2u, bg1_a); below.assign(w2 * 2u, lo);
  CHECK(render_mode7_hd_line(lines, 2, true, {2, 1, 1, 1}, groups, bufs));
  CHECK(above[4] == bg1_a && below[4] == lo && above[5] == bg2_hi && below[5] == bg2_hi);
  for (auto& l : lines) { l.io.mode7 = {1024, 0, 0, 1024}; l.io.bg2.priority[1] = 9; }
  above.assign(w2 * 2u, lo); below.assign(w2 * 2u, HdPixel{HdSource::COL, 3, 0x333333u});
  CHECK(render_mode7_hd_line(lines, 2, true, {2, 2, 1, 1}, groups, bufs));
  CHECK((above[4] == HdPixel{HdSource::BG2, 3, 0x293a4bu}) && (below[4] == HdPixel{HdSource::COL, 3, 0x333333u}));
  CHECK((above[w2 + 4] == HdPixel{HdSource::BG2, 9, 0x445566u}));
  CHECK(render_mode7_hd_line(lines, 2, false, {2, 2, 1, 1}, groups, bufs));
  CHECK((above[4] == HdPixel{HdSource::BG1, 4, 0x293a4bu}) && (below[4] == HdPixel{HdSource::BG1, 4, 0x293a4bu}));
  CHECK((above[w2 + 4] == HdPixel{HdSource::BG1, 4, 0x445566u}));

  // Mosaic modes: mosaic=0 rejects, mosaic=1 plots 1x (priority-gated, !skip), mosaic=2 full HD.
  for (auto& l : lines) { l.io.mode7 = {256, 0, 0, 256}; l.io.bg1.mosaicEnable = true; l.io.mosaic.size = 4; }
  above.assign(w2 * 2u, lo); below.assign(w2 * 2u, hi);
  auto snap_a = above, snap_b = below;
  CHECK(!render_mode7_hd_line(lines, 2, false, {2, 1, 1, 0}, groups, bufs) && above == snap_a && below == snap_b);
  CHECK(render_mode7_hd_line(lines, 2, false, {2, 1, 1, 1}, groups, bufs));
  CHECK(above[2] == bg1_a && above[3] == bg1_a && above[w2 + 2] == bg1_a && above[w2 + 3] == bg1_a);
  CHECK(above[4] == bg1_b && above[6] == lo && above[7] == lo && below[2] == hi);
  above.assign(w2 * 2u, lo);
  CHECK(render_mode7_hd_line(lines, 2, false, {2, 1, 1, 2}, groups, bufs) && above[2] == bg1_a && above[3] == bg1_b);

  // Valid no-ops & fail-closed validation checks without mutating buffers.
  for (auto& l : lines) { l.io.bg1.mosaicEnable = false; l.io.mosaic.size = 1; }
  above.assign(w2 * 2u, lo); below.assign(w2 * 2u, hi); snap_a = above; snap_b = below;
  lines[2].io.displayDisable = true;
  CHECK(render_mode7_hd_line(lines, 2, false, {2, 1, 1, 1}, groups, bufs) && above == snap_a && below == snap_b);
  lines[2].io.displayDisable = false; lines[2].io.bg1.aboveEnable = false; lines[2].io.bg1.belowEnable = false;
  CHECK(render_mode7_hd_line(lines, 2, false, {2, 1, 1, 1}, groups, bufs) && above == snap_a && below == snap_b);
  lines[2].io.bg1.aboveEnable = true; lines[2].io.bg1.belowEnable = true;
  std::array<HdMode7LineState, 241> over{};
  auto bad = [&](std::span<const HdMode7LineState> ls, std::uint32_t yy, HdMode7Settings st, HdMode7RenderBuffers b) {
    return !render_mode7_hd_line(ls, yy, false, st, groups, b) && above == snap_a && below == snap_b;
  };
  CHECK(bad({}, 0, {2, 1, 1, 1}, bufs) && bad(over, 0, {2, 1, 1, 1}, bufs) && bad(lines, 240, {2, 1, 1, 1}, bufs));
  CHECK(bad(lines, 2, {0, 1, 1, 1}, bufs) && bad(lines, 2, {11, 1, 1, 1}, bufs) && bad(lines, 2, {2, 0, 1, 1}, bufs));
  CHECK(bad(lines, 2, {2, 11, 1, 1}, bufs) && bad(lines, 2, {5, 4, 1, 1}, bufs) && bad(lines, 2, {2, 1, 1, 3}, bufs));
  lines[2].io.mode7.repeat = 4; CHECK(bad(lines, 2, {2, 1, 1, 1}, bufs)); lines[2].io.mode7.repeat = 0;
  const HdMode7RenderBuffers bad_bufs[] = {
      {std::span<const std::uint16_t>(vram).first(kMode7VramWords - 1u), cgram, luma, {}, {}, above, below},
      {vram, std::span<const std::uint16_t>(cgram).first(kMode7CgramWords - 1u), luma, {}, {}, above, below},
      {vram, cgram, std::span<const std::uint32_t>(luma).first(kMode7LumaTableSize - 1u), {}, {}, above, below},
      {vram, cgram, luma, {}, {}, std::span<HdPixel>(above).first(above.size() - 1u), below},
      {vram, cgram, luma, {}, {}, above, std::span<HdPixel>(below).first(below.size() - 1u)},
      {vram, cgram, luma, std::span<const bool>(win_a).first(255u), {}, above, below},
      {vram, cgram, luma, {}, std::span<const bool>(win_b).first(255u), above, below},
  };
  for (const auto& b : bad_bufs) CHECK(bad(lines, 2, {2, 1, 1, 1}, b));
  return true;
}

bool test_widescreen_mode7() {
  auto lines = make_frame(true);
  for (auto& l : lines) l.io.mode7 = {256, 0, 0, 256};
  HdMode7Coords c{7, 9};
  CHECK(sample_mode7_hd_coords(lines, 40, {40, 40}, 2, -64, 1, 1, c, 64) && (c == HdMode7Coords{-64, 40}) &&
        sample_mode7_hd_coords(lines, 40, {40, 40}, 2, 319, 1, 1, c, 64) && (c == HdMode7Coords{319, 40}));
  lines[40].io.mode7.hflip = true;
  CHECK(sample_mode7_hd_coords(lines, 40, {40, 40}, 2, -64, 1, 1, c, 64) && (c == HdMode7Coords{319, 40}) &&
        sample_mode7_hd_coords(lines, 40, {40, 40}, 2, 319, 1, 1, c, 64) && (c == HdMode7Coords{-64, 40}));
  lines[40].io.mode7.hflip = false;
  auto bad_c = [&](int x, std::uint32_t ws) {
    HdMode7Coords out{7, 9};
    return !sample_mode7_hd_coords(lines, 40, {40, 40}, 2, x, 1, 1, out, ws) && (out == HdMode7Coords{0, 0});
  };
  CHECK(bad_c(-65, 64) && bad_c(320, 64) && bad_c(0, 385) && bad_c(0, 0xffffffffu));

  const HdPixel bg{HdSource::COL, 1, 0x111111u}, p4{HdSource::BG2, 4, 0x444444u}, p5{HdSource::BG1, 5, 0x112233u},
      p5b{HdSource::BG2, 5, 0x555555u}, p6{HdSource::BG2, 6, 0x667788u}, hi{HdSource::OBJ1, 10, 0xabcdefu};
  constexpr std::uint32_t kWs = 64u;
  constexpr std::size_t kW = static_cast<std::size_t>(kMode7ScreenWidth) + 2u * kWs;
  constexpr std::size_t kS2 = kW * 2u, kS3 = kW * 3u, kS4 = kW * 4u;
  std::vector<HdPixel> b2(kS2 * 2u, bg), b3(kS3 * 3u, bg), b4(kS4 * 4u, bg);
  auto plt = [](std::span<HdPixel> t, std::uint32_t s, int x, HdPixel px, std::uint32_t ws = 64u) {
    return plot_mode7_hd(t, s, x, px, false, false, false, false, ws);
  };
  CHECK(plt(b2, 2, -64, p5) && plt(b2, 2, 319, p6) && b2[0] == p5 && b2[1] == p5 && b2[kS2] == p5 && b2[kS2 + 1] == p5 &&
        b2[766] == p6 && b2[767] == p6 && b2[kS2 + 766] == p6 && b2[kS2 + 767] == p6);
  CHECK(plt(b2, 2, -64, p4) && plt(b2, 2, -64, p5b) && b2[0] == p5 && b2[kS2 + 1] == p5 &&
        plt(b2, 2, -64, p6) && b2[0] == p6 && b2[kS2 + 1] == p6);
  for (int x : {-1, -2, 319}) {
    CHECK(plot_mode7_hd(b3, 3, x, p5, true, false, false, false, kWs) &&
          plot_mode7_hd(b3, 3, x, p6, true, true, false, false, kWs));
  }
  for (std::size_t r = 0; r < 3u; ++r) {
    CHECK(b3[r * kS3 + 189] == p5 && b3[r * kS3 + 190] == p5 && b3[r * kS3 + 191] == p6 &&
          b3[r * kS3 + 186] == p5 && b3[r * kS3 + 187] == p6 && b3[r * kS3 + 188] == p6 &&
          b3[r * kS3 + 1149] == p5 && b3[r * kS3 + 1150] == p5 && b3[r * kS3 + 1151] == p6);
  }
  // Regression for upstream line.cpp missing +2*ws in interlace+field priority/row offsets.
  const std::size_t xbase4 = (10u + kWs) * 4u, buggy_off = 2u * static_cast<std::size_t>(kMode7ScreenWidth) * 4u + xbase4;
  b4[buggy_off] = hi;
  CHECK(plot_mode7_hd(b4, 4, 10, p5, false, false, true, true, kWs) && b4[buggy_off] == hi);
  for (std::size_t xs = 0; xs < 4u; ++xs) {
    CHECK(b4[xbase4 + xs] == bg && b4[kS4 + xbase4 + xs] == bg &&
          b4[2 * kS4 + xbase4 + xs] == p5 && b4[3 * kS4 + xbase4 + xs] == p5);
  }
  const auto b2_snap = b2;
  CHECK(!plt(b2, 2, 0, p6, 385) && !plt(b2, 2, 0, p6, 0xffffffffu) && !plt(b2, 2, -65, p6) && !plt(b2, 2, 320, p6) &&
        !plt(b2, 0, 0, p6) && !plt(b2, 11, 0, p6) && !plt(std::span<HdPixel>(b2).first(b2.size() - 1u), 2, 0, p6) && b2 == b2_snap);

  std::vector<std::uint16_t> vram(kMode7VramWords, 0u);
  std::array<std::uint16_t, kMode7CgramWords> cgram{};
  std::vector<std::uint32_t> luma(kMode7LumaTableSize, 0u);
  auto set_px = [&](std::uint8_t tile, int px, int py, std::uint8_t pal) {
    vram[static_cast<std::size_t>((static_cast<int>(tile) << 6) + ((py & 7) << 3) + (px & 7))] = static_cast<std::uint16_t>(pal) << 8;
  };
  auto set_col = [&](std::uint8_t pal, std::uint16_t c15, std::uint32_t rgb) { cgram[pal] = c15; luma[c15] = rgb; };
  vram[120] = 1u; vram[0] = 2u; vram[39] = 3u;
  set_px(1, 0, 1, 0x11u); set_px(1, 1, 1, 0x14u); set_px(1, 0, 2, 0x91u); set_px(1, 1, 2, 0x15u);
  set_px(2, 0, 1, 0x12u); set_px(2, 0, 2, 0x92u);
  set_px(3, 6, 1, 0x13u); set_px(3, 7, 1, 0x93u); set_px(3, 6, 2, 0x93u); set_px(3, 7, 2, 0x13u);
  set_col(0x11u, 0x11u, 0x102030u); set_col(0x91u, 0x12u, 0x405060u); set_col(0x14u, 0x13u, 0x304050u);
  set_col(0x15u, 0x14u, 0x607080u); set_col(0x12u, 0x15u, 0x223344u); set_col(0x92u, 0x16u, 0x556677u);
  set_col(0x13u, 0x17u, 0x334455u); set_col(0x93u, 0x18u, 0x667788u);
  for (auto& l : lines) { l.io.bg1 = {true, true, HdTileMode::Mode7, {4, 0}, false}; l.io.bg2 = {true, true, HdTileMode::Mode7, {2, 8}, false}; }
  const HdMode7LineGroups groups{};
  const HdPixel c_l0{HdSource::BG1, 4, 0x102030u}, c_l1{HdSource::BG1, 4, 0x405060u}, c_m0{HdSource::BG1, 4, 0x223344u},
      c_r0{HdSource::BG1, 4, 0x334455u}, c_r1{HdSource::BG1, 4, 0x667788u},
      e_l1{HdSource::BG2, 8, 0x102030u}, e_m1{HdSource::BG2, 8, 0x223344u}, e_r0{HdSource::BG2, 8, 0x334455u};
  std::vector<HdPixel> above(kS2 * 2u, hi), below(kS2 * 2u, hi);
  HdMode7RenderBuffers bufs{vram, cgram, luma, {}, {}, above, below};
  const HdMode7WsOptions ws64{kWs, 0, 128, 0, 0};

  CHECK(render_mode7_hd_line(lines, 2, false, {2, 1, 1, 1}, groups, bufs, ws64) &&
        above[0] == c_l0 && above[1] == c_l0 && above[kS2] == c_l1 && above[kS2 + 1] == c_l1 &&
        above[kWs * 2u] == c_m0 && above[766] == c_r0 && above[767] == c_r1 && above[kS2 + 766] == c_r1 && above[kS2 + 767] == c_r0);
  above.assign(kS2 * 2u, c_l0); below.assign(kS2 * 2u, bg);
  CHECK(render_mode7_hd_line(lines, 2, true, {2, 1, 1, 1}, groups, bufs, ws64) &&
        above[0] == c_l0 && above[kS2] == e_l1 && above[kS2 + kWs * 2u] == e_m1 && above[766] == c_l0 && above[767] == e_r0);
  above.assign(kS2 * 2u, bg); below.assign(kS2 * 2u, bg);
  CHECK(render_mode7_hd_line(lines, 2, false, {2, 2, 1, 1}, groups, bufs, ws64) &&
        (above[0] == c_l0) && (above[1] == HdPixel{HdSource::BG1, 4, 0x203040u}) &&
        (above[kS2 + 1] == HdPixel{HdSource::BG1, 4, 0x506070u}) && (above[766] == c_r0) && (above[767] == c_r1) &&
        (above[kS2 + 766] == c_r1) && (above[kS2 + 767] == c_r0));
  for (auto& l : lines) { l.io.bg1.mosaicEnable = true; l.io.mosaic.size = 4; }
  above.assign(kS2 * 2u, bg); below.assign(kS2 * 2u, hi);
  CHECK(render_mode7_hd_line(lines, 2, false, {2, 1, 1, 1}, groups, bufs, ws64) &&
        above[0] == c_l0 && above[1] == c_l0 && above[kS2] == c_l0 && above[kS2 + 1] == c_l0 &&
        above[766] == c_r0 && above[767] == c_r0 && above[kS2 + 766] == c_r0 && above[kS2 + 767] == c_r0 && below[0] == hi);
  for (auto& l : lines) { l.io.bg1.mosaicEnable = false; l.io.mosaic.size = 1; }

  std::array<bool, kW> win_a{}, win_b{};
  win_a[0] = true; win_b[383] = true; win_b[10u + kWs] = true;
  bufs.window_above = win_a; bufs.window_below = win_b;
  auto run_ig = [&](std::uint32_t ig, std::uint8_t ma, std::uint8_t mb) {
    above.assign(kS2 * 2u, hi); below.assign(kS2 * 2u, hi);
    return render_mode7_hd_line(lines, 2, false, {2, 1, 1, 1}, groups, bufs, {kWs, ig, 10, ma, mb});
  };
  CHECK(run_ig(0, 2, 0) && above[0] == hi && below[0] == c_l0 && above[766] == c_r0 && below[766] == hi);
  CHECK(run_ig(1, 2, 0) && above[0] == c_l0 && below[0] == c_l0 && below[766] == hi);
  CHECK(run_ig(2, 2, 0) && above[0] == c_l0 && below[0] == hi && below[766] == hi);
  CHECK(run_ig(3, 1, 3) && above[0] == c_l0 && below[0] == hi);

  constexpr std::size_t kW0 = static_cast<std::size_t>(kMode7ScreenWidth) * 2u;
  std::vector<HdPixel> a_def(kW0 * 2u, hi), b_def(kW0 * 2u, hi), a_exp(kW0 * 2u, hi), b_exp(kW0 * 2u, hi);
  CHECK(render_mode7_hd_line(lines, 2, false, {2, 1, 1, 1}, groups, {vram, cgram, luma, {}, {}, a_def, b_def}) &&
        render_mode7_hd_line(lines, 2, false, {2, 1, 1, 1}, groups, {vram, cgram, luma, {}, {}, a_exp, b_exp}, {0, 0, 128, 0, 0}) &&
        a_def == a_exp && b_def == b_exp && a_def[0] == c_m0);
  const auto sa = above, sb = below;
  auto bad_r = [&](HdMode7RenderBuffers b, HdMode7WsOptions o) {
    return !render_mode7_hd_line(lines, 2, false, {2, 1, 1, 1}, groups, b, o) && above == sa && below == sb;
  };
  CHECK(bad_r(bufs, {385, 0, 128, 0, 0}) && bad_r(bufs, {0xffffffffu, 0, 128, 0, 0}) &&
        bad_r({vram, cgram, luma, std::span<const bool>(win_a).first(kW - 1u), {}, above, below}, ws64) &&
        bad_r({vram, cgram, luma, {}, std::span<const bool>(win_b).first(kW - 1u), above, below}, ws64) &&
        bad_r({vram, cgram, luma, {}, {}, std::span<HdPixel>(above).first(above.size() - 1u), below}, ws64) &&
        bad_r({vram, cgram, luma, {}, {}, above, std::span<HdPixel>(below).first(below.size() - 1u)}, ws64));
  return true;
}
}  // namespace

int main() {
  if (!test_groups() || !test_offsets() || !test_monotonic_abcd() || !test_fallback() || !test_lerp() ||
      !test_direct_color() || !test_coords() || !test_texel() || !test_dispatch() || !test_plot_hd() ||
      !test_render_line() || !test_widescreen_mode7()) {
    return 1;
  }
  std::printf("bsnes_hd_mode7: groups=ok offsets=ok monotonic_abcd=ok fallback=ok lerp=ok direct_color=ok coords=ok texel=ok dispatch=ok plot_hd=ok render_line=ok widescreen=ok\n");
  return 0;
}
