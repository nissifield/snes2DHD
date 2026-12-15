// SPDX-License-Identifier: AGPL-3.0-or-later
#include <core/core.hpp>
#include <core/hd_frame.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace {
int fail(const char* message) {
  std::fprintf(stderr, "HD frame capture: %s\n", message);
  return 1;
}

int check_mode7(const char* rom) {
  if (const auto error = snes2dhd::load(rom); !error.empty()) return fail(error.c_str());
  (void)snes2dhd::run_frame();
  (void)snes2dhd::run_frame();
  const auto stock = snes2dhd::run_frame();
  snes2dhd::set_hd_frame_capture(true);
  const auto& video = snes2dhd::run_frame();
  const auto& capture = snes2dhd::last_hd_frame();
  constexpr std::size_t map_width = 1024;
  if (stock.pixels != video.pixels || !capture.valid || !capture.mode7 || capture.mode7_raster_changed ||
      capture.mode7_start_line != 0 || capture.width != 256 || capture.height != 224 ||
      capture.mode7_map.size() != map_width * map_width)
    return fail("expected a complete Mode 7 map and unchanged stock video");
  const auto& map = capture.mode7_map;
  const auto grid = map[0], first = map[map_width + 1], second = map[map_width + 33];
  if ((grid >> 24) != 255u || (first >> 24) != 255u || (second >> 24) != 255u ||
      grid == first || grid == second || first == second || first != map[map_width + 65])
    return fail("Mode 7 map lost the grid or alternating tiles");
  snes2dhd::set_hd_frame_capture(false);
  snes2dhd::unload();
  std::puts("hd_frame: mode7_map=ok stock_invariant=ok");
  return 0;
}

int check_mode7_raster(const char* reference_rom, int count, char** roms) {
  if (const auto error = snes2dhd::load(reference_rom); !error.empty()) return fail(error.c_str());
  for (int i = 0; i < 3; ++i) (void)snes2dhd::run_frame();
  const auto reference = snes2dhd::run_frame();
  snes2dhd::unload();
  for (int i = 0; i < count; ++i) {
    if (const auto error = snes2dhd::load(roms[i]); !error.empty()) return fail(error.c_str());
    for (int frame = 0; frame < 3; ++frame) (void)snes2dhd::run_frame();
    const auto stock = snes2dhd::run_frame();
    // The HDMA first entry matches the static transform; only later rows change.
    bool early_difference = false, later_difference = false;
    for (std::size_t pixel = 0; pixel < stock.pixels.size(); ++pixel) {
      if (stock.pixels[pixel] == reference.pixels[pixel]) continue;
      if (pixel / stock.width < 32) early_difference = true;
      if (pixel / stock.width >= 96) later_difference = true;
    }
    if (early_difference || !later_difference) return fail("HDMA fixture must change only later visible rows");
    snes2dhd::set_hd_frame_capture(true);
    const auto& captured_stock = snes2dhd::run_frame();
    const auto& capture = snes2dhd::last_hd_frame();
    if (stock.pixels != captured_stock.pixels) return fail("Mode 7 raster capture changed stock video");
    if (!capture.valid || !capture.mode7 || !capture.mode7_raster_changed || capture.mode7_start_line != 0 ||
        capture.mode7_map.size() != 1024u * 1024u || snes2dhd::last_frame_state().reg_writes.empty()) {
      std::fprintf(stderr, "HDMA fixture: %s\n", roms[i]);
      return fail("within-frame Mode 7 transform change must flag mode7_raster_changed while keeping map");
    }
    snes2dhd::set_hd_frame_capture(false);
    if (stock.pixels != snes2dhd::run_frame().pixels) return fail("Mode 7 raster fallback changed stock video");
    snes2dhd::unload();
  }
  std::printf("hd_frame: mode7_raster_flagged=%d stock_invariant=ok\n", count);
  return 0;
}

