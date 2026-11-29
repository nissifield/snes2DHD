// SPDX-License-Identifier: AGPL-3.0-or-later

#include <array>
#include <cstdint>
#include <iostream>
#include <vector>
#include "core/bsnes_hd_obj.hpp"

namespace {
using namespace snes2dhd;
bool check(bool cond, const char* msg) { if (!cond) std::cerr << "FAIL: " << msg << "\n"; return cond; }
struct Fixture {
  std::array<HdOamObject, 128> objs{};
  std::vector<std::uint16_t> vram = std::vector<std::uint16_t>(32768, 0), cgram = std::vector<std::uint16_t>(256, 0);
  std::vector<std::uint32_t> luma = std::vector<std::uint32_t>(kMode7LumaTableSize, 0);
  std::vector<HdPixel> above, below;
  bool range_over = false, time_over = false;
  Fixture(std::uint32_t ws = 0, std::uint32_t scale = 1) {
    for (auto& o : objs) o.y = 192;
    for (std::uint32_t i = 0; i < 256; ++i) cgram[i] = static_cast<std::uint16_t>(i * 7u);
    for (std::uint32_t i = 0; i < kMode7LumaTableSize; ++i) luma[i] = 0x100000u + i;
    const std::size_t n = (256u + 2u * ws) * scale * scale; above.assign(n, {}); below.assign(n, {});
  }
  void clear() { above.assign(above.size(), {}); below.assign(below.size(), {}); }
  void set_row(std::uint32_t base, std::uint32_t ch, std::uint32_t r, const std::array<std::uint8_t, 8>& px) {
    std::uint16_t w0 = 0, w1 = 0;
    for (std::uint32_t i = 0; i < 8; ++i) {
      const std::uint32_t b = 7u - i, c = px[i];
      w0 |= static_cast<std::uint16_t>(((c & 1u) << b) | (((c >> 1u) & 1u) << (b + 8u)));
      w1 |= static_cast<std::uint16_t>((((c >> 2u) & 1u) << b) | (((c >> 3u) & 1u) << (b + 8u)));
    }
    const std::uint32_t a = ((base + (ch << 4u)) & 0x7ff0u) + (r & 7u);
    vram[a & 0x7fffu] = w0; vram[(a + 8u) & 0x7fffu] = w1;
  }
  HdObjRenderBuffers bufs() { return {objs, vram, cgram, luma, above, below, &range_over, &time_over}; }
  bool run(const HdObjLineState& st, std::uint32_t sc = 1, const HdObjWsOptions& o = {}, bool clr = false) { if (clr) clear(); return render_hd_obj_line(st, sc, o, bufs()); }
  std::uint32_t col(std::uint32_t idx) const { return luma[cgram[idx] & 0x7fffu]; }
};

bool test_validation_and_early_exit() {
  Fixture f(0, 2);
  const HdPixel sent{HdSource::BG1, 9, 0xCAFEu};
  f.above.assign(f.above.size(), sent); f.below.assign(f.below.size(), sent);
  HdObjLineState st{.y = 10, .above_enable = true, .priority = {1, 2, 3, 4}};
  auto b = f.bufs();
  auto bad = [&](HdObjLineState s, std::uint32_t sc, HdObjWsOptions o, HdObjRenderBuffers bf) {
    return !render_hd_obj_line(s, sc, o, bf) && f.above[0] == sent && f.below[0] == sent && !f.range_over && !f.time_over;
  };
  bool ok = check(bad(st, 0, {}, b) && bad(st, 11, {}, b) && bad(st, 2, {.ws_ext = 385}, b) && bad(st, 2, {.wsobj = 4}, b) &&
                  bad(st, 2, {.item_limit = 0}, b) && bad(st, 2, {.item_limit = 129}, b) && bad(st, 2, {.tile_limit = 0}, b) &&
                  bad(st, 2, {.tile_limit = 129}, b) && bad({.y = 256, .above_enable = true}, 2, {}, b) &&
                  bad({.above_enable = true, .base_size = 8}, 2, {}, b) && bad({.above_enable = true, .nameselect = 4}, 2, {}, b) &&
                  bad({.above_enable = true, .first = 128}, 2, {}, b) && bad({.above_enable = true, .window = {.mask = 4}}, 2, {}, b), "val");
  auto sh = [&](auto fn) { auto x = b; fn(x); return bad(st, 2, {}, x); };
  ok = ok && check(sh([&](auto& x) { x.objects = std::span(f.objs.data(), 127); }) && sh([&](auto& x) { x.vram = std::span(f.vram.data(), 32767); }) &&
                   sh([&](auto& x) { x.cgram = std::span(f.cgram.data(), 255); }) && sh([&](auto& x) { x.luma = std::span(f.luma.data(), kMode7LumaTableSize - 1); }) &&
                   sh([&](auto& x) { x.above = std::span(f.above.data(), f.above.size() - 1); }) && sh([&](auto& x) { x.below = std::span(f.below.data(), f.below.size() - 1); }), "spans");
  for (std::uint32_t i = 0; i < 33; ++i) f.objs[i] = {.x = static_cast<std::uint16_t>(i * 4u), .y = 10};
  f.set_row(0, 0, 0, {1, 1, 1, 1, 1, 1, 1, 1});
  HdObjLineState dis = st; dis.above_enable = false;
  return ok && check(f.run(dis, 2) && f.above[0] == sent && !f.range_over && !f.time_over &&
                     f.run(st, 2, {.wsobj = 2, .ws_override = true}) && f.above[0] == sent && !f.range_over, "early");
}

bool test_decode_priority_and_quirks() {
  Fixture f(0, 1);
  f.set_row(0, 0, 0, {15, 8, 4, 2, 1, 0, 7, 12}); f.set_row(0x2000, 1, 7, {3, 0, 0, 0, 0, 0, 0, 5}); f.set_row(0, 2, 3, {6, 0, 0, 0, 0, 0, 0, 0});
  f.objs[0] = {.x = 10, .y = 1, .character = 0, .priority = 1, .palette = 3};
  f.objs[1] = {.x = 30, .y = 1, .character = 1, .nameselect = true, .hflip = true, .vflip = true, .priority = 2, .palette = 4};
  f.objs[2] = {.x = 50, .y = 254, .character = 2, .priority = 3, .palette = 0};
  f.objs[5] = {.x = 50, .y = 1, .character = 0, .priority = 0, .palette = 1};
  HdObjLineState st{.y = 1, .above_enable = true, .nameselect = 1, .priority = {2, 4, 6, 8}};
  if (!check(f.run(st) && f.above[10] == HdPixel{HdSource::OBJ1, 4, f.col(191)} && f.above[11].color == f.col(184) &&
             f.above[12].color == f.col(180) && f.above[13].color == f.col(178) && f.above[14].color == f.col(177) &&
             f.above[15].priority == 0 && f.above[30] == HdPixel{HdSource::OBJ2, 6, f.col(197)} &&
             f.above[37].color == f.col(195) && f.above[50] == HdPixel{HdSource::OBJ1, 8, f.col(134)}, "decode/first=0")) return false;
  st.first = 4;  // rotated index of 5 (1) < 2 (126) -> objs[5] wins despite lower BG priority
  if (!check(f.run(st, 1, {}, true) && f.above[50] == HdPixel{HdSource::OBJ1, 2, f.col(159)}, "first rot")) return false;
  Fixture q(0, 1);
  q.set_row(0, 0x10, 6, {9, 0, 0, 0, 0, 0, 0, 0}); q.set_row(0, 0x10, 7, {10, 0, 0, 0, 0, 0, 0, 0}); q.set_row(0, 0x30, 7, {11, 0, 0, 0, 0, 0, 0, 0});
  q.objs[0] = {.x = 8, .y = 10, .character = 0, .priority = 1, .palette = 0};
  HdObjLineState qs{.y = 17, .interlace = true, .above_enable = true, .base_size = 6, .priority = {1, 5, 6, 7}};
  if (!check(q.run(qs) && q.above[8].color == q.col(137), "interlace f0")) return false;
  qs.field = true; if (!check(q.run(qs, 1, {}, true) && q.above[8].color == q.col(138), "interlace f1")) return false;
  qs.y = 18; if (!check(q.run(qs, 1, {}, true) && q.above[8].priority == 0, "interlace quirk h=16")) return false;
  q.objs[0].vflip = true; qs.interlace = false; qs.y = 10;
  if (!check(q.run(qs, 1, {}, true) && q.above[8].color == q.col(138), "16x32 vflip top")) return false;
  qs.y = 26; return check(q.run(qs, 1, {}, true) && q.above[8].color == q.col(139), "16x32 vflip bot");
}

bool test_ws_limits_window_and_hires() {
  Fixture f(64, 1); f.set_row(0, 0, 0, {1, 1, 1, 1, 1, 1, 1, 1});
  f.objs[0] = {.x = 500, .y = 5, .priority = 1}; f.objs[1] = {.x = 508, .y = 5, .priority = 1}; f.objs[2] = {.x = 256, .y = 5, .priority = 1};
  HdObjLineState st{.y = 5, .above_enable = true, .priority = {1, 5, 6, 7}};
  if (!check(f.run(st, 1, {.ws_ext = 64, .wsobj = 0}) && f.above[52].priority == 0 && f.above[60].priority == 5 && f.above[64].priority == 5 && f.above[320].priority == 5, "wsobj=0")) return false;
  if (!check(f.run(st, 1, {.ws_ext = 64, .wsobj = 1}, true) && f.above[52].priority == 5, "wsobj=1")) return false;
  if (!check(f.run(st, 1, {.ws_ext = 64, .wsobj = 1, .ws_override = true}, true) && f.above[52].priority == 0 && f.above[60].priority == 0 && f.above[64].priority == 5 && f.above[320].priority == 0, "ws_override/clip")) return false;
  Fixture bnd(160, 1); bnd.set_row(0, 0, 0, {1, 1, 0, 0, 0, 0, 0, 0}); bnd.objs[0] = {.x = 352, .y = 5, .priority = 1};
  if (!check(bnd.run(st, 1, {.ws_ext = 160, .wsobj = 1}) && bnd.above[512].priority == 5 && bnd.above[1].priority == 5, "352/353")) return false;
  Fixture lim(0, 1); lim.set_row(0, 0, 0, {1, 0, 0, 0, 0, 0, 0, 0});
  for (std::uint32_t i = 0; i < 33; ++i) lim.objs[i] = {.x = static_cast<std::uint16_t>(i * 4u), .y = 5, .priority = 1};
  if (!check(lim.run(st) && lim.range_over && !lim.time_over && lim.run(st, 1, {.item_limit = 40}) && lim.range_over, "range_over/sticky")) return false;
  lim.range_over = false; if (!check(lim.run(st, 1, {.item_limit = 40}) && !lim.range_over, "item_limit=40")) return false;
  for (auto& o : lim.objs) o.y = 192;
  for (std::uint32_t i = 0; i < 6; ++i) lim.objs[i] = {.x = static_cast<std::uint16_t>(i * 32u), .y = 5, .size = true, .priority = 1};
  HdObjLineState ts = st; ts.base_size = 2;  // 6x 64px = 48 tiles > 34
  if (!check(lim.run(ts) && !lim.range_over && lim.time_over && lim.run(ts, 1, {.tile_limit = 48}) && lim.time_over, "time_over/sticky")) return false;
  lim.time_over = false; if (!check(lim.run(ts, 1, {.tile_limit = 48}) && !lim.time_over, "tile_limit=48")) return false;
  Fixture w(64, 1); w.set_row(0, 0, 0, {2, 2, 2, 2, 2, 2, 2, 2}); w.objs[0] = {.x = 20, .y = 5, .priority = 1};
  HdObjLineState ws_st{.y = 5, .above_enable = true, .below_enable = true, .priority = {1, 5, 6, 7}, .window = {.one_enable = true}, .window_above_enable = true, .win_one_left = 16, .win_one_right = 23};
  if (!check(w.run(ws_st, 1, {.ws_ext = 64}) && w.above[84].priority == 0 && w.below[84].priority == 5 && w.above[88].priority == 5, "win")) return false;
  if (!check(w.run(ws_st, 1, {.ws_ext = 64, .igwin = 1, .igwinx = 26, .col_above_mask = 2}, true) && w.above[84].priority == 5, "igwin")) return false;
  ws_st.win_one_left = 74; ws_st.win_one_right = 76;
  if (!check(w.run(ws_st, 1, {.ws_ext = 64, .strwin = true}, true) && w.above[88].priority == 0 && w.above[89].priority == 5, "strwin")) return false;
  Fixture hr(0, 2); hr.set_row(0, 0, 0, {3, 0, 0, 0, 0, 0, 0, 0}); hr.objs[0] = {.x = 10, .y = 5, .priority = 1};
  const HdPixel hi{HdSource::BG1, 9, 0xBEEFu}; hr.above[512 + 20] = hi; hr.below[512 + 21] = hi;
  HdObjLineState hs{.y = 5, .display_interlace = true, .field = true, .line_hires = true, .above_enable = true, .priority = {1, 5, 6, 7}};
  return check(hr.run(hs, 2) && hr.above[20].priority == 0 && hr.above[512 + 20] == hi && hr.above[512 + 21].priority == 5 &&
               hr.below[512 + 20].priority == 5 && hr.below[512 + 21] == hi, "line_hires");
}
}  // namespace

int main() {
  if (!test_validation_and_early_exit() || !test_decode_priority_and_quirks() || !test_ws_limits_window_and_hires()) return 1;
  std::cout << "bsnes_hd_obj: ok\n";
  return 0;
}
