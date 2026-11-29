// SPDX-License-Identifier: AGPL-3.0-or-later
#include <core/core.hpp>
#include <sfc/sfc.hpp>
#include <nall/hash/sha256.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace {
using snes2dhd::Frame;
using snes2dhd::HdMode7Settings;

constexpr std::array<std::uint32_t, 4> kColors = {0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFF00u};
struct Mat { float a, b, c, d; };

int fail(const char* msg) { std::fprintf(stderr, "mode7_hd FAIL: %s\n", msg); return 1; }
std::size_t entry_count() { return ares::SuperFamicom::Thread::EntryPoints().size(); }

std::string hash_frame(const Frame& f) {
  nall::Hash::SHA256 sha;
  sha.input(std::span<const u8>(reinterpret_cast<const u8*>(f.pixels.data()), f.pixels.size() * sizeof(std::uint32_t)));
  return static_cast<const char*>(sha.digest());
}

bool run_steady(const std::string& rom, HdMode7Settings st, Frame& out, const char* label) {
  snes2dhd::set_hd_mode7(st);
  if (auto err = snes2dhd::load(rom); !err.empty()) {
    std::fprintf(stderr, "mode7_hd FAIL (%s): load: %s\n", label, err.c_str());
    return false;
  }
  (void)snes2dhd::run_frame();
  const Frame f2 = snes2dhd::run_frame();
  out = snes2dhd::run_frame();
  const std::size_t ran = entry_count();
  snes2dhd::unload();
  if (ran != 0 || entry_count() != 0 || out.pixels.size() != static_cast<std::size_t>(out.width) * out.height ||
      out.width != f2.width || out.height != f2.height || out.pixels != f2.pixels) return fail(label), false;
  return true;
}

float recip_lerp(int y_a, float v_a, int y_b, float v_b, float yf) {
  const float pa = static_cast<float>(y_a), pb = static_cast<float>(y_b);
  if (v_a == v_b || yf == pa || pa == pb) return v_a;
  if (yf == pb) return v_b;
  return 1.0f / ((1.0f / v_a) + ((1.0f / v_b) - (1.0f / v_a)) / (pb - pa) * (yf - pa));
}

template <typename Fn>
bool check_analytic(const Frame& f, std::uint32_t scale, Fn&& eval_mat, const char* label,
                    std::uint32_t widescreen = 0) {
  const std::uint32_t w = (256u + 2u * widescreen) * scale, h = 224u * scale;
  if (f.width != w || f.height != h) return fail(label), false;
  const float sf = static_cast<float>(scale);
  for (std::uint32_t y_hd = 0; y_hd < h; ++y_hd) {
    const int y = static_cast<int>(y_hd / scale) + 1;
    const float yf = static_cast<float>(y) + static_cast<float>(y_hd % scale) / sf - 0.5f;
    const Mat m = eval_mat(y, yf);
    const std::size_t row = static_cast<std::size_t>(y_hd) * w;
    for (std::uint32_t x_hd = 0; x_hd < w; ++x_hd) {
      const float xf = static_cast<float>(x_hd / scale) - static_cast<float>(widescreen) +
                       static_cast<float>(x_hd % scale) / sf - 0.5f;
      const int px = static_cast<int>((m.b * yf + m.a * xf) / 256.0f);
      const int py = static_cast<int>((m.d * yf + m.c * xf) / 256.0f);
      const std::uint32_t tile = static_cast<std::uint32_t>((((py >> 3) & 1) << 1) | ((px >> 3) & 1));
      if (f.pixels[row + x_hd] != kColors[tile]) {
        std::fprintf(stderr, "mode7_hd FAIL (%s) at (%u,%u): got 0x%08x want 0x%08x\n",
                     label, x_hd, y_hd, f.pixels[row + x_hd], kColors[tile]);
        return false;
      }
    }
  }
  return true;
}

