#include <core/core.hpp>
#include <tools/tile_hash.hpp>

#include <nall/hash/sha256.hpp>
#include <nall/string.hpp>

#include <charconv>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>
#include <vector>

namespace {

auto usage() -> int {
  std::fputs("usage: snes2dhd-headless --frames N [--load-state PATH] [--dump-frame-state PATH [--wram ADDR ...]] <rom>\n"
             "       snes2dhd-headless --tile-hashes 2|4|8 DUMP\n", stderr);
  return 2;
}

template<typename T>
auto number(std::string_view text, T& out, bool allow_hex = false) -> bool {
  int base = 10;
  if(allow_hex && text.starts_with("0x")) {
    text.remove_prefix(2);
    base = 16;
  }
  if(text.empty()) return false;
  const auto result = std::from_chars(text.data(), text.data() + text.size(), out, base);
  return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

auto error(const std::string& message) -> int {
  std::fprintf(stderr, "%s\n", message.c_str());
  return 1;
}

auto read_state_file(const std::string& path, std::vector<std::uint8_t>& bytes) -> std::string {
  std::error_code ec;
  if(!std::filesystem::is_regular_file(path, ec)) return "state input must be a regular file: " + path;
  const auto size = std::filesystem::file_size(path, ec);
  if(ec) return "cannot stat state file: " + ec.message();
  if(size == 0 || size > 64ULL * 1024ULL * 1024ULL) return "state file size out of bounds: " + path;
  std::ifstream in(path, std::ios::binary);
  if(!in) return "cannot open state file: " + path;
  bytes.resize(static_cast<std::size_t>(size));
  in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if(!in || static_cast<std::uintmax_t>(in.gcount()) != size) return "failed to read state file: " + path;
  return {};
}

}  // namespace

auto main(int argc, char** argv) -> int {
  if(argc >= 2 && std::string_view(argv[1]) == "--tile-hashes") {
    unsigned bpp = 0;
    if(argc != 4 || !number(argv[2], bpp) || (bpp != 2 && bpp != 4 && bpp != 8)) return usage();
    snes2dhd::FrameState state;
    if(const auto message = snes2dhd::tools::read_frame_state_dump(argv[3], state); !message.empty()) return error(message);
    std::puts("vram_addr\tbpp\tsha256");
    for(const auto& tile : snes2dhd::tools::hash_vram_tiles(state, static_cast<std::uint8_t>(bpp))) {
      std::printf("0x%04x\t%u\t%s\n", tile.vram_addr, static_cast<unsigned>(tile.bpp), tile.sha256.c_str());
    }
    return std::fflush(stdout) != 0 || std::ferror(stdout) ? error("failed to write tile hashes") : 0;
  }

  long frames = 0;
  const char* dump = nullptr;
  const char* state_path = nullptr;
  const char* rom = nullptr;
  std::vector<std::uint32_t> wram;
  for(int i = 1; i < argc; ++i) {
    const std::string_view option(argv[i]);
    if(option == "--frames") {
      if(frames || ++i == argc) return usage();
      char* end = nullptr;
      errno = 0;
      frames = std::strtol(argv[i], &end, 10);
      if(end == argv[i] || *end || errno == ERANGE || frames < 1) return usage();
    } else if(option == "--dump-frame-state") {
      if(dump || ++i == argc || !argv[i][0]) return usage();
      dump = argv[i];
    } else if(option == "--load-state") {
      if(state_path || ++i == argc || !argv[i][0]) return usage();
      state_path = argv[i];
    } else if(option == "--wram") {
      std::uint32_t addr = 0;
      if(++i == argc || !number(argv[i], addr, true)
          || (addr >= 0x20000u && (addr < 0x7e0000u || addr > 0x7fffffu))) return usage();
      wram.push_back(addr);
    } else {
      const bool legacy_path = argc == 4 && i == 3 && std::string_view(argv[1]) == "--frames";
      if((option.starts_with("-") && !legacy_path) || i != argc - 1) return usage();
      rom = argv[i];
    }
  }
  if(!frames || !rom || (!wram.empty() && !dump)) return usage();
  if(dump) {
    std::error_code ec;
    if(std::filesystem::equivalent(rom, dump, ec)) return error("FrameState output must not alias the input ROM");
    if(state_path && std::filesystem::equivalent(state_path, dump, ec)) return error("FrameState output must not alias the input state");
  }

  if(const auto message = snes2dhd::load(rom); !message.empty()) return error(message);
  if(state_path) {
    std::vector<std::uint8_t> state;
    auto message = read_state_file(state_path, state);
    if(message.empty()) message = snes2dhd::load_state(state);
    if(!message.empty()) {
      snes2dhd::unload();
      return error(message);
    }
  }
  const snes2dhd::Frame* frame = nullptr;
  for(long n = 0; n < frames; n++) frame = &snes2dhd::run_frame();

  if(dump) {
    snes2dhd::FrameState state;
    auto message = snes2dhd::snapshot_frame_state(state, wram);
    if(message.empty()) message = snes2dhd::tools::write_frame_state_dump(dump, state);
    if(!message.empty()) {
      snes2dhd::unload();
      return error(message);
    }
  }

  nall::Hash::SHA256 sha256;
  sha256.input(std::span<const u8>((const u8*)frame->pixels.data(), frame->pixels.size() * sizeof(std::uint32_t)));
  auto digest = sha256.digest();
  std::printf("frame %ld %ux%u sha256=%s\n", frames, frame->width, frame->height, (const char*)digest);
  snes2dhd::unload();
  return 0;
}