int check_mode7_motion(const char* rom) {
  if (const auto error = snes2dhd::load(rom); !error.empty()) return fail(error.c_str());
  for (int i = 0; i < 3; ++i) (void)snes2dhd::run_frame();
  const auto state = snes2dhd::save_state();
  const auto stock = snes2dhd::run_frame();
  if (const auto error = snes2dhd::load_state(state); !error.empty()) return fail(error.c_str());
  snes2dhd::set_hd_frame_capture(true);
  const auto first = snes2dhd::run_frame();
  if (first.pixels != stock.pixels || !snes2dhd::last_hd_frame().valid || !snes2dhd::last_hd_frame().mode7 ||
      snes2dhd::last_hd_frame().mode7_raster_changed)
    return fail("whole-frame Mode 7 motion must stay valid and preserve stock video");
  const auto first_registers = snes2dhd::last_frame_state().reg_writes;
  const auto second = snes2dhd::run_frame();
  if (!snes2dhd::last_hd_frame().valid || !snes2dhd::last_hd_frame().mode7 ||
      snes2dhd::last_hd_frame().mode7_raster_changed ||
      first_registers == snes2dhd::last_frame_state().reg_writes || first.pixels == second.pixels)
    return fail("Mode 7 transform must refresh between frames");
  if (const auto error = snes2dhd::load_state(state); !error.empty()) return fail(error.c_str());
  if (snes2dhd::last_hd_frame().valid || snes2dhd::run_frame().pixels != stock.pixels ||
      !snes2dhd::last_hd_frame().valid || !snes2dhd::last_hd_frame().mode7)
    return fail("restoring state must refresh the Mode 7 transform snapshot");
  snes2dhd::set_hd_frame_capture(false);
  snes2dhd::unload();
  std::puts("hd_frame: mode7_between_frame_motion=ok stock_invariant=ok");
  return 0;
}

int check_mode7_horizon(const char* rom) {
  if (const auto error = snes2dhd::load(rom); !error.empty()) return fail(error.c_str());
  for (int i = 0; i < 3; ++i) (void)snes2dhd::run_frame();
  const auto state = snes2dhd::save_state();
  const auto stock1 = snes2dhd::run_frame();
  const auto stock2 = snes2dhd::run_frame();
  if (const auto error = snes2dhd::load_state(state); !error.empty()) return fail(error.c_str());
  snes2dhd::set_hd_frame_capture(true);
  const auto cap1 = snes2dhd::run_frame();
  const auto& frame1 = snes2dhd::last_hd_frame();
  if (cap1.pixels != stock1.pixels || !frame1.valid || !frame1.mode7 || !frame1.mode7_raster_changed ||
      frame1.mode7_start_line == 0 || frame1.mode7_map.size() != 1024u * 1024u)
    return fail("horizon split must capture valid Mode 7 frame with mode7_start_line > 0");
  std::uint8_t latest_bgmode = 0, latest_tm = 0;
  bool has_m7a = false;
  for (const auto& w : snes2dhd::last_frame_state().reg_writes) {
    if (w.reg == 0x05) latest_bgmode = w.value;
    if (w.reg == 0x2c) latest_tm = w.value;
    if (w.reg == 0x1b) has_m7a = true;
  }
  if ((latest_bgmode & 0x07u) != 7u || latest_tm != 0x03u || !has_m7a)
    return fail("horizon split must record Mode 7 registers and unioned TM bits");
  const auto pixel1 = frame1.mode7_map[1024u + 1u];
  const auto cap2 = snes2dhd::run_frame();
  const auto& frame2 = snes2dhd::last_hd_frame();
  if (cap2.pixels != stock2.pixels || !frame2.valid || !frame2.mode7 || !frame2.mode7_raster_changed ||
      frame2.mode7_start_line != frame1.mode7_start_line || frame2.mode7_map[1024u + 1u] == pixel1)
    return fail("horizon split must refresh Mode 7 map cache across frames");
  snes2dhd::set_hd_frame_capture(false);
  snes2dhd::unload();
  std::puts("hd_frame: mode7_horizon_split=ok stock_invariant=ok");
  return 0;
}