bool block_uniform(const Frame& f, std::uint32_t blk) {
  if (blk == 0u || f.width == 0u || f.height == 0u || f.width % blk != 0u || f.height % blk != 0u) return false;
  for (std::uint32_t by = 0; by < f.height; by += blk)
    for (std::uint32_t bx = 0; bx < f.width; bx += blk) {
      const std::uint32_t c0 = f.pixels[static_cast<std::size_t>(by) * f.width + bx];
      for (std::uint32_t dy = 0; dy < blk; ++dy)
        for (std::uint32_t dx = 0; dx < blk; ++dx)
          if (f.pixels[static_cast<std::size_t>(by + dy) * f.width + bx + dx] != c0) return false;
    }
  return true;
}

bool check_grad_win(const Frame& f, std::uint32_t bg_grad, std::uint32_t wind_rad, const char* label,
                    std::uint32_t widescreen = 0, std::optional<bool> force_color_math = std::nullopt) {
  if (f.width != (256u + 2u * widescreen) * 2u || f.height != 448u) return fail(label), false;
  auto blue = [](std::uint32_t y) {
    const std::uint32_t tg = (y - 1u) % 28u;
    return 0x88u + 8u * (tg <= 14u ? tg : 28u - tg);
  };
  auto wh0 = [](std::uint32_t y) {
    const std::uint32_t tw = (y - 1u) % 128u;
    return 40u + (tw <= 64u ? tw : 128u - tw);
  };
  for (std::uint32_t y_hd = 0; y_hd < 448u; ++y_hd) {
    const std::uint32_t y = y_hd / 2u + 1u, off = y_hd % 2u, hd_y = y * 2u + off;
    std::uint32_t b = blue(y);
    if (bg_grad > 0u) {
      std::uint32_t sum = b, cnt = 1u;
      for (std::uint32_t i = 1u; i <= bg_grad * 2u; ++i) {
        const std::uint32_t u_y = (hd_y - i) / 2u, d_y = (hd_y + i) / 2u;
        if (u_y < 1u || d_y > 224u) break;
        sum += blue(u_y) + blue(d_y);
        cnt += 2u;
      }
      b = sum / cnt;
    }
    std::uint32_t left = wh0(y) * 2u, right = (wh0(y) + 80u) * 2u + 1u;
    if (wind_rad > 0u) {
      std::uint32_t sl = wh0(y), sr = wh0(y) + 80u, cnt = 1u;
      for (std::uint32_t i = 1u; i <= wind_rad * 2u; ++i) {
        const std::uint32_t u_y = (hd_y - i) / 2u, d_y = (hd_y + i) / 2u;
        if (u_y < 1u || d_y > 224u) break;
        sl += wh0(u_y) + wh0(d_y);
        sr += (wh0(u_y) + 80u) + (wh0(d_y) + 80u);
        cnt += 2u;
      }
      left = (sl * 2u) / cnt;
      right = (sr * 2u) / cnt + 1u;
    }
    left += widescreen * 2u;
    right += widescreen * 2u;
    const std::size_t row = static_cast<std::size_t>(y_hd) * f.width;
    for (std::uint32_t x = 0; x < f.width; ++x) {
      const std::uint32_t want = force_color_math.value_or(x >= left && x <= right) ? (0xFF880000u | b) : 0xFF880000u;
      if (f.pixels[row + x] != want) {
        std::fprintf(stderr, "mode7_hd FAIL (%s) at (%u,%u): got 0x%08x want 0x%08x\n",
                     label, x, y_hd, f.pixels[row + x], want);
        return false;
      }
    }
  }
  return true;
}

bool check_widescreen_markers(const Frame& plain, const Frame& marked, std::uint32_t scale,
                              std::uint32_t widescreen) {
  if (marked.width != plain.width || marked.height != plain.height) return false;
  for (std::uint32_t y = 0; y < plain.height; ++y) {
    const std::size_t row = static_cast<std::size_t>(y) * plain.width;
    const std::uint32_t marker = ((y / scale + 1u) / 4u) % 2u == 0u ? 0u : 255u;
    for (std::uint32_t x = 0; x < plain.width; ++x) {
      const auto pixel = plain.pixels[row + x];
      std::uint32_t expected = pixel;
      if (x / scale == widescreen - 1u || x / scale == widescreen + 256u) {
        auto tint = [&](unsigned shift) { return ((((pixel >> shift) & 255u) + marker) / 2u) << shift; };
        expected = 0xFF000000u | tint(16) | tint(8) | tint(0);
      }
      if (marked.pixels[row + x] != expected) {
        std::fprintf(stderr, "mode7_hd FAIL (widescreen markers) at (%u,%u): got 0x%08x want 0x%08x\n",
                     x, y, marked.pixels[row + x], expected);
        return false;
      }
    }
  }
  return true;
}

