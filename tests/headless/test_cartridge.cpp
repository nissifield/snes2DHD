// Cartridge mapping (LoROM/HiROM/ExHiROM), region (NTSC/PAL), SMC copier
// header stripping, and per-frame audio capture regression using synthetic ROMs.

#include <core/core.hpp>
#include <core/hd_frame.hpp>
#include <core/tap_adapter.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

namespace {

int failures = 0;

auto fail(const std::string& message) -> void {
  std::fprintf(stderr, "cartridge: %s\n", message.c_str());
  failures++;
}

auto write_le16(std::vector<std::uint8_t>& rom, std::size_t offset, std::uint16_t value) -> void {
  rom[offset] = (std::uint8_t)(value & 0xff);
  rom[offset + 1] = (std::uint8_t)((value >> 8) & 0xff);
}

auto finalize_header(std::vector<std::uint8_t>& rom, std::size_t header, const char* title,
                     std::uint8_t mode, std::uint8_t rom_size_code, std::uint8_t region_code) -> void {
  for(std::size_t i = 0; i < 21; i++) {
    rom[header + i] = (std::uint8_t)(title[i] ? title[i] : ' ');
  }
  rom[header + 0x15] = mode;
  rom[header + 0x16] = 0x00;  // ROM only
  rom[header + 0x17] = rom_size_code;
  rom[header + 0x18] = 0x00;  // no RAM
  rom[header + 0x19] = region_code;
  rom[header + 0x1a] = 0x00;
  rom[header + 0x1b] = 0x00;
  for(std::size_t vec = 0x20; vec < 0x40; vec += 2) {
    write_le16(rom, header + vec, 0x8000);
  }

  write_le16(rom, header + 0x1c, 0xffff);
  write_le16(rom, header + 0x1e, 0x0000);
  std::uint32_t sum = 0;
  for(std::uint8_t byte : rom) sum += byte;
  const std::uint16_t checksum = (std::uint16_t)(sum & 0xffff);
  write_le16(rom, header + 0x1c, (std::uint16_t)(checksum ^ 0xffff));
  write_le16(rom, header + 0x1e, checksum);
}

// 65816 program: set CGRAM0 to a constant 15-bit BGR555 colour, turn screen on, loop.
auto make_constant_colour_code(std::uint16_t bgr555) -> std::vector<std::uint8_t> {
  return {
    0x78, 0x18, 0xfb,                                // SEI; CLC; XCE
    0xa9, 0x80, 0x8d, 0x00, 0x21,                    // LDA #$80; STA $2100 (force blank)
    0x9c, 0x21, 0x21,                                // STZ $2121 (CGRAM index 0)
    0xa9, (std::uint8_t)(bgr555 & 0xff), 0x8d, 0x22, 0x21,
    0xa9, (std::uint8_t)((bgr555 >> 8) & 0xff), 0x8d, 0x22, 0x21,
    0xa9, 0x0f, 0x8d, 0x00, 0x21,                    // LDA #$0F; STA $2100 (screen on)
    0x80, 0xfe,                                      // BRA $FE
  };
}

// 65816 program: read 16-bit BGR555 colour from $C0:0000-$C0:0001 and show it on CGRAM0.
auto make_read_c0_colour_code() -> std::vector<std::uint8_t> {
  return {
    0x78, 0x18, 0xfb,              // SEI; CLC; XCE
    0xa9, 0x80, 0x8d, 0x00, 0x21,  // LDA #$80; STA $2100 (force blank)
    0x9c, 0x21, 0x21,              // STZ $2121 (CGRAM index 0)
    0xaf, 0x00, 0x00, 0xc0,        // LDA $C00000
    0x8d, 0x22, 0x21,              // STA $2122
    0xaf, 0x01, 0x00, 0xc0,        // LDA $C00001
    0x8d, 0x22, 0x21,              // STA $2122
    0xa9, 0x0f, 0x8d, 0x00, 0x21,  // LDA #$0F; STA $2100 (screen on)
    0x80, 0xfe,                    // BRA $FE
  };
}

auto make_lorom(std::uint16_t bgr555, std::uint8_t region_code, bool with_header,
                bool with_copier_header) -> std::vector<std::uint8_t> {
  std::vector<std::uint8_t> rom(0x8000, 0xff);
  const auto code = make_constant_colour_code(bgr555);
  for(std::size_t i = 0; i < code.size(); i++) rom[i] = code[i];

  if(with_header) {
    finalize_header(rom, 0x7fc0, "SYNTH LOROM TEST     ", 0x20, 0x05, region_code);
  } else {
    // Minimal headerless ROM: zero out header area except reset vectors so score stays below threshold.
    for(std::size_t i = 0x7fc0; i < 0x7fe0; i++) rom[i] = 0x00;
    for(std::size_t vec = 0x7fe0; vec < 0x8000; vec += 2) write_le16(rom, vec, 0x8000);
  }

  if(!with_copier_header) return rom;
  std::vector<std::uint8_t> smc(512, 0x00);
  smc[0] = 0x04;
  smc.insert(smc.end(), rom.begin(), rom.end());
  return smc;
}

// Synthetic HiROM layout (128 KiB, Chrono Trigger US / Terranigma PAL style Fast HiROM):
// - $00:8000 (file 0x08000) jumps to $C1:0000 (file 0x10000)
// - $C1:0000 reads the colour from $C0:0000 (file 0x00000)
auto make_hirom(std::uint8_t region_code, std::uint16_t bgr555) -> std::vector<std::uint8_t> {
  std::vector<std::uint8_t> rom(0x20000, 0xff);
  write_le16(rom, 0x00000, bgr555);

  // At $00:8000 (file 0x08000): JML $C10000
  rom[0x08000] = 0x5c;
  rom[0x08001] = 0x00;
  rom[0x08002] = 0x00;
  rom[0x08003] = 0xc1;

  const auto code = make_read_c0_colour_code();
  for(std::size_t i = 0; i < code.size(); i++) rom[0x10000 + i] = code[i];

  const char* title = region_code == 0x01 ? "SYNTH HIROM NTSC     " : "SYNTH HIROM PAL      ";
  finalize_header(rom, 0x0ffc0, title, 0x31, 0x07, region_code);
  return rom;
}

// Synthetic ExHiROM layout (4 MiB + 64 KiB):
// - $00:8000 (file 0x408000) reads colour from $C0:0000 (file 0x000000)
auto make_exhirom(std::uint16_t bgr555) -> std::vector<std::uint8_t> {
  std::vector<std::uint8_t> rom(0x410000, 0xff);
  write_le16(rom, 0x000000, bgr555);

  const auto code = make_read_c0_colour_code();
  for(std::size_t i = 0; i < code.size(); i++) rom[0x408000 + i] = code[i];

  finalize_header(rom, 0x40ffc0, "SYNTH EXHIROM TEST   ", 0x35, 0x0d, 0x01);
  return rom;
}

struct TempDir {
  std::filesystem::path path;
  explicit TempDir(const char* name) {
    path = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
};

auto write_rom(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) -> std::string {
  std::ofstream out(path, std::ios::binary);
  out.write((const char*)bytes.data(), (std::streamsize)bytes.size());
  return path.string();
}

struct RunResult {
  snes2dhd::Region region = snes2dhd::Region::NTSC;
  snes2dhd::Mapping mapping = snes2dhd::Mapping::LoROM;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::vector<std::uint32_t> pixels;
  std::vector<std::int16_t> audio;
};

auto check_channel(const char* label, const RunResult& frame, char channel) -> void {
  if(frame.width == 0 || frame.height == 0 || frame.pixels.empty()) {
    fail(std::string(label) + ": empty frame");
    return;
  }
  const std::uint32_t pixel = frame.pixels[(frame.height / 2) * frame.width + (frame.width / 2)];
  const std::uint8_t r = (pixel >> 16) & 0xff;
  const std::uint8_t g = (pixel >> 8) & 0xff;
  const std::uint8_t b = pixel & 0xff;
  bool ok = false;
  if(channel == 'R') ok = r > 0xc0 && g == 0 && b == 0;
  if(channel == 'G') ok = g > 0xc0 && r == 0 && b == 0;
  if(channel == 'B') ok = b > 0xc0 && r == 0 && g == 0;
  if(!ok) {
    char buf[128];
    std::snprintf(buf, sizeof(buf), "%s: unexpected pixel %08x for channel %c", label, pixel, channel);
    fail(buf);
  }
}

auto run_rom(const char* label, const std::string& path, int frames) -> RunResult {
  RunResult result;
  if(auto error = snes2dhd::load(path); !error.empty()) {
    fail(std::string(label) + ": load failed: " + error);
    return result;
  }
  result.region = snes2dhd::region();
  result.mapping = snes2dhd::mapping();
  if(!snes2dhd::audio_samples().empty()) {
    fail(std::string(label) + ": audio_samples must be empty right after load()");
  }

  const snes2dhd::Frame* frame = nullptr;
  for(int i = 0; i < frames; i++) {
    frame = &snes2dhd::run_frame();
    const auto audio = snes2dhd::audio_samples();
    if(audio.empty() || (audio.size() % 2) != 0) {
      fail(std::string(label) + ": audio_samples missing or not stereo aligned");
    }
    // Frame 0 runs from power-on vcounter=0 to vcounter=240; subsequent frames span a full field.
    if(i > 0) {
      if(result.region == snes2dhd::Region::NTSC && (audio.size() < 1450 || audio.size() > 1750)) {
        fail(std::string(label) + ": NTSC audio sample count out of expected 48kHz range: " +
             std::to_string(audio.size()));
      }
      if(result.region == snes2dhd::Region::PAL && (audio.size() < 1750 || audio.size() > 2150)) {
        fail(std::string(label) + ": PAL audio sample count out of expected 48kHz range: " +
             std::to_string(audio.size()));
      }
    }
  }

  if(frame) {
    result.width = frame->width;
    result.height = frame->height;
    result.pixels = frame->pixels;
  }
  const auto last_audio = snes2dhd::audio_samples();
  result.audio.assign(last_audio.begin(), last_audio.end());

  snes2dhd::unload();
  if(!snes2dhd::audio_samples().empty()) {
    fail(std::string(label) + ": audio_samples not cleared on unload()");
  }
  if(snes2dhd::region() != snes2dhd::Region::NTSC || snes2dhd::mapping() != snes2dhd::Mapping::LoROM) {
    fail(std::string(label) + ": region/mapping did not reset to defaults on unload()");
  }
  return result;
}

auto check_snapshot(const std::filesystem::path& directory) -> void {
  using namespace snes2dhd;
  FrameState sentinel;
  sentinel.frame_index = 999;
  FrameState snapshot = sentinel;
  if(snapshot_frame_state(snapshot).empty() || snapshot != sentinel) fail("snapshot while unloaded changed output");
  auto rom = make_lorom(0x001f, 0x01, true, false);
  auto code = make_constant_colour_code(0x001f);
  code.resize(code.size() - 2);
  auto store = [&](std::uint16_t addr, std::uint8_t value) {
    code.insert(code.end(), {0xa9, value, 0x8d, static_cast<std::uint8_t>(addr), static_cast<std::uint8_t>(addr >> 8)});
  };
  store(0x2100, 0x80);
  store(0x2115, 0x80);
  store(0x2116, 0);
  store(0x2117, 0);
  store(0x2118, 0x12);
  store(0x2119, 0x34);
  store(0x2102, 0);
  store(0x2103, 0);
  for(const auto value : {7, 9, 11, 0x32}) store(0x2104, value);
  store(0x0000, 0x5a);
  store(0x2133, 8);  // Pseudo-hires deliberately selects HD fallback.
  store(0x2100, 0x0f);
  code.insert(code.end(), {0x80, 0xfe});
  std::copy(code.begin(), code.end(), rom.begin());
  finalize_header(rom, 0x7fc0, "SYNTH SNAPSHOT TEST  ", 0x20, 0x05, 0x01);
  const auto path = write_rom(directory / "snapshot.sfc", rom);
  if(const auto message = load(path); !message.empty()) {
    fail(message);
    return;
  }
  if(snapshot_frame_state(snapshot).empty() || snapshot != sentinel) fail("snapshot before first frame changed output");
  for(int n = 0; n < 3; ++n) (void)run_frame();
  const auto stock = run_frame();
  const std::uint32_t selectors[] = {0, 0x7e0000, 0x1ffff, 0x7fffff};
  const auto hd_state = last_frame_state();
  if(const auto message = snapshot_frame_state(snapshot, selectors); !message.empty()) {
    fail(message);
    unload();
    return;
  }
  if(hd_state != last_frame_state()) fail("snapshot changed HD tap state");
  if(snapshot.frame_index != 3 || snapshot.width != stock.width || snapshot.height != stock.height
      || snapshot.mem_writes.size() != 65536 + 544 + 512 + 4) fail("snapshot header or memory size");
  std::size_t counts[4] = {};
  std::vector<std::uint8_t> memory[4];
  for(const auto& write : snapshot.mem_writes) {
    const auto space = static_cast<unsigned>(write.space);
    if(space >= 4) {
      fail("snapshot invalid memory space");
      unload();
      return;
    }
    if(write.scanline != 0 || (space < 3 && write.addr != counts[space])) fail("snapshot memory ordering");
    ++counts[space];
    memory[space].push_back(write.value);
  }
  if(counts[0] != 65536 || counts[1] != 544 || counts[2] != 512 || counts[3] != 4) {
    fail("snapshot memory space sizes");
    unload();
    return;
  }
  if(memory[0][0] != 0x12 || memory[0][1] != 0x34 || memory[1][0] != 7 || memory[1][1] != 9
      || memory[1][2] != 11 || memory[1][3] != 0x32 || memory[2][0] != 0x1f || memory[2][1] != 0
      || memory[3][0] != 0x5a || memory[3][1] != 0x5a || memory[3][2] != memory[3][3]) fail("snapshot memory values");
  FrameState repeat;
  if(!snapshot_frame_state(repeat, selectors).empty() || serialize_frame_state(repeat) != serialize_frame_state(snapshot))
    fail("snapshot is not byte repeatable");
  if(snapshot.reg_writes != std::vector<RegWrite>{{0, 0x00, 0x0f}, {0, 0x01, 0}, {0, 0x05, 0},
                                                {0, 0x2c, 0}, {0, 0x2d, 0}, {0, 0x33, 8}})
    fail("snapshot decoded register inventory");
  const std::uint32_t invalid[] = {0x20000};
  if(snapshot_frame_state(repeat, invalid).empty() || repeat != snapshot) fail("invalid WRAM selector changed output");
  const std::uint32_t invalid_bank[] = {0x800000};
  if(snapshot_frame_state(repeat, invalid_bank).empty() || repeat != snapshot) fail("invalid WRAM bank changed output");

  set_hd_frame_capture(true);
  const auto captured_stock = run_frame();
  if(last_hd_frame().valid || !snapshot_frame_state(repeat).empty() || captured_stock.pixels != stock.pixels)
    fail("snapshot of unsupported HD frame changed stock output or failed");
  const auto empty_hd_state = last_frame_state();
  if(!snapshot_frame_state(repeat).empty() || last_frame_state() != empty_hd_state) fail("snapshot mutated HD tap");
  set_hd_frame_capture(false);
  const auto saved = save_state();
  const auto previous = repeat;
  if(saved.empty() || snapshot_frame_state(repeat).empty() || repeat != previous) fail("save synchronization left stale snapshot ready");
  (void)run_frame();
  if(!snapshot_frame_state(repeat).empty()) fail("frame did not restore snapshot readiness");
  const auto before_restore = repeat;
  if(!load_state(saved).empty() || snapshot_frame_state(repeat).empty() || repeat != before_restore)
    fail("restore left stale snapshot ready or changed output");
  (void)run_frame();
  if(!snapshot_frame_state(repeat).empty()) fail("post-restore snapshot unavailable");
  if(load_state({}).empty() || snapshot_frame_state(repeat).empty()) fail("failed load left snapshot ready");
  unload();
  const auto before_unload = repeat;
  if(snapshot_frame_state(repeat).empty() || repeat != before_unload) fail("unload left snapshot ready");
}

auto make_state_fixture(const char* rom, const char* output) -> int {
  using namespace snes2dhd;
  if(const auto message = load(rom); !message.empty()) {
    fail(message);
    return 1;
  }
  for(int n = 0; n < 30; ++n) (void)run_frame();
  const auto bytes = save_state();
  std::ofstream file(output, std::ios::binary | std::ios::trunc);
  if(!bytes.empty()) file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  file.close();
  if(bytes.empty() || !file) {
    fail("cannot write synthetic state fixture");
    unload();
    return 1;
  }
  for(int n = 0; n < 4; ++n) (void)run_frame();
  FrameState frame;
  const std::uint32_t selector[] = {0};
  if(const auto message = snapshot_frame_state(frame, selector); !message.empty()) {
    fail(message);
    unload();
    return 1;
  }
  std::printf("state_fixture: resumed_wram=%u\n", static_cast<unsigned>(frame.mem_writes.back().value));
  unload();
  return 0;
}

}  // namespace

auto main(int argc, char** argv) -> int {
  if(argc == 4 && std::strcmp(argv[1], "--state-fixture") == 0) return make_state_fixture(argv[2], argv[3]);
  if(argc != 1) {
    fail("usage: test_cartridge [--state-fixture ROM OUT]");
    return 2;
  }
  if(snes2dhd::region() != snes2dhd::Region::NTSC || snes2dhd::mapping() != snes2dhd::Mapping::LoROM) {
    fail("initial unloaded region/mapping defaults unexpected");
  }
  if(!snes2dhd::audio_samples().empty()) fail("initial audio_samples not empty");

  TempDir tmp("snes2dhd-test-cartridge");
  check_snapshot(tmp.path);

  // 1. LoROM NTSC + 512-byte SMC copier header equivalence.
  const auto lorom_path = write_rom(tmp.path / "lorom.sfc", make_lorom(0x001f, 0x01, true, false));
  const auto smc_path = write_rom(tmp.path / "lorom.smc", make_lorom(0x001f, 0x01, true, true));
  const auto lorom = run_rom("LoROM NTSC", lorom_path, 4);
  const auto smc = run_rom("LoROM SMC", smc_path, 4);
  if(lorom.region != snes2dhd::Region::NTSC || lorom.mapping != snes2dhd::Mapping::LoROM) {
    fail("LoROM NTSC detected wrong region or mapping");
  }
  if(smc.region != snes2dhd::Region::NTSC || smc.mapping != snes2dhd::Mapping::LoROM) {
    fail("LoROM SMC detected wrong region or mapping");
  }
  if(lorom.pixels != smc.pixels || lorom.audio != smc.audio) {
    fail("512-byte SMC copier header changed emulation output");
  }
  check_channel("LoROM NTSC", lorom, 'R');

  // 2. Minimal headerless ROM defaults cleanly to LoROM NTSC.
  const auto headerless_path = write_rom(tmp.path / "headerless.sfc", make_lorom(0x03e0, 0x00, false, false));
  const auto headerless = run_rom("Headerless", headerless_path, 4);
  if(headerless.region != snes2dhd::Region::NTSC || headerless.mapping != snes2dhd::Mapping::LoROM) {
    fail("headerless ROM did not default to LoROM NTSC");
  }
  check_channel("Headerless", headerless, 'G');

  // 3. Synthetic HiROM NTSC (Chrono Trigger US layout).
  const auto hirom_ntsc_path = write_rom(tmp.path / "hirom-ntsc.sfc", make_hirom(0x01, 0x03e0));
  const auto hirom_ntsc = run_rom("HiROM NTSC", hirom_ntsc_path, 4);
  const auto hirom_ntsc_repeat = run_rom("HiROM NTSC repeat", hirom_ntsc_path, 4);
  if(hirom_ntsc.region != snes2dhd::Region::NTSC || hirom_ntsc.mapping != snes2dhd::Mapping::HiROM) {
    fail("HiROM NTSC detected wrong region or mapping");
  }
  if(hirom_ntsc.pixels != hirom_ntsc_repeat.pixels || hirom_ntsc.audio != hirom_ntsc_repeat.audio) {
    fail("HiROM NTSC was not deterministic across reloads");
  }
  check_channel("HiROM NTSC", hirom_ntsc, 'G');

  // 4. Synthetic HiROM PAL (Terranigma PAL/EU layout).
  const auto hirom_pal_path = write_rom(tmp.path / "hirom-pal.sfc", make_hirom(0x02, 0x7c00));
  const auto hirom_pal = run_rom("HiROM PAL", hirom_pal_path, 4);
  if(hirom_pal.region != snes2dhd::Region::PAL || hirom_pal.mapping != snes2dhd::Mapping::HiROM) {
    fail("HiROM PAL detected wrong region or mapping");
  }
  check_channel("HiROM PAL", hirom_pal, 'B');
  if(hirom_pal.audio.size() <= hirom_ntsc.audio.size()) {
    fail("PAL frame did not emit more 48kHz audio samples than NTSC frame");
  }

  // 5. Additional PAL country code (0x11 Australia) + ExHiROM NTSC.
  const auto hirom_au_path = write_rom(tmp.path / "hirom-au.sfc", make_hirom(0x11, 0x7c00));
  const auto hirom_au = run_rom("HiROM AU PAL", hirom_au_path, 2);
  if(hirom_au.region != snes2dhd::Region::PAL || hirom_au.mapping != snes2dhd::Mapping::HiROM) {
    fail("region 0x11 did not detect HiROM PAL");
  }

  const auto exhirom_path = write_rom(tmp.path / "exhirom.sfc", make_exhirom(0x001f));
  const auto exhirom = run_rom("ExHiROM NTSC", exhirom_path, 4);
  if(exhirom.region != snes2dhd::Region::NTSC || exhirom.mapping != snes2dhd::Mapping::ExHiROM) {
    fail("ExHiROM NTSC detected wrong region or mapping");
  }
  check_channel("ExHiROM NTSC", exhirom, 'R');

  // The second block can report success only by reading past the first block's counter wrap.
  std::vector<std::uint8_t> boot = {0x78, 0x18, 0xfb};
  auto write_port = [&](std::uint8_t port, std::uint8_t value) {
    boot.insert(boot.end(), {0xa9, value, 0x8d, port, 0x21});
  };
  auto wait_port = [&](std::uint8_t port, std::uint8_t value) {
    boot.insert(boot.end(), {0xad, port, 0x21, 0xc9, value, 0xd0, 0xf9});
  };
  wait_port(0x40, 0xaa);
  wait_port(0x41, 0xbb);
  auto upload = [&](std::uint16_t address, std::span<const std::uint8_t> data,
                    std::uint8_t kick) {
    write_port(0x42, static_cast<std::uint8_t>(address));
    write_port(0x43, static_cast<std::uint8_t>(address >> 8));
    write_port(0x41, 0x01);
    write_port(0x40, kick);
    wait_port(0x40, kick);
    for(std::size_t index = 0; index < data.size(); ++index) {
      const auto counter = static_cast<std::uint8_t>(index);
      write_port(0x41, data[index]);
      write_port(0x40, counter);
      wait_port(0x40, counter);
    }
  };
  std::vector<std::uint8_t> data(257, 0);
  data.back() = 0x5a;  // $0300, after the counter wraps from $FF to $00
  upload(0x0200, data, 0xcc);
  // Original SPC program: MOV A,!$0300; MOV $F4,A; BRA forever.
  const std::uint8_t program[] = {0xe5, 0x00, 0x03, 0xc4, 0xf4, 0x2f, 0xfe};
  upload(0x0400, program, 0x02);  // previous block's final counter + 2
  write_port(0x41, 0x00);
  write_port(0x40, sizeof(program) + 1);
  wait_port(0x40, 0x5a);
  const auto red = make_constant_colour_code(0x001f);
  boot.insert(boot.end(), red.begin(), red.end());
  for(const std::uint8_t region_code : {0x01, 0x02}) {
    const char* label = region_code == 0x01 ? "SPC IPL upload NTSC" : "SPC IPL upload PAL";
    auto spc_rom = make_lorom(0x001f, region_code, true, false);
    for(std::size_t i = 0; i < boot.size(); ++i) spc_rom[i] = boot[i];
    finalize_header(spc_rom, 0x7fc0, "SYNTH SPC UPLOAD     ", 0x20, 0x05, region_code);
    const auto spc_path = write_rom(tmp.path / "spc-upload.sfc", spc_rom);
    check_channel(label, run_rom(label, spc_path, 4), 'R');
  }

  if(failures) {
    std::fprintf(stderr, "cartridge: %d failure(s)\n", failures);
    return 1;
  }
  std::printf("cartridge: LoROM/HiROM/ExHiROM NTSC/PAL and audio capture ok\n");
  return 0;
}