int check_mode7_exit(const char* rom) {
  if (const auto error = snes2dhd::load(rom); !error.empty()) return fail(error.c_str());
  for (int i = 0; i < 3; ++i) (void)snes2dhd::run_frame();
  const auto stock = snes2dhd::run_frame();
  snes2dhd::set_hd_frame_capture(true);
  const auto& captured = snes2dhd::run_frame();
  const auto& frame = snes2dhd::last_hd_frame();
  if (captured.pixels != stock.pixels || frame.valid || frame.mode7 || frame.mode7_raster_changed ||
      frame.mode7_start_line != 0 || !frame.mode7_map.empty())
    return fail("mid-frame Mode 7 exit must be rejected as unsupported");
  snes2dhd::set_hd_frame_capture(false);
  snes2dhd::unload();
  std::puts("hd_frame: mode7_exit_rejected=ok stock_invariant=ok");
  return 0;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 2 && argc != 3 && argc != 13 && argc != 15)
    return fail("expected Mode 0, optional Mode 7, motion, unchanged, eight raster, and optional split ROM paths");
  if (const auto error = snes2dhd::load(argv[1]); !error.empty()) return fail(error.c_str());

  // Let the forced-blank startup finish the DMA uploads before comparing static frames.
  (void)snes2dhd::run_frame();
  (void)snes2dhd::run_frame();
  const auto stock = snes2dhd::run_frame();
  if (stock.pixels.empty() || snes2dhd::last_hd_frame().valid) return fail("capture must be opt-in");

  snes2dhd::set_hd_frame_capture(true);
  const auto& stock_with_capture = snes2dhd::run_frame();
  if (stock.width != stock_with_capture.width || stock.height != stock_with_capture.height ||
      stock.pixels != stock_with_capture.pixels) return fail("capture changed stock video");
  const auto first = snes2dhd::last_hd_frame();
  constexpr std::size_t width = 256, height = 224, pixels = width * height;
  if (!first.valid || first.mode7 || first.color_math_used ||
      first.layer_blend != std::array<snes2dhd::HdBlendMode, 5>{} ||
      first.width != width || first.height != height ||
      first.backgrounds[0].size() != pixels || first.backgrounds[1].size() != pixels ||
      first.sprites.size() != pixels || first.backdrop.size() != pixels)
    return fail("expected a complete progressive Mode 0 capture");

  bool overlap = false, hole = false, sprite = false;
  for (std::size_t i = 0; i < pixels; ++i) {
    const auto front = first.backgrounds[0][i], back = first.backgrounds[1][i];
    overlap |= front == 0xFFFFFF00u && back == 0xFF00FFFFu;
    hole |= (front >> 24) == 0u && back == 0xFF00FFFFu;
    const auto x = i % width, y = i / width;
    if (x >= 124 && x < 132 && y >= 91 && y < 99) sprite |= first.sprites[i] == 0x01FFFFFFu;
  }
  if (!overlap || !hole || !sprite) return fail("capture lost an overlapping layer, transparency, or tagged sprite");

  (void)snes2dhd::run_frame();
  const auto& second = snes2dhd::last_hd_frame();
  if (!second.valid || first.width != second.width || first.height != second.height ||
      first.backgrounds != second.backgrounds || first.sprites != second.sprites || first.backdrop != second.backdrop)
    return fail("capture changed between static frames");

  snes2dhd::set_hd_frame_capture(false);
  const auto& stock_again = snes2dhd::run_frame();
  if (snes2dhd::last_hd_frame().valid || stock.pixels != stock_again.pixels)
    return fail("disabling capture did not restore the stock frame");
  snes2dhd::unload();
  std::puts("hd_frame: layers=ok transparency=ok sprite_tag=ok stock_invariant=ok");
  if (argc >= 3 && check_mode7(argv[2])) return 1;
  if (argc >= 13 && (check_mode7_motion(argv[3]) || check_mode7(argv[4]))) return 1;
  if (argc >= 13 && check_mode7_raster(argv[4], 8, argv + 5)) return 1;
  if (argc == 15 && (check_mode7_horizon(argv[13]) || check_mode7_exit(argv[14]))) return 1;
  return 0;
}
