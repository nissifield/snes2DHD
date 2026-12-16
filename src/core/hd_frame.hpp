// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace snes2dhd {

enum class HdBlendMode : std::uint8_t { Normal, Add, AddHalf, Sub, SubHalf };

struct HdBgLayout {
  std::uint16_t screen_address = 0;
  std::uint16_t tiledata_address = 0;
  std::uint16_t hoffset = 0;
  std::uint16_t voffset = 0;
  std::uint8_t screen_size = 0;
  std::uint8_t tile_size = 0;
  std::uint8_t mode = 0xff;  // 0=2bpp, 1=4bpp, 2=8bpp, 0xff=inactive/other
};

struct HdSpriteBox {
  std::uint16_t left = 0xffffu;
  std::uint16_t top = 0xffffu;
  std::uint16_t right = 0;
  std::uint16_t bottom = 0;
};

struct HdFrame {
  std::uint16_t width = 0, height = 0;
  // Row-major 0xAARRGGBB at native SNES resolution. Alpha zero is transparent.
  std::array<std::vector<std::uint32_t>, 4> backgrounds;
  std::array<std::array<bool, 240>, 4> subscreen_rows{};
  std::array<std::uint8_t, 240> main_screen{};  // TM ($212C) before each visible row is composited.
  std::vector<std::uint32_t> sprites;  // Alpha is the owning OAM index plus one (BG-occluded pixels masked out).
  std::array<HdSpriteBox, 128> sprite_boxes{};  // Unoccluded per-OAM bounds before BG priority masking.
  std::vector<std::uint32_t> backdrop;
  std::vector<std::uint32_t> mode7_map;  // Unprojected 1024 × 1024 texture when mode7 is true.
  std::array<HdBgLayout, 4> bg_layouts{};
  std::vector<std::uint16_t> vram;  // 32768-word VRAM snapshot for BG tile-hash 3D extrusion.
  std::array<unsigned, 5> priorities{};  // Highest visible priority: BG1..4, OBJ.
  std::array<HdBlendMode, 5> layer_blend{};  // Active color-math blend mode: BG1..4, OBJ.
  bool color_math_used = false;
  bool mode7 = false;
  bool mode7_raster_changed = false;
  std::uint16_t mode7_start_line = 0;
  bool valid = false;
};

// Use on the emulation thread between frames. WRAM selectors accept offsets or $7E0000–$7FFFFF.
void set_hd_frame_capture(bool enabled, std::span<const std::uint32_t> wram = {});
const HdFrame& last_hd_frame();
std::string_view loaded_rom_sha256();

}  // namespace snes2dhd
