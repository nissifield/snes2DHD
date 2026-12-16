#include "core.hpp"
#include "spc_ipl.hpp"

#include <core/hd_frame.hpp>
#include <core/tap_adapter.hpp>

#include <ares/ares.hpp>
#include <nall/hash/sha256.hpp>
#include <sfc/sfc.hpp>

// ares.cpp.in includes these framework sources itself, after ares.hpp.
#include <ares/debug/debug.cpp>
#include <ares/node/node.cpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

// ares expects the frontend to provide these globals; its own ares.cpp.in also
// pulls in generated resources and the gdb server, which the headless build
// does not need.
namespace ares {

Platform* platform = nullptr;
atomic<bool> _runAhead = false;

const string Name = "snes2dhd";
const string Version = "0.0.0";
const string Copyright = "";
const string License = "ISC";
const string LicenseURI = "https://opensource.org/licenses/ISC";
const string Website = "snes2dhd";
const string WebsiteURI = "";
const u32 SerializerSignature = 0x31545342;  // "BST1" (little-endian)

}

namespace snes2dhd {
namespace {

// ares generates this with sourcery from resource.bml. Only the optional
// Justifier/Super Scope crosshairs are used, so empty images are enough.
struct HeadlessPlatform : ares::Platform {
  std::mutex mutex;
  std::condition_variable frame_condition;
  Frame frame;
  bool frame_ready = false;
  std::vector<std::int16_t> audio_samples;
  Region detected_region = Region::NTSC;
  Mapping detected_mapping = Mapping::LoROM;
  std::shared_ptr<nall::vfs::directory> system_pak;
  std::shared_ptr<nall::vfs::directory> cartridge_pak;
  // Controller 1 buttons in ares Gamepad shift order. The mask is only touched
  // from the thread that calls load/set_buttons/run_frame/unload.
  std::array<ares::Node::Input::Button, 12> buttons;
  std::uint16_t button_mask = 0;
  std::size_t expected_state_size = 0;
  TapAdapter tap;
  std::uint64_t frame_index = 0;
  bool snapshot_ready = false;
  std::string rom_sha256;
  HdFrame hd_frame;
  bool hd_enabled = false, hd_has_scene = false, hd_unsupported = false, hd_saw_blank = false;
  unsigned hd_rows = 0;
  std::array<std::vector<std::uint32_t>, 16> hd_palette;
  std::array<std::uint8_t, 544> hd_oam{};
  std::array<std::uint16_t, 32768> hd_vram{};
  std::array<std::uint16_t, 32768> hd_mode7_vram{};
  std::array<std::uint16_t, 256> hd_mode7_palette{};
  std::array<std::uint16_t, 8> hd_mode7_transform{};
  std::array<bool, 128> hd_sprite_seen{};
  std::vector<std::uint32_t> hd_wram;
  std::uint8_t hd_obsel = 0, hd_m7sel = 0, hd_mode7_brightness = 0, hd_tm = 0;

  auto pak(ares::Node::Object node) -> std::shared_ptr<nall::vfs::directory> override {
    return node->name() == "Super Famicom" ? system_pak : cartridge_pak;
  }

  auto video(ares::Node::Video::Screen, const u32* data, u32 pitch, u32 width, u32 height) -> void override {
    std::lock_guard lock(mutex);
    frame.width = width;
    frame.height = height;
    frame.pixels.resize((size_t)width * height);
    // pitch is in bytes and may include row padding; Frame has none.
    for(u32 y : range(height)) {
      auto row = (const std::uint32_t*)((const std::uint8_t*)data + (size_t)y * pitch);
      std::copy(row, row + width, frame.pixels.begin() + (size_t)y * width);
    }
    frame_ready = true;
    frame_condition.notify_one();
  }

  auto audio(ares::Node::Audio::Stream stream) -> void override {
    if(stream->channels() == 2) {
      std::array<f64, 2> samples{};
      while(stream->pending()) {
        stream->read(samples.data());
        for(f64 sample : samples) {
          const double scaled = std::clamp(sample * 32768.0, -32768.0, 32767.0);
          audio_samples.push_back((std::int16_t)std::lrint(scaled));
        }
      }
      return;
    }
    std::vector<f64> discard(stream->channels());
    while(stream->pending()) stream->read(discard.data());
  }