bool check_mode0_layers(const Frame& f, std::uint32_t widescreen, bool extend_bg, bool extend_obj) {
  constexpr std::uint32_t scale = 2;
  if (f.width != (256u + 2u * widescreen) * scale || f.height != 224u * scale) return false;
  // Unwritten OAM entries can appear in the first eight scanlines. Check the isolated sprite and the rest of the frame.
  for (std::uint32_t y = 8u * scale; y < f.height; ++y) {
    const std::size_t row = static_cast<std::size_t>(y) * f.width;
    const bool sprite_row = y / scale >= 16u && y / scale < 24u;
    for (std::uint32_t x = 0; x < f.width; ++x) {
      const int ppu_x = static_cast<int>(x / scale) - static_cast<int>(widescreen);
      const bool center = ppu_x >= 0 && ppu_x < 256;
      const bool sprite = sprite_row && ppu_x >= 252 && ppu_x < 260 && (center || extend_obj);
      const std::uint32_t expected = sprite ? 0xFFFF0000u : (center || extend_bg) ? 0xFF00FF00u : 0xFF0000FFu;
      if (f.pixels[row + x] != expected) {
        std::fprintf(stderr, "mode7_hd FAIL (Mode 0 layers) at (%u,%u): got 0x%08x want 0x%08x\n",
                     x, y, f.pixels[row + x], expected);
        return false;
      }
    }
  }
  return true;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 9) {
    std::fputs("usage: test_mode7_hd <flat.sfc> <hdma.sfc> <hdma-nonmono.sfc> <mosaic.sfc> <hdma-grad-win.sfc> "
               "<mode0-layers.sfc> <mode0-interlace.sfc> <mosaic-window.sfc>\n", stderr);
    return 2;
  }
  const std::string flat = argv[1], hdma = argv[2], nonmono = argv[3], mosaic = argv[4], grad_win = argv[5];

  // 1. Stock scale==0 invariant + scale=1,2,4 exact analytic rotated projection.
  Frame stock, flat_2x, flat_4x;
  auto flat_mat = [](int, float) { return Mat{384.0f, 128.0f, -128.0f, 384.0f}; };
  if (!run_steady(flat, {0, 1, 1, 1}, stock, "stock") || stock.width != 564u || stock.height != 242u)
    return fail("stock scale==0 invariant");
  for (std::uint32_t s : {1u, 2u, 4u}) {
    Frame f;
    if (!run_steady(flat, {s, 1, 1, 1}, f, "flat") ||
        !check_analytic(f, s, flat_mat, "flat")) return 1;
    if (s == 2u) flat_2x = std::move(f);
    if (s == 4u) flat_4x = std::move(f);
  }
  if (block_uniform(flat_2x, 2u)) return fail("scale=2 lacks subpixel detail");

  // 2. Real per-scanline HDMA perspective (p=0,1,2,4) + non-monotonic auto-fallback.
  auto hdma_mat = [](int ya, int yb, float yf) {
    const float v = recip_lerp(ya, static_cast<float>(128 + 4 * ya), yb, static_cast<float>(128 + 4 * yb), yf);
    return Mat{v, 0.0f, 0.0f, v};
  };
  Frame hp0, hp1, hp2, hp4, np0, np1, np4;
  if (!run_steady(hdma, {2, 1, 0, 1}, hp0, "hp0") ||
      !check_analytic(hp0, 2u, [&](int y, float yf) { return hdma_mat(std::max(1, y - 1), std::min(224, y + 1), yf); }, "hp0") ||
      !run_steady(hdma, {2, 1, 1, 1}, hp1, "hp1") ||
      !check_analytic(hp1, 2u, [&](int, float yf) { return hdma_mat(28, 197, yf); }, "hp1") || hp1.pixels == hp0.pixels ||
      !run_steady(hdma, {2, 1, 2, 1}, hp2, "hp2") ||
      !check_analytic(hp2, 2u, [&](int, float yf) { return hdma_mat(56, 169, yf); }, "hp2") || hp2.pixels == hp1.pixels ||
      !run_steady(hdma, {2, 1, 4, 1}, hp4, "hp4") || hp4.pixels != hp1.pixels) return fail("hdma perspective");
  if (!run_steady(nonmono, {2, 1, 0, 1}, np0, "np0") || !run_steady(nonmono, {2, 1, 1, 1}, np1, "np1") ||
      np1.pixels != np0.pixels || !run_steady(nonmono, {2, 1, 4, 1}, np4, "np4") || np4.pixels == np0.pixels ||
      !check_analytic(np4, 2u, [](int, float) { return Mat{240.0f, 0.0f, 0.0f, 240.0f}; }, "np4")) return fail("nonmono");

  // 3. Supersampling (supersample=2 at scale=2) exact 2x2 channel average of flat_4x.
  Frame ss2;
  if (!run_steady(flat, {2, 2, 1, 1}, ss2, "ss2") || ss2.width != 512u || ss2.height != 448u || ss2.pixels == flat_2x.pixels)
    return fail("supersample=2 setup");
  bool has_aa = false;
  for (std::uint32_t y = 0; y < 448u; ++y)
    for (std::uint32_t x = 0; x < 512u; ++x) {
      const std::size_t r0 = static_cast<std::size_t>(2u * y) * 1024u + 2u * x;
      const std::uint32_t p0 = flat_4x.pixels[r0], p1 = flat_4x.pixels[r0 + 1u],
                          p2 = flat_4x.pixels[r0 + 1024u], p3 = flat_4x.pixels[r0 + 1025u];
      auto avg = [&](int sh) { return (((p0 >> sh) & 0xFFu) + ((p1 >> sh) & 0xFFu) + ((p2 >> sh) & 0xFFu) + ((p3 >> sh) & 0xFFu)) / 4u; };
      const std::uint32_t r = avg(16), g = avg(8), b = avg(0);
      has_aa = has_aa || (r > 0u && r < 0xFFu) || (g > 0u && g < 0xFFu) || (b > 0u && b < 0xFFu);
      if (ss2.pixels[static_cast<std::size_t>(y) * 512u + x] != (0xFF000000u | (r << 16) | (g << 8) | b))
        return fail("supersample=2 average");
    }
  if (!has_aa) return fail("supersample=2 no anti-aliasing");

  // 4. Mosaic modes (mosaic=0,1,2 at scale=2).
  Frame mos0, mos1, mos2;
  if (!run_steady(mosaic, {2, 1, 1, 0}, mos0, "mos0") || mos0.width != 512u || mos0.height != 448u ||
      !block_uniform(mos0, 8u) ||
      std::all_of(mos0.pixels.begin(), mos0.pixels.end(), [&](std::uint32_t c) { return c == mos0.pixels[0]; }) ||
      !run_steady(mosaic, {2, 1, 1, 1}, mos1, "mos1") || mos1.width != 512u || mos1.height != 448u ||
      block_uniform(mos1, 8u) || !block_uniform(mos1, 2u) ||
      mos1.pixels == mos0.pixels || !run_steady(mosaic, {2, 1, 1, 2}, mos2, "mos2") || mos2.pixels != flat_2x.pixels)
    return fail("mosaic modes");

  // 5. Save-state + scale 0<->2 toggle + reload determinism + Thread::EntryPoints cleanup.
  auto step = [](int n) -> const Frame& { for (int i = 1; i < n; ++i) (void)snes2dhd::run_frame(); return snes2dhd::run_frame(); };
  snes2dhd::set_hd_mode7({2, 1, 1, 1});
  if (!snes2dhd::load(hdma).empty()) return fail("save_state load");
  (void)step(3);
  const auto state = snes2dhd::save_state();
  const std::string hash_a = hash_frame(step(2));
  snes2dhd::set_hd_mode7({0, 1, 1, 1});
  const Frame toggled = step(2);
  snes2dhd::set_hd_mode7({2, 1, 1, 1});
  if (state.empty() || toggled.width != 564u || toggled.height != 242u || !snes2dhd::load_state(state).empty())
    return fail("save_state toggle/load");
  const std::string hash_b = hash_frame(step(2));
  const std::size_t entries_ss = entry_count();
  snes2dhd::unload();
  if (hash_b != hash_a || entries_ss != 0 || entry_count() != 0) return fail("save_state roundtrip");

  std::array<std::string, 2> saved;
  const std::pair<std::string, HdMode7Settings> runs[2] = {{flat, {2, 1, 1, 1}}, {hdma, {0, 1, 1, 1}}};
  for (int round = 0; round < 2; ++round)
    for (int i = 0; i < 2; ++i) {
      Frame f;
      if (!run_steady(runs[i].first, runs[i].second, f, "reload")) return 1;
      const std::string h = hash_frame(f);
      if (round == 0) saved[static_cast<std::size_t>(i)] = h;
      else if (h != saved[static_cast<std::size_t>(i)]) return fail("reload repeatability");
    }
  // 6. HDMA COLDATA line gradients + WH0/WH1 color-window smoothing.
  Frame gw_stock0, gw_stock2, gw00, gw20, gw02, gw22;
  if (!run_steady(grad_win, {0, 1, 1, 1, 0, 0}, gw_stock0, "gw_stock0") ||
      !run_steady(grad_win, {0, 1, 1, 1, 2, 2}, gw_stock2, "gw_stock2") ||
      gw_stock0.width != 564u || gw_stock0.height != 242u || gw_stock2.pixels != gw_stock0.pixels)
    return fail("hdma_grad_win stock invariant");
  if (!run_steady(grad_win, {2, 1, 1, 1, 0, 0}, gw00, "gw00") || !check_grad_win(gw00, 0u, 0u, "gw00") ||
      !run_steady(grad_win, {2, 1, 1, 1, 2, 0}, gw20, "gw20") || !check_grad_win(gw20, 2u, 0u, "gw20") ||
      !run_steady(grad_win, {2, 1, 1, 1, 0, 2}, gw02, "gw02") || !check_grad_win(gw02, 0u, 2u, "gw02") ||
      !run_steady(grad_win, {2, 1, 1, 1, 2, 2}, gw22, "gw22") || !check_grad_win(gw22, 2u, 2u, "gw22"))
    return 1;
  auto at = [](const Frame& f, std::uint32_t x, std::uint32_t y) { return f.pixels[static_cast<std::size_t>(y) * 512u + x]; };
  if (at(gw00, 160, 14) != 0xFF8800C0u || at(gw00, 160, 15) != 0xFF8800C0u ||
      at(gw20, 160, 14) != 0xFF8800BEu || at(gw20, 160, 15) != 0xFF8800C1u ||
      at(gw00, 97, 18) != 0xFF880000u || at(gw00, 98, 18) == 0xFF880000u ||
      at(gw00, 259, 18) == 0xFF880000u || at(gw00, 260, 18) != 0xFF880000u ||
      at(gw02, 96, 18) != 0xFF880000u || at(gw02, 97, 18) == 0xFF880000u ||
      at(gw02, 258, 18) == 0xFF880000u || at(gw02, 259, 18) != 0xFF880000u ||
      at(gw02, 97, 19) != 0xFF880000u || at(gw02, 98, 19) == 0xFF880000u ||
      at(gw02, 259, 19) == 0xFF880000u || at(gw02, 260, 19) != 0xFF880000u)
    return fail("hdma_grad_win spot check");

  // 7. Mode 7-only widescreen keeps the projected tiles in both wings and draws markers at the original edges.
  constexpr std::uint32_t extension = 64u;
  HdMode7Settings wide{2, 1, 1, 1};
  wide.ws_mode = 1;
  wide.widescreen = extension;
  Frame wide_flat, marked;
  if (!run_steady(flat, wide, wide_flat, "wide_flat") || !check_analytic(wide_flat, 2u, flat_mat, "wide_flat", extension)) return 1;
  wide.ws_marker = 1;
  if (!run_steady(flat, wide, marked, "wide_marked") || !check_widescreen_markers(wide_flat, marked, 2u, extension))
    return fail("widescreen markers");

  // HDMA's window moves between [40,120] and [104,184]. Select stable inside and outside positions.
  wide.ws_marker = 0;
  Frame wide_window;
  if (!run_steady(grad_win, wide, wide_window, "wide_window") ||
      !check_grad_win(wide_window, 0u, 0u, "wide_window", extension)) return 1;
  wide.igwin = 3;
  for (bool inside : {true, false}) {
    wide.igwinx = inside ? extension + 112u : extension + 16u;
    Frame ignored;
    if (!run_steady(grad_win, wide, ignored, "wide_ignore_window") ||
        !check_grad_win(ignored, 0u, 0u, "wide_ignore_window", extension, inside)) return 1;
  }

  // 8. Mode 0 renders both layers into the wings, then clips each independently without shifting the center.
  const std::string mode0 = argv[6];
  HdMode7Settings layers{2, 1, 1, 1};
  Frame narrow, both_wide, clipped_obj, clipped_bg;
  if (!run_steady(mode0, layers, narrow, "mode0_narrow") || !check_mode0_layers(narrow, 0u, false, false))
    return fail("Mode 0 narrow layers");
  layers.ws_mode = 2;
  layers.widescreen = extension;
  if (!run_steady(mode0, layers, both_wide, "mode0_wide") || !check_mode0_layers(both_wide, extension, true, true))
    return fail("Mode 0 wide layers");
  Frame interlaced;
  if (!run_steady(argv[7], layers, interlaced, "mode0_interlace") || !check_mode0_layers(interlaced, extension, true, true))
    return fail("Mode 0 interlaced layers across consecutive fields");
  layers.ws_obj = 3;
  if (!run_steady(mode0, layers, clipped_obj, "mode0_clip_obj") || !check_mode0_layers(clipped_obj, extension, true, false))
    return fail("Mode 0 clipped sprites");
  layers.ws_bg[0] = 0;
  if (!run_steady(mode0, layers, clipped_bg, "mode0_clip_bg") || !check_mode0_layers(clipped_bg, extension, false, false))
    return fail("Mode 0 clipped background");

  // 9. The non-HD mosaic fallback still honors ignore-window on the BG1 layer.
  HdMode7Settings fallback{2, 1, 1, 0};
  fallback.ws_mode = 2;
  fallback.widescreen = extension;
  const std::string mosaic_window = argv[8];
  Frame unmasked, masked, bypassed;
  if (!run_steady(mosaic, fallback, unmasked, "mosaic_unmasked") ||
      !run_steady(mosaic_window, fallback, masked, "mosaic_masked") || unmasked.pixels == masked.pixels)
    return fail("mosaic fallback window setup");
  fallback.igwin = 3;
  fallback.igwinx = 0;
  if (!run_steady(mosaic_window, fallback, bypassed, "mosaic_bypassed") ||
      bypassed.width != unmasked.width || bypassed.height != unmasked.height || bypassed.pixels != unmasked.pixels)
    return fail("mosaic fallback ignore-window");

  std::puts("mode7_hd: stock_invariant=ok scale_1_2_4=ok analytic_match=ok hdma_perspective=ok "
            "supersample_2x=ok mosaic_modes=ok save_state_reload=ok hdma_grad_win=ok "
            "widescreen=ok markers=ok ignore_window=ok mode0_layers=ok mode0_interlace=ok mosaic_fallback_window=ok");
  return 0;
}
