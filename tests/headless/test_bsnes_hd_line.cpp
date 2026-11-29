// SPDX-License-Identifier: AGPL-3.0-or-later

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <vector>
#include "core/bsnes_hd_line.hpp"

namespace {

using namespace snes2dhd;

bool check_eq(std::uint32_t got, std::uint32_t want, const char* label) {
  if (got == want) return true;
  std::cerr << "FAIL " << label << ": got=0x" << std::hex << got << " want=0x" << want
            << std::dec << "\n";
  return false;
}

std::uint32_t ref_blend(std::uint32_t x, std::uint32_t y, bool math_mode, bool halve) {
  std::uint32_t out = 0;
  for (int shift : {16, 8, 0}) {
    const int a = static_cast<int>((x >> shift) & 255u);
    const int b = static_cast<int>((y >> shift) & 255u);
    int v = math_mode ? std::max(0, a - b) : (halve ? (a + b) : std::min(255, a + b));
    if (halve) v >>= 1;
    out |= static_cast<std::uint32_t>(v) << shift;
  }
  return out;
}

bool test_blend() {
  bool ok = true;
  ok &= check_eq(blend_hd_color(0x00FF80FEu, 0x00018002u, false, false), 0x00FFFFFFu, "add sat");
  ok &= check_eq(blend_hd_color(0x0000FE80u, 0x00000180u, false, false), 0x0000FFFFu, "add carry1");
  ok &= check_eq(blend_hd_color(0x00000180u, 0x00000080u, false, false), 0x000001FFu, "add carry2");
  ok &= check_eq(blend_hd_color(0x000101FFu, 0x000000FFu, false, true), 0x000000FFu, "add halve");
  ok &= check_eq(blend_hd_color(0x00000100u, 0x00000001u, true, false), 0x00000100u, "sub borrow");
  ok &= check_eq(blend_hd_color(0x00000000u, 0x00FFFFFFu, true, false), 0x00000000u, "sub clamp");
  ok &= check_eq(blend_hd_color(0x00FF0501u, 0x00010202u, true, true), 0x007F0100u, "sub halve");
  ok &= check_eq(blend_hd_color(0xFF102030u, 0xFF010203u, false, false), 0x00112233u, "alpha add");
  ok &= check_eq(blend_hd_color(0xFF102030u, 0xFF010203u, true, false), 0x000F1E2Du, "alpha sub");

  constexpr std::array<std::uint32_t, 7> kVals{0u, 1u, 2u, 127u, 128u, 254u, 255u};
  for (std::uint32_t r0 : kVals) {
    for (std::uint32_t g0 : kVals) {
      for (std::uint32_t b0 : kVals) {
        const std::uint32_t x = (r0 << 16) | (g0 << 8) | b0;
        const std::uint32_t y = (b0 << 16) | ((255u - r0) << 8) | g0;
        for (bool m : {false, true}) {
          for (bool h : {false, true}) {
            if (!check_eq(blend_hd_color(x, y, m, h), ref_blend(x, y, m, h), "boundary"))
              return false;
          }
        }
      }
    }
  }
  std::uint32_t rng = 0x12345678u;
  auto next = [&]() { return rng = rng * 1664525u + 1013904223u; };
  for (int i = 0; i < 512; ++i) {
    const std::uint32_t x = next();
    const std::uint32_t y = next();
    for (bool m : {false, true}) {
      for (bool h : {false, true}) {
        if (!check_eq(blend_hd_color(x, y, m, h), ref_blend(x, y, m, h), "lcg")) return false;
      }
    }
  }
  return ok;
}

bool test_compose() {
  bool ok = true;
  HdLineColorMath math{};
  math.enable[HdSource::BG1] = true;
  const HdPixel above{HdSource::BG1, 1, 0xFF204060u};
  const HdPixel below_col{HdSource::COL, 0, 0x00102030u};
  const HdPixel below_bg2{HdSource::BG2, 1, 0x00102030u};

  ok &= check_eq(compose_hd_line_pixel(math, above, below_bg2, false, false, 0x000A0B0Cu), 0u,
                 "win none");
  ok &= check_eq(compose_hd_line_pixel(math, above, below_bg2, true, false, 0x000A0B0Cu),
                 0x00204060u, "win above only");
  ok &= check_eq(compose_hd_line_pixel(math, HdPixel{HdSource::BG2, 1, 0x00204060u}, below_bg2,
                                       true, true, 0x000A0B0Cu),
                 0x00204060u, "math disabled");
  ok &= check_eq(compose_hd_line_pixel(math, HdPixel{7, 1, 0xFF204060u}, below_bg2, true, true,
                                       0x000A0B0Cu),
                 0x00204060u, "source oob");

  math.halve = true;
  ok &= check_eq(compose_hd_line_pixel(math, above, below_bg2, false, true, 0x00102030u),
                 0x00102030u, "no halve when !window_above");
  ok &= check_eq(compose_hd_line_pixel(math, above, below_bg2, true, true, 0x00102030u),
                 0x00183048u, "halve on fixed color");
  math.blend_mode = true;
  ok &= check_eq(compose_hd_line_pixel(math, above, below_col, true, true, 0u), 0x00306090u,
                 "no halve on below COL");
  ok &= check_eq(compose_hd_line_pixel(math, above, below_bg2, true, true, 0u), 0x00183048u,
                 "halve on below BG2");
  math.math_mode = true;
  math.halve = false;
  ok &= check_eq(compose_hd_line_pixel(math, above, below_bg2, true, true, 0u), 0x00102030u,
                 "sub without halve");
  math.halve = true;
  ok &= check_eq(compose_hd_line_pixel(math, above, below_bg2, true, true, 0u), 0x00081018u,
                 "sub with halve");
  return ok;
}

bool test_avg_bg_color() {
  bool ok = true;
  std::vector<std::uint32_t> luma(kMode7LumaTableSize, 0u);
  luma[0] = 0xFF000000u;
  luma[1] = 0xFF000014u;  // 20
  luma[2] = 0xFF000028u;  // 40
  luma[3] = 0xFF00003Cu;  // 60
  luma[4] = 0xFF000050u;  // 80
  luma[5] = 0xFF00001Eu;  // 30
  luma[6] = 0xFF000064u;  // (0,0,100)
  luma[7] = 0xFF1E1E74u;  // (30,30,116): L1 = 76
  luma[8] = 0xFF1E1E75u;  // (30,30,117): L1 = 77

  std::vector<HdLineGradientState> lines(5);
  for (std::size_t i = 0; i < lines.size(); ++i) lines[i].fixed_color = static_cast<std::uint16_t>(i);
  std::vector<HdLineGradientState> too_many(kMode7ScanlineCount + 1);

  ok &= check_eq(avg_hd_bg_color({}, 0, 2, 1, 0, luma), 0u, "empty");
  ok &= check_eq(avg_hd_bg_color(too_many, 0, 2, 1, 0, luma), 0u, "too_many");
  ok &= check_eq(avg_hd_bg_color(lines, 5, 2, 1, 0, luma), 0u, "y oob");
  ok &= check_eq(avg_hd_bg_color(lines, 0, 0, 1, 0, luma), 0u, "scale 0");
  ok &= check_eq(avg_hd_bg_color(lines, 0, kMode7MaxScale + 1, 1, 0, luma), 0u, "scale > max");
  ok &= check_eq(avg_hd_bg_color(lines, 0, 2, 1, 2, luma), 0u, "offset >= scale");
  ok &= check_eq(avg_hd_bg_color(lines, 0, 2, 1, 0, std::span(luma).first(100)), 0u, "short luma");

  ok &= check_eq(avg_hd_bg_color(lines, 2, 2, 0, 0, luma), 0x000028u, "dist 0");
  auto disabled = lines;
  disabled[2].display_disable = true;
  ok &= check_eq(avg_hd_bg_color(disabled, 2, 2, 1, 0, luma), 0x000028u, "cur disabled");

  ok &= check_eq(avg_hd_bg_color(lines, 2, 2, 1, 0, luma), 0x000024u, "grad off0");
  ok &= check_eq(avg_hd_bg_color(lines, 2, 2, 1, 1, luma), 0x00002Cu, "grad off1");

  ok &= check_eq(avg_hd_bg_color(lines, 0, 4, 1, 0, luma), 0x000000u, "top hd_y 0");
  std::vector<HdLineGradientState> top_lines(2);
  top_lines[0].fixed_color = 0;
  top_lines[1].fixed_color = 5;
  ok &= check_eq(avg_hd_bg_color(top_lines, 0, 2, 1, 1, luma), 0x00000Au, "top neg div");
  ok &= check_eq(avg_hd_bg_color(lines, 4, 2, 1, 1, luma), 0x000050u, "bottom edge");

  std::vector<HdLineGradientState> thresh(3);
  thresh[0].fixed_color = 6;
  thresh[1].fixed_color = 6;
  thresh[2].fixed_color = 7;
  ok &= check_eq(avg_hd_bg_color(thresh, 1, 1, 1, 0, luma), 0x000A0A69u, "l1 76 accept");
  thresh[2].fixed_color = 8;
  ok &= check_eq(avg_hd_bg_color(thresh, 1, 1, 1, 0, luma), 0x00000064u, "l1 77 dL reject");
  thresh[0].fixed_color = 8;
  thresh[2].fixed_color = 7;
  ok &= check_eq(avg_hd_bg_color(thresh, 1, 1, 1, 0, luma), 0x00000064u, "l1 77 uL reject");

  std::vector<HdLineGradientState> base(3);
  base[0].fixed_color = 0;
  base[1].fixed_color = 2;
  base[2].fixed_color = 3;
  ok &= check_eq(avg_hd_bg_color(base, 1, 1, 1, 0, luma), 0x000021u, "mismatch baseline");
  auto check_mismatch = [&](auto mutate, const char* label) {
    for (std::size_t idx : {std::size_t{0}, std::size_t{2}}) {
      auto copy = base;
      mutate(copy[idx]);
      ok &= check_eq(avg_hd_bg_color(copy, 1, 1, 1, 0, luma), 0x000028u, label);
    }
  };
  check_mismatch([](HdLineGradientState& s) { s.display_disable = true; }, "mismatch disp");
  check_mismatch([](HdLineGradientState& s) { s.col.halve = true; }, "mismatch halve");
  check_mismatch([](HdLineGradientState& s) { s.col.math_mode = true; }, "mismatch math");
  check_mismatch([](HdLineGradientState& s) { s.col.blend_mode = true; }, "mismatch blend");
  for (std::size_t i = 0; i < 7; ++i) {
    check_mismatch([i](HdLineGradientState& s) { s.col.enable[i] = true; }, "mismatch enable");
  }
  for (std::size_t i = 0; i < 4; ++i) {
    check_mismatch([i](HdLineGradientState& s) { s.bg_tile_mode[i] = HdTileMode::Mode7; },
                   "mismatch tile");
  }

  ok &= check_eq(avg_hd_bg_color(lines, 2, 2, 0xFFFFFFFFu, 0, luma), 0x000023u, "overflow dist");
  return ok;
}

}  // namespace

int main() {
  if (!test_blend() || !test_compose() || !test_avg_bg_color()) return 1;
  std::cout << "bsnes_hd_line: ok\n";
  return 0;
}