  auto input(ares::Node::Input::Input input) -> void override {
    auto button = std::dynamic_pointer_cast<ares::Core::Input::Button>(input);
    if(!button) return;
    // Drive only the nodes this platform owns; Reset and foreign devices stay false.
    for(std::size_t bit = 0; bit < buttons.size(); bit++) {
      if(buttons[bit].get() != button.get()) continue;
      button->setValue(button_mask & (1u << bit));
      return;
    }
    button->setValue(false);
  }
};

std::unique_ptr<HeadlessPlatform> instance;
ares::Node::System root;

using CapturePPU = ares::SuperFamicom::PPUPerformance;
constexpr unsigned HdWidth = 256;
constexpr unsigned Mode7MapSize = 1024;

auto hd_color_row(HeadlessPlatform& platform, const CapturePPU& ppu) -> const std::vector<std::uint32_t>& {
  const unsigned brightness = ppu.io.displayBrightness;
  auto& colors = platform.hd_palette[brightness];
  if(colors.empty()) {
    colors.resize(32768);
    auto& color_ppu = ares::SuperFamicom::ppuPerformanceImpl;
    for(unsigned i = 0; i < colors.size(); ++i) {
      const std::uint64_t rgb = color_ppu.color((brightness << 15) | i);
      colors[i] = static_cast<std::uint32_t>(((rgb >> 24) & 0xff0000u) | ((rgb >> 16) & 0xff00u) | ((rgb >> 8) & 0xffu));
    }
  }
  return colors;
}

auto capture_hd_scene(HeadlessPlatform& platform, const CapturePPU& ppu, unsigned y, bool mode7) -> void {
  auto& tap = platform.tap;
  auto write = [&](std::uint16_t addr, unsigned data) { tap.record_reg_write(y, addr, static_cast<std::uint8_t>(data)); };
  auto write16 = [&](std::uint16_t addr, unsigned data) { write(addr, data); write(addr, data >> 8); };
  const auto& obj = ppu.obj.io;
  platform.hd_obsel = (obj.tiledataAddress >> 13) | (obj.nameselect << 3) | (obj.baseSize << 5);
  write(0x2101, platform.hd_obsel);
  write(0x2105, ppu.io.bgMode);
  // Union TM across horizon-split transitions so upper non-Mode 7 sky layers remain enabled.
  const bool sub_math = ppu.dac.io.blendMode != 0;
  const auto tm = static_cast<std::uint8_t>((ppu.obj.io.aboveEnable << 4)
      | ((ppu.bg4.io.aboveEnable || (sub_math && ppu.bg4.io.belowEnable)) << 3)
      | ((ppu.bg3.io.aboveEnable || (sub_math && ppu.bg3.io.belowEnable)) << 2)
      | ((ppu.bg2.io.aboveEnable || (sub_math && ppu.bg2.io.belowEnable)) << 1)
      | (ppu.bg1.io.aboveEnable || (sub_math && ppu.bg1.io.belowEnable)));
  platform.hd_tm |= tm;
  write(0x212c, platform.hd_tm);
  if(mode7) {
    write(0x211a, platform.hd_m7sel);
    write16(0x210d, ppu.mode7.hoffset);
    write16(0x210e, ppu.mode7.voffset);
    write16(0x211b, ppu.mode7.a);
    write16(0x211c, ppu.mode7.b);
    write16(0x211d, ppu.mode7.c);
    write16(0x211e, ppu.mode7.d);
    write16(0x211f, ppu.mode7.hcenter);
    write16(0x2120, ppu.mode7.vcenter);
  }

  auto capture_bg = [&](std::size_t idx, const auto& bg) {
    auto& dst = platform.hd_frame.bg_layouts[idx];
    dst.screen_address = static_cast<std::uint16_t>(bg.io.screenAddress);
    dst.tiledata_address = static_cast<std::uint16_t>(bg.io.tiledataAddress);
    dst.hoffset = static_cast<std::uint16_t>(bg.io.hoffset);
    dst.voffset = static_cast<std::uint16_t>(bg.io.voffset);
    dst.screen_size = static_cast<std::uint8_t>(bg.io.screenSize);
    dst.tile_size = static_cast<std::uint8_t>(bg.io.tileSize);
    dst.mode = bg.io.mode <= 2u ? static_cast<std::uint8_t>(bg.io.mode) : static_cast<std::uint8_t>(0xff);
  };
  capture_bg(0, ppu.bg1);
  capture_bg(1, ppu.bg2);
  capture_bg(2, ppu.bg3);
  capture_bg(3, ppu.bg4);

  auto& oam = ares::SuperFamicom::ppuPerformanceImpl.obj.oam;
  for(unsigned i = 0; i < platform.hd_oam.size(); ++i) platform.hd_oam[i] = oam.read(i);
  for(const auto addr : platform.hd_wram) {
    const auto offset = (addr >= 0x7e0000u && addr <= 0x7fffffu) ? addr - 0x7e0000u : addr;
    if(offset < 0x20000u) tap.record_mem_write(y, MemorySpace::Wram, addr, ares::SuperFamicom::cpu.wram[offset]);
  }
}

auto capture_mode7_map(HeadlessPlatform& platform, const CapturePPU& ppu,
                       const std::vector<std::uint32_t>& colors) -> void {
  auto& map = platform.hd_frame.mode7_map;
  auto& previous_vram = platform.hd_mode7_vram;
  auto& previous_palette = platform.hd_mode7_palette;
  const unsigned brightness = ppu.io.displayBrightness;
  if(!map.empty() && platform.hd_mode7_brightness == brightness
      && std::equal(previous_palette.begin(), previous_palette.end(), ppu.dac.cgram)
      && std::equal(previous_vram.begin(), previous_vram.end(), ppu.vram.data)) return;
  platform.hd_mode7_brightness = brightness;
  std::copy_n(ppu.dac.cgram, previous_palette.size(), previous_palette.begin());
  std::copy_n(ppu.vram.data, previous_vram.size(), previous_vram.begin());
  map.resize(Mode7MapSize * Mode7MapSize);
  std::array<std::uint32_t, 256> palette{};
  for(unsigned i = 1; i < palette.size(); ++i) palette[i] = 0xff000000u | colors[ppu.dac.cgram[i]];
  const auto& vram = ppu.vram.data;
  for(unsigned y = 0; y < Mode7MapSize; ++y) {
    const unsigned tile_row = (y / 8u) * 128u, tile_y = (y % 8u) * 8u;
    for(unsigned x = 0; x < Mode7MapSize; x += 8u) {
      const unsigned tile = vram[tile_row + x / 8u] & 0xffu;
      for(unsigned sub = 0; sub < 8u; ++sub) {
        map[y * Mode7MapSize + x + sub] = palette[vram[tile * 64u + tile_y + sub] >> 8];
      }
    }
  }
}

auto capture_hd_scanline(void* context, const CapturePPU& ppu) -> void {
  auto& platform = *static_cast<HeadlessPlatform*>(context);
  auto& frame = platform.hd_frame;
  const unsigned y = ppu.vcounter() - 1u;
  const unsigned height = ppu.vdisp() - 1u;
  if(platform.hd_rows++ == 0) {
    frame.width = HdWidth;
    frame.height = height;
    const std::size_t size = HdWidth * height;
    for(auto& layer : frame.backgrounds) layer.resize(size);
    frame.sprites.resize(size);
    frame.sprite_boxes = {};
    frame.backdrop.resize(size);
    platform.tap.begin_frame(platform.frame_index, frame.width, frame.height);
  }
  if(y + 1u != platform.hd_rows || height != frame.height || y >= height || ppu.hires() || ppu.interlace()) {
    platform.hd_unsupported = true;
    return;
  }
  if(platform.hd_unsupported) return;
  const bool blank = ppu.io.displayDisable;
  const bool mode7 = ppu.io.bgMode == 7 && ppu.bg1.io.aboveEnable;
  const auto m7sel = static_cast<std::uint8_t>((ppu.mode7.repeat << 6) | (ppu.mode7.vflip << 1) | ppu.mode7.hflip);
  const std::array<std::uint16_t, 8> mode7_transform{
    ppu.mode7.a, ppu.mode7.b, ppu.mode7.c, ppu.mode7.d,
    ppu.mode7.hoffset, ppu.mode7.voffset, ppu.mode7.hcenter, ppu.mode7.vcenter,
  };
  platform.hd_saw_blank |= blank;
  // Allow a single top-sky (non-Mode 7) -> bottom-ground (Mode 7) horizon split; leaving Mode 7 still falls back.
  const bool entering_mode7 = platform.hd_has_scene && !blank && !frame.mode7 && mode7;
  if(platform.hd_has_scene && !blank && frame.mode7 && !mode7) {
    platform.hd_unsupported = true;
    return;
  }
  const auto& layer_window = ppu.bg1.window;
  const bool active_mode7 = frame.mode7 || (!blank && mode7);
  if(active_mode7
      && (platform.hd_saw_blank || ppu.io.extbg || ppu.dac.io.directColor || ppu.mode7.repeat >= 2u
          || ppu.bg1.io.mosaicEnable || (layer_window.aboveEnable && (layer_window.oneEnable || layer_window.twoEnable))
          || !std::all_of(ppu.dac.windowAbove, ppu.dac.windowAbove + HdWidth, [](bool enabled) { return enabled; })
          || (frame.mode7 && (m7sel != platform.hd_m7sel || ppu.io.displayBrightness != platform.hd_mode7_brightness
              || !std::equal(platform.hd_mode7_palette.begin(), platform.hd_mode7_palette.end(), ppu.dac.cgram))))) {
    platform.hd_unsupported = true;
    return;
  }
  if(frame.mode7 && mode7_transform != platform.hd_mode7_transform) {
    frame.mode7_raster_changed = true;
  }
  const auto& colors = hd_color_row(platform, ppu);
  if((!blank && !platform.hd_has_scene) || entering_mode7) {
    frame.mode7 = mode7;
    if(entering_mode7) frame.mode7_raster_changed = true;
    if(mode7) frame.mode7_start_line = static_cast<std::uint16_t>(y);
    platform.hd_m7sel = m7sel;
    platform.hd_mode7_transform = mode7_transform;
    capture_hd_scene(platform, ppu, y, mode7);
    if(mode7) capture_mode7_map(platform, ppu, colors);
    std::copy_n(ppu.vram.data, platform.hd_vram.size(), platform.hd_vram.begin());
    frame.vram.assign(platform.hd_vram.begin(), platform.hd_vram.end());
    platform.hd_has_scene = true;
  }

  const auto& capture = ppu.layerCapture;
  for(unsigned layer = 0; layer < frame.priorities.size(); ++layer) {
    frame.priorities[layer] = std::max(frame.priorities[layer], static_cast<unsigned>(capture.priorities[layer]));
  }
  const std::uint32_t backdrop = 0xff000000u | colors[ppu.dac.cgram[0]];
  const HdBlendMode scanline_blend = ppu.dac.io.colorMode
      ? (ppu.dac.io.colorHalve ? HdBlendMode::SubHalf : HdBlendMode::Sub)
      : (ppu.dac.io.colorHalve ? HdBlendMode::AddHalf : HdBlendMode::Add);
  const std::array<bool, 4> bg_above{
      static_cast<bool>(ppu.bg1.io.aboveEnable), static_cast<bool>(ppu.bg2.io.aboveEnable),
      static_cast<bool>(ppu.bg3.io.aboveEnable), static_cast<bool>(ppu.bg4.io.aboveEnable),
  };
  frame.main_screen[y] = static_cast<std::uint8_t>(bg_above[0] | (bg_above[1] << 1) | (bg_above[2] << 2)
      | (bg_above[3] << 3) | (ppu.obj.io.aboveEnable << 4));
  for(unsigned layer = 0; layer < bg_above.size(); ++layer)
    frame.subscreen_rows[layer][y] = !bg_above[layer] && ppu.dac.io.blendMode != 0;
  for(unsigned x = 0; x < HdWidth; ++x) {
    const unsigned offset = y * HdWidth + x;
    const bool visible = !blank && ppu.dac.windowAbove[x];
    const auto source = ppu.dac.above[x].source;
    const auto& below = ppu.dac.below[x];
    const bool subscreen_bg = ppu.dac.io.blendMode != 0 && below.source < 4u
        && !bg_above[below.source] && below.priority != 0;
    if(!blank && ppu.dac.windowBelow[x] && ppu.dac.io.colorEnable[source]) {
      frame.color_math_used = true;
      if(subscreen_bg) {
        // Subscreen-only translucent BG (e.g. Crysta floating clouds/rings): keep main-screen
        // ground and sprites opaque and composite the subscreen BG with the active blend mode.
        frame.layer_blend[below.source] = scanline_blend;
        frame.priorities[below.source] = std::max(frame.priorities[below.source], 12u);
      } else if(below.source < 4u && bg_above[below.source] && source < 4u) {
        frame.layer_blend[source] = scanline_blend;
      } else if(source == CapturePPU::Source::OBJ2 && below.source < 4u && bg_above[below.source]) {
        frame.layer_blend[4] = scanline_blend;
      }
    }
    frame.backdrop[offset] = visible ? backdrop : 0xff000000u;
    for(unsigned layer = 0; layer < frame.backgrounds.size(); ++layer) {
      if(subscreen_bg && layer == below.source) {
        frame.backgrounds[layer][offset] = visible ? (0xff000000u | colors[below.color & 0x7fffu]) : 0u;
      } else {
        const auto color = capture.backgrounds[layer][x];
        frame.backgrounds[layer][offset] = visible && (color & 0x8000u) ? (0xff000000u | colors[color & 0x7fffu]) : 0u;
      }
    }
    const auto owner = capture.spriteOwner[x];
    if(visible && owner) {
      auto& box = frame.sprite_boxes[owner - 1u];
      box.left = std::min(box.left, static_cast<std::uint16_t>(x));
      box.top = std::min(box.top, static_cast<std::uint16_t>(y));
      box.right = std::max(box.right, static_cast<std::uint16_t>(x + 1u));
      box.bottom = std::max(box.bottom, static_cast<std::uint16_t>(y + 1u));
    }
    const bool blend_over_sprite = !blank && ppu.dac.windowBelow[x]
        && ppu.dac.io.colorEnable[source] && ppu.dac.io.blendMode != 0
        && (below.source == CapturePPU::Source::OBJ1 || below.source == CapturePPU::Source::OBJ2);
    const bool bg_occludes_sprite = source < 4u && !blend_over_sprite;
    const bool sprite_visible = visible && owner && !bg_occludes_sprite;
    frame.sprites[offset] = sprite_visible ? (static_cast<std::uint32_t>(owner) << 24) | colors[capture.sprites[x]] : 0u;
    if(sprite_visible) platform.hd_sprite_seen[owner - 1u] = true;
  }
}

auto finish_hd_frame(HeadlessPlatform& platform) -> void {
  auto& frame = platform.hd_frame;
  frame.valid = !platform.hd_unsupported && platform.hd_has_scene && platform.hd_rows == frame.height;
  if(!frame.valid) {
    frame.layer_blend = {};
    frame.color_math_used = false;
    frame.mode7 = false;
    frame.mode7_raster_changed = false;
    frame.mode7_start_line = 0;
    frame.mode7_map.clear();
    frame.bg_layouts = {};
    frame.sprite_boxes = {};
    frame.vram.clear();
    platform.tap.begin_frame(platform.frame_index, frame.width, frame.height);
    return;
  }
  if(!frame.mode7) frame.mode7_map.clear();
  auto& tap = platform.tap;
  const auto& oam = platform.hd_oam;
  for(unsigned i = 512; i < oam.size(); ++i) tap.record_mem_write(0, MemorySpace::Oam, i, oam[i]);
  for(unsigned i = 0; i < platform.hd_sprite_seen.size(); ++i) {
    if(!platform.hd_sprite_seen[i]) continue;
    for(unsigned j = 0; j < 4; ++j) tap.record_mem_write(0, MemorySpace::Oam, i * 4u + j, oam[i * 4u + j]);
    const unsigned tile = oam[i * 4u + 2u], attr = oam[i * 4u + 3u];
    const unsigned base = (platform.hd_obsel & 7u) << 14u;
    const unsigned gap = ((platform.hd_obsel >> 3u) & 3u) << 13u;
    const unsigned byte_address = base + ((attr & 1u) ? 0x2000u + gap : 0u) + tile * 32u;
    for(unsigned j = 0; j < 32u; j += 2u) {
      const unsigned offset = (byte_address + j) & 0xffffu;
      const auto word = platform.hd_vram[offset / 2u];
      tap.record_mem_write(0, MemorySpace::Vram, offset, static_cast<std::uint8_t>(word));
      tap.record_mem_write(0, MemorySpace::Vram, offset + 1u, static_cast<std::uint8_t>(word >> 8u));
    }
  }
}

struct CartridgeInfo {
  Region region = Region::NTSC;
  Mapping mapping = Mapping::LoROM;
  std::size_t sram_size = 0;
};

constexpr std::size_t HeaderSize = 0x40;
constexpr std::size_t LoROMHeaderOffset = 0x7fc0;
constexpr std::size_t HiROMHeaderOffset = 0xffc0;
constexpr std::size_t ExHiROMHeaderOffset = 0x40ffc0;
constexpr std::size_t StateHeaderSize = 4 + 1 + 16 + 512 + 1;
constexpr const char* StateSerializerVersion = "v146";

auto read_le16(std::span<const u8> data, std::size_t offset) -> std::uint16_t {
  return (std::uint16_t)data[offset] | ((std::uint16_t)data[offset + 1] << 8);
}

auto read_le32(std::span<const std::uint8_t> data, std::size_t offset) -> std::uint32_t {
  return (std::uint32_t)data[offset]
       | ((std::uint32_t)data[offset + 1] << 8)
       | ((std::uint32_t)data[offset + 2] << 16)
       | ((std::uint32_t)data[offset + 3] << 24);
}

auto write_file_atomic(const std::string& path, std::span<const std::uint8_t> bytes) -> std::string {
  const std::filesystem::path target(path);
  const std::filesystem::path tmp = path + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if(!out) return "cannot open temporary file for write: " + tmp.string();
    if(!bytes.empty()) {
      out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    out.flush();
    if(!out) {
      std::error_code ec;
      std::filesystem::remove(tmp, ec);
      return "failed to write file: " + tmp.string();
    }
  }
  std::error_code ec;
  std::filesystem::rename(tmp, target, ec);
  if(ec) {
    std::error_code rm_ec;
    std::filesystem::remove(tmp, rm_ec);
    return "failed to replace file " + path + ": " + ec.message();
  }
  return {};
}

auto detect_sram_size(std::uint8_t cart_type, std::uint8_t ram_size_code) -> std::size_t {
  if(ram_size_code == 0 || ram_size_code > 8) return 0;
  const std::uint8_t low = cart_type & 0x0f;
  if(low == 0x01 || low == 0x02 || low == 0x05 || low == 0x06 || low == 0x09 || low == 0x0a) {
    return std::size_t{1024} << ram_size_code;
  }
  return 0;
}

auto strip_copier_header(std::span<const u8> rom) -> std::span<const u8> {
  if(rom.size() > 512 && (rom.size() % 1024) == 512) return rom.subspan(512);
  return rom;
}

auto is_pal_region(std::uint8_t code) -> bool {
  return (code >= 0x02 && code <= 0x0c) || code == 0x11;
}

auto valid_ascii_title(std::span<const u8> title) -> bool {
  bool has_visible = false;
  for(u8 byte : title) {
    if(byte == 0x00) continue;
    if(byte < 0x20 || byte > 0x7e) return false;
    if(byte != ' ') has_visible = true;
  }
  return has_visible;
}

auto score_header(std::span<const u8> rom, std::size_t offset, Mapping mapping) -> int {
  if(offset + HeaderSize > rom.size()) return -1;
  const auto h = rom.subspan(offset, HeaderSize);

  int score = 0;
  if((read_le16(h, 0x1c) ^ read_le16(h, 0x1e)) == 0xffff) score += 4;

  const u8 mode = h[0x15];
  const u8 base_mode = mode & 0xef;
  if(mapping == Mapping::LoROM && (base_mode == 0x20 || base_mode == 0x22 || base_mode == 0x23)) {
    score += 2;
  } else if(mapping == Mapping::HiROM && base_mode == 0x21) {
    score += 2;
  } else if(mapping == Mapping::ExHiROM && base_mode == 0x25) {
    score += 3;
  } else if((mode & 0xe0) != 0x20) {
    score -= 2;
  }

  const auto reset = read_le16(h, 0x3c);
  if(reset >= 0x8000 && reset != 0xffff) score += 2;
  else if(reset < 0x8000) score -= 2;

  if(valid_ascii_title(h.subspan(0, 21))) score += 2;
  if(h[0x17] >= 0x05 && h[0x17] <= 0x0d) score += 1;
  if(h[0x19] <= 0x14) score += 1;
  return score;
}

auto detect_cartridge(std::span<const u8> rom) -> CartridgeInfo {
  struct Candidate {
    std::size_t offset;
    Mapping mapping;
  };
  static constexpr Candidate candidates[] = {
    {LoROMHeaderOffset, Mapping::LoROM},
    {HiROMHeaderOffset, Mapping::HiROM},
    {ExHiROMHeaderOffset, Mapping::ExHiROM},
  };

  int best_score = 3;  // require a plausible header before overriding NTSC/LoROM defaults
  std::size_t best_offset = LoROMHeaderOffset;
  Mapping best_mapping = Mapping::LoROM;
  bool found = false;

  for(const auto& candidate : candidates) {
    const int score = score_header(rom, candidate.offset, candidate.mapping);
    if(score > best_score) {
      best_score = score;
      best_offset = candidate.offset;
      best_mapping = candidate.mapping;
      found = true;
    }
  }

  if(!found) return {};
  const std::size_t sram_size = detect_sram_size(rom[best_offset + 0x16], rom[best_offset + 0x18]);
  return {is_pal_region(rom[best_offset + 0x19]) ? Region::PAL : Region::NTSC, best_mapping, sram_size};
}

auto board_name(Mapping mapping, bool has_ram) -> const char* {
  switch(mapping) {
  case Mapping::LoROM: return has_ram ? "LOROM-RAM" : "LOROM";
  case Mapping::HiROM: return has_ram ? "HIROM-RAM" : "HIROM";
  case Mapping::ExHiROM: return has_ram ? "EXHIROM-RAM" : "EXHIROM";
  }
  return has_ram ? "LOROM-RAM" : "LOROM";
}

auto make_system_pak() -> std::shared_ptr<nall::vfs::directory> {
  static constexpr char boards[] =
    "database\n"
    "  revision: 2026-11-14\n"
    "board: LOROM\n"
    "  memory type=ROM content=Program\n"
    "    map address=00-7d,80-ff:8000-ffff mask=0x8000\n"
    "board: LOROM-RAM\n"
    "  memory type=ROM content=Program\n"
    "    map address=00-7d,80-ff:8000-ffff mask=0x8000\n"
    "  memory type=RAM content=Save\n"
    "    map address=70-7d,f0-ff:0000-7fff mask=0x8000\n"
    "board: HIROM\n"
    "  memory type=ROM content=Program\n"
    "    map address=00-3f,80-bf:8000-ffff\n"
    "    map address=40-7d,c0-ff:0000-ffff\n"
    "board: HIROM-RAM\n"
    "  memory type=ROM content=Program\n"
    "    map address=00-3f,80-bf:8000-ffff\n"
    "    map address=40-7d,c0-ff:0000-ffff\n"
    "  memory type=RAM content=Save\n"
    "    map address=20-3f,a0-bf:6000-7fff mask=0xe000\n"
    "board: EXHIROM\n"
    "  memory type=ROM content=Program\n"
    "    map address=80-bf:8000-ffff size=0x400000\n"
    "    map address=c0-ff:0000-ffff size=0x400000\n"
    "    map address=00-3f:8000-ffff base=0x400000\n"
    "    map address=40-7d:0000-ffff base=0x400000\n"
    "board: EXHIROM-RAM\n"
    "  memory type=ROM content=Program\n"
    "    map address=80-bf:8000-ffff size=0x400000\n"
    "    map address=c0-ff:0000-ffff size=0x400000\n"
    "    map address=00-3f:8000-ffff base=0x400000\n"
    "    map address=40-7d:0000-ffff base=0x400000\n"
    "  memory type=RAM content=Save\n"
    "    map address=20-3f,a0-bf:6000-7fff mask=0xe000\n";

  auto pak = std::make_shared<nall::vfs::directory>();
  pak->append("ipl.rom", std::span<const u8>(SpcIpl));
  pak->append("boards.bml", std::span<const u8>((const u8*)boards, sizeof(boards) - 1));
  return pak;
}

auto make_cartridge_pak(std::span<const u8> rom, const CartridgeInfo& info) -> std::shared_ptr<nall::vfs::directory> {
  auto pak = std::make_shared<nall::vfs::directory>();
  pak->setAttribute("title", "snes2dhd");
  pak->setAttribute("region", info.region == Region::PAL ? "PAL" : "NTSC");
  // shortcut: standard LoROM/HiROM/ExHiROM + plain SRAM only, no coprocessors; upgrade when a game needs special chips
  pak->setAttribute("board", board_name(info.mapping, info.sram_size > 0));
  pak->append("program.rom", rom);
  if(info.sram_size > 0) {
    std::vector<u8> initial_ram(info.sram_size, 0xff);
    pak->append("save.ram", initial_ram);
  }
  return pak;
}

}  // namespace

std::string load(const std::string& rom_path) {
  unload();

  std::ifstream file(rom_path, std::ios::binary);
  if(!file) return "cannot open ROM: " + rom_path;
  std::vector<u8> raw_rom((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  if(raw_rom.empty()) return "empty ROM: " + rom_path;

  const auto rom = strip_copier_header(raw_rom);
  const auto info = detect_cartridge(rom);

  instance = std::make_unique<HeadlessPlatform>();
  nall::Hash::SHA256 sha256;
  sha256.input(raw_rom);
  instance->rom_sha256 = static_cast<const char*>(sha256.digest());
  instance->detected_region = info.region;
  instance->detected_mapping = info.mapping;
  instance->system_pak = make_system_pak();
  instance->cartridge_pak = make_cartridge_pak(rom, info);
  ares::platform = instance.get();

  // Selects the PPU implementation; must run before System::load maps the bus.
  ares::SuperFamicom::option("Pixel Accuracy", "false");

  const char* system_name = info.region == Region::PAL
    ? "[Nintendo] Super Famicom (PAL)"
    : "[Nintendo] Super Famicom (NTSC)";
  if(!ares::SuperFamicom::load(root, system_name)) {
    unload();
    return "ares: failed to load the Super Famicom system";
  }

  auto slot = root->find<ares::Node::Port>("Cartridge Slot");
  if(!slot) {
    unload();
    return "ares: no cartridge slot";
  }
  slot->allocate();
  slot->connect();
  if(!slot->connected()) {
    unload();
    return "ares: failed to connect the cartridge";
  }

  // Fixed controller 1 keyboard input: attach the Gamepad before powering so the
  // unchanged power sequence sees the final node tree.
  auto port = root->find<ares::Node::Port>("Controller Port 1");
  if(!port) {
    unload();
    return "ares: no controller port 1";
  }
  auto gamepad = port->allocate("Gamepad");
  if(!gamepad || port->connected().get() != gamepad.get()) {
    unload();
    return "ares: failed to connect the gamepad";
  }

  static constexpr const char* names[] = {
    "B", "Y", "Select", "Start", "Up", "Down", "Left", "Right", "A", "X", "L", "R",
  };
  for(std::size_t bit = 0; bit < instance->buttons.size(); bit++) {
    auto button = gamepad->find<ares::Node::Input::Button>(names[bit]);
    if(!button) {
      unload();
      return "ares: gamepad is missing a button";
    }
    instance->buttons[bit] = button;
  }

  // System::power seeds from the clock and fills chip RAM before a seed can be
  // set, so run its single power pass here from a fixed seed. Calling it twice
  // would leave one unconsumed Thread entry per chip after the first run.
  for(auto& setting : root->find<ares::Node::Setting::Setting>()) setting->setLatch();
  ares::SuperFamicom::random.entropy(ares::Random::Entropy::Low);
  ares::SuperFamicom::random.seed(ares::Random::Default);
  ares::SuperFamicom::cpu.power(false);
  ares::SuperFamicom::smp.power(false);
  ares::SuperFamicom::dsp.power(false);
  ares::SuperFamicom::ppu.power(false);
  ares::SuperFamicom::cartridge.power(false);
  ares::SuperFamicom::scheduler.power(ares::SuperFamicom::cpu);

  return {};
}

Region region() {
  return instance ? instance->detected_region : Region::NTSC;
}

Mapping mapping() {
  return instance ? instance->detected_mapping : Mapping::LoROM;
}

void set_buttons(std::uint16_t buttons) {
  if(!instance) return;  // nothing loaded: no-op, nothing retained
  instance->button_mask = buttons & 0x0fff;
}

void set_hd_frame_capture(bool enabled, std::span<const std::uint32_t> wram) {
  if(!instance) return;
  instance->hd_enabled = enabled;
  instance->hd_frame.valid = false;
  instance->hd_wram.assign(wram.begin(), wram.end());
}

const HdFrame& last_hd_frame() {
  static const HdFrame empty{};
  return instance ? instance->hd_frame : empty;
}

std::string_view loaded_rom_sha256() {
  return instance ? std::string_view(instance->rom_sha256) : std::string_view{};
}

const Frame& run_frame() {
  std::unique_lock lock(instance->mutex);
  instance->snapshot_ready = false;
  instance->frame_ready = false;
  instance->audio_samples.clear();
  auto& capture = ares::SuperFamicom::ppuPerformanceImpl.layerCapture;
  if(instance->hd_enabled) {
    instance->hd_rows = 0;
    instance->hd_has_scene = instance->hd_unsupported = instance->hd_saw_blank = false;
    instance->hd_tm = 0;
    instance->hd_frame.priorities = {};
    instance->hd_frame.layer_blend = {};
    instance->hd_frame.color_math_used = false;
    instance->hd_frame.mode7 = instance->hd_frame.mode7_raster_changed = instance->hd_frame.valid = false;
    instance->hd_frame.mode7_start_line = 0;
    instance->hd_sprite_seen = {};
    capture.context = instance.get();
    capture.scanline = capture_hd_scanline;
  }
  root->run();
  capture.scanline = nullptr;
  capture.context = nullptr;
  instance->frame_condition.wait(lock, [&] { return instance->frame_ready; });
  instance->frame.overscan = ares::SuperFamicom::ppuPerformanceImpl.overscan();
  if(instance->hd_enabled) {
    finish_hd_frame(*instance);
  } else {
    instance->tap.begin_frame(instance->frame_index, static_cast<std::uint16_t>(instance->frame.width),
                              static_cast<std::uint16_t>(instance->frame.height));
  }
  ++instance->frame_index;
  instance->snapshot_ready = true;
  return instance->frame;
}

const FrameState& last_frame_state() {
  static const FrameState empty{};
  return instance ? instance->tap.finish_frame() : empty;
}

std::string snapshot_frame_state(FrameState& out, std::span<const std::uint32_t> wram) {
  if(!instance || !instance->snapshot_ready) return "snapshot requires a completed run_frame()";
  for(const auto addr : wram) {
    if(addr >= 0x20000u && (addr < 0x7e0000u || addr > 0x7fffffu)) return "invalid WRAM selector";
  }

  TapAdapter tap;
  tap.begin_frame(instance->frame_index - 1, static_cast<std::uint16_t>(instance->frame.width),
                  static_cast<std::uint16_t>(instance->frame.height));
  const auto& ppu = ares::SuperFamicom::ppuPerformanceImpl;
  auto reg = [&](std::uint16_t addr, unsigned value) { tap.record_reg_write(0, addr, static_cast<std::uint8_t>(value)); };
  auto reg16 = [&](std::uint16_t addr, unsigned value) { reg(addr, value); reg(addr, value >> 8); };
  reg(0x2100, ppu.io.displayBrightness | (ppu.io.displayDisable << 7));
  reg(0x2101, (ppu.obj.io.tiledataAddress >> 13) | (ppu.obj.io.nameselect << 3) | (ppu.obj.io.baseSize << 5));
  reg(0x2105, ppu.io.bgMode | (ppu.io.bgPriority << 3) | (ppu.bg1.io.tileSize << 4)
              | (ppu.bg2.io.tileSize << 5) | (ppu.bg3.io.tileSize << 6) | (ppu.bg4.io.tileSize << 7));
  if(ppu.io.bgMode == 7) {
    // These shared ports represent Mode 7 offsets, not both interpretations of the BG1 latch.
    reg16(0x210d, ppu.mode7.hoffset);
    reg16(0x210e, ppu.mode7.voffset);
    reg(0x211a, (ppu.mode7.repeat << 6) | (ppu.mode7.vflip << 1) | ppu.mode7.hflip);
    reg16(0x211b, ppu.mode7.a);
    reg16(0x211c, ppu.mode7.b);
    reg16(0x211d, ppu.mode7.c);
    reg16(0x211e, ppu.mode7.d);
    reg16(0x211f, ppu.mode7.hcenter);
    reg16(0x2120, ppu.mode7.vcenter);
  }
  reg(0x212c, ppu.bg1.io.aboveEnable | (ppu.bg2.io.aboveEnable << 1) | (ppu.bg3.io.aboveEnable << 2)
              | (ppu.bg4.io.aboveEnable << 3) | (ppu.obj.io.aboveEnable << 4));
  reg(0x212d, ppu.bg1.io.belowEnable | (ppu.bg2.io.belowEnable << 1) | (ppu.bg3.io.belowEnable << 2)
              | (ppu.bg4.io.belowEnable << 3) | (ppu.obj.io.belowEnable << 4));
  reg(0x2133, ppu.io.interlace | (ppu.obj.io.interlace << 1) | (ppu.io.overscan << 2)
              | (ppu.io.pseudoHires << 3) | (ppu.io.extbg << 6));
  for(unsigned addr = 0; addr < 65536; ++addr) {
    tap.record_mem_write(0, MemorySpace::Vram, addr, static_cast<std::uint8_t>(ppu.vram.data[addr / 2] >> ((addr & 1) * 8)));
  }
  // OAM::read only decodes its packed object storage; it does not use the PPU memory ports.
  auto& oam = ares::SuperFamicom::ppuPerformanceImpl.obj.oam;
  for(unsigned addr = 0; addr < 544; ++addr) tap.record_mem_write(0, MemorySpace::Oam, addr, oam.read(addr));
  for(unsigned addr = 0; addr < 512; ++addr) {
    tap.record_mem_write(0, MemorySpace::Cgram, addr, static_cast<std::uint8_t>(ppu.dac.cgram[addr / 2] >> ((addr & 1) * 8)));
  }
  for(const auto addr : wram) {
    const auto offset = addr >= 0x7e0000u ? addr - 0x7e0000u : addr;
    tap.record_mem_write(0, MemorySpace::Wram, addr, ares::SuperFamicom::cpu.wram[offset]);
  }
  out = tap.finish_frame();
  return {};
}

std::span<const std::int16_t> audio_samples() {
  if(!instance) return {};
  return {instance->audio_samples.data(), instance->audio_samples.size()};
}

std::vector<std::uint8_t> save_state() {
  if(!root || !instance) return {};
  instance->snapshot_ready = false;
  auto serialized = root->serialize(true);
  if(!serialized.data() || serialized.size() == 0) return {};
  instance->expected_state_size = serialized.size();
  return {serialized.data(), serialized.data() + serialized.size()};
}

std::string load_state(std::span<const std::uint8_t> data) {
  if(!root || !instance) return "cannot load state: no ROM loaded";
  instance->snapshot_ready = false;
  if(data.size() < StateHeaderSize) return "invalid save state: empty or truncated header";

  // Validate header fields and exact byte length before calling ares's unserializer,
  // because nall::serializer silently zero-extends reads past the end of a short buffer.
  if(read_le32(data, 0) != ares::SerializerSignature) {
    return "invalid save state: bad signature";
  }
  // Only accept synchronized states; unsynchronized states embed raw host cothread stacks.
  if(data[4] != 1) {
    return "invalid save state: unsynchronized state is not supported";
  }
  char version[17] = {};
  std::memcpy(version, data.data() + 5, 16);
  if(std::strcmp(version, StateSerializerVersion) != 0) {
    return "invalid save state: unsupported serializer version";
  }
  const bool ppu_accurate = data[533] != 0;
  if(data[533] > 1 || ppu_accurate != ares::SuperFamicom::ppu.accurate) {
    return "invalid save state: PPU mode mismatch";
  }

  if(instance->expected_state_size == 0) {
    instance->expected_state_size = root->serialize(true).size();
  }
  if(data.size() != instance->expected_state_size) {
    return "invalid save state: unexpected byte size";
  }

  serializer s(data.data(), static_cast<u32>(data.size()));
  if(!root->unserialize(s)) {
    return "invalid save state: ares rejected state buffer";
  }
  instance->hd_frame.valid = false;
  return {};
}

bool has_sram() {
  return instance && root && ares::SuperFamicom::cartridge.ram.size() > 0;
}

std::string load_sram(const std::string& path) {
  if(!has_sram()) return "cannot load SRAM: cartridge has no save RAM";
  std::ifstream in(path, std::ios::binary);
  if(!in) return "cannot open SRAM file: " + path;
  std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if(in.bad()) return "failed to read SRAM file: " + path;
  if(bytes.empty()) return "empty SRAM file: " + path;

  auto& ram = ares::SuperFamicom::cartridge.ram;
  const std::size_t count = std::min<std::size_t>(bytes.size(), ram.size());
  std::memcpy(ram.data(), bytes.data(), count);
  return {};
}

std::string save_sram(const std::string& path) {
  if(!has_sram()) return "cannot save SRAM: cartridge has no save RAM";
  auto& ram = ares::SuperFamicom::cartridge.ram;
  const auto bytes = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(ram.data()), ram.size());
  return write_file_atomic(path, bytes);
}

void unload() {
  if(root) root->unload();
  root.reset();
  ares::platform = nullptr;
  instance.reset();
}

}  // namespace snes2dhd
