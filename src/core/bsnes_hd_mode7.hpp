//license: GPLv3
//started: 2004-10-14
// Modified for snes2DHD on 2026-11-28: adapted from bsnes-hd (incl. widescreen Mode 7)
// (https://github.com/DerKoun/bsnes-hd, commit fc26b25ea236f0f877f0265d2a2c37dfd93dfde9,
// bsnes/sfc/ppu-fast/mode7hd.cpp, bsnes/sfc/ppu-fast/mode7.cpp, bsnes/sfc/ppu-fast/line.cpp, and bsnes/sfc/ppu-fast/ppu.hpp).
// Released under GNU General Public License v3.0 (combined under GPLv3 §13 / AGPLv3 §13).

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "core/core.hpp"

namespace snes2dhd {

inline constexpr int kMode7ScanlineCount = 240;
inline constexpr std::size_t kMode7VramWords = 16384;
inline constexpr std::size_t kMode7CgramWords = 256;
inline constexpr int kMode7ScreenWidth = 256;
inline constexpr std::uint32_t kMode7MaxScale = 10;
inline constexpr std::uint32_t kMode7MaxEffScale = 16;
inline constexpr std::size_t kMode7LumaTableSize = 32768;

struct HdSource {
  enum : std::uint8_t { BG1, BG2, BG3, BG4, OBJ1, OBJ2, COL };
};

struct HdPixel {
  std::uint8_t source = 0;
  std::uint8_t priority = 0;
  std::uint32_t color = 0;
  bool operator==(const HdPixel&) const = default;
};

struct HdTileMode {
  enum : std::uint8_t { BPP2, BPP4, BPP8, Mode7, Inactive };
};

struct HdMode7LineState {
  std::uint32_t y = 0;
  struct IO {
    bool displayDisable = true;
    struct Mode7 {
      std::uint16_t a = 0;
      std::uint16_t b = 0;
      std::uint16_t c = 0;
      std::uint16_t d = 0;
      std::uint16_t x = 0;
      std::uint16_t y = 0;
      std::uint16_t hoffset = 0;
      std::uint16_t voffset = 0;
      bool hflip = false;
      bool vflip = false;
      std::uint8_t repeat = 0;
    } mode7{};
    struct Background {
      bool aboveEnable = false;
      bool belowEnable = false;
      std::uint8_t tileMode = HdTileMode::Inactive;
      std::uint8_t priority[2]{};
      bool mosaicEnable = false;
    } bg1{}, bg2{};
    struct Color {
      bool directColor = false;
    } col{};
    struct Mosaic {
      std::uint8_t size = 1;
    } mosaic{};
  } io{};
};

struct HdMode7LineGroups {
  int count = -1;
  int startLine[kMode7ScanlineCount]{};
  int endLine[kMode7ScanlineCount]{};
  int startLerpLine[kMode7ScanlineCount]{};
  int endLerpLine[kMode7ScanlineCount]{};
};

struct HdMode7LerpLines {
  int y_a = -1;
  int y_b = -1;
  bool operator==(const HdMode7LerpLines&) const = default;
};

struct HdMode7Coords {
  int x = 0;
  int y = 0;
  bool operator==(const HdMode7Coords&) const = default;
};

struct HdMode7Texel {
  bool skip = true;
  std::uint8_t tile = 0;
  std::uint8_t palette = 0;
  std::uint8_t priority = 0;
  std::uint16_t color = 0;
  bool operator==(const HdMode7Texel&) const = default;
};

struct HdMode7RenderBuffers {
  std::span<const std::uint16_t> vram{};
  std::span<const std::uint16_t> cgram{};
  std::span<const std::uint32_t> luma{};
  std::span<const bool> window_above{};
  std::span<const bool> window_below{};
  std::span<HdPixel> above{};
  std::span<HdPixel> below{};
};

struct HdMode7WsOptions {
  std::uint32_t ws = 0;
  std::uint32_t igwin = 0;
  std::uint32_t igwinx = 128;
  std::uint8_t col_above_mask = 0;
  std::uint8_t col_below_mask = 0;
  bool operator==(const HdMode7WsOptions&) const = default;
};

bool is_line_mode7(const HdMode7LineState& line);
void cache_mode7_hd(std::span<const HdMode7LineState> lines, std::uint32_t line_start,
                    std::uint32_t line_count, const HdMode7Settings& settings,
                    HdMode7LineGroups& groups);
HdMode7LerpLines resolve_mode7_lerp_lines(std::span<const HdMode7LineState> lines,
                                          std::uint32_t y, const HdMode7Settings& settings,
                                          const HdMode7LineGroups& groups);
float lerp_mode7(float pa, float va, float pb, float vb, float pr);
std::uint16_t direct_color_mode7(std::uint32_t palette_index, std::uint32_t palette_color);
bool sample_mode7_hd_coords(std::span<const HdMode7LineState> lines, std::uint32_t y,
                            HdMode7LerpLines lerp_lines, std::uint32_t eff_scale, int x,
                            std::uint32_t xs, std::uint32_t ys, HdMode7Coords& out_coords,
                            std::uint32_t ws = 0);
bool sample_mode7_hd_texel(const HdMode7LineState& line, bool extbg, HdMode7Coords coords,
                           std::span<const std::uint16_t> vram,
                           std::span<const std::uint16_t> cgram, HdMode7Texel& out_texel);
bool should_render_mode7_hd(const HdMode7LineState& line, bool extbg,
                            const HdMode7Settings& settings);
bool plot_mode7_hd(std::span<HdPixel> target, std::uint32_t scale, int x, HdPixel pixel,
                   bool hires = false, bool subpixel = false, bool interlace = false,
                   bool field = false, std::uint32_t ws = 0);
bool render_mode7_hd_line(std::span<const HdMode7LineState> lines, std::uint32_t y, bool extbg,
                          const HdMode7Settings& settings, const HdMode7LineGroups& groups,
                          const HdMode7RenderBuffers& buffers,
                          const HdMode7WsOptions& ws_opts = {});

}  // namespace snes2dhd
