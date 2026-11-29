#include <core/core.hpp>

#include <nall/hash/sha256.hpp>
#include <nall/string.hpp>

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>

namespace {

auto usage() -> void {
  std::fputs("usage: snes2dhd-headless --frames N [--hd-scale N] [--hd-ss N] [--hd-persp N] [--hd-mosaic N] [--hd-bg-grad N] [--hd-wind-rad N] <rom>\n", stderr);
}

auto parse_frames(const char* s, long& out) -> bool {
  if(!s || !*s) return false;
  const char* end = s + std::strlen(s);
  auto [ptr, ec] = std::from_chars(s, end, out, 10);
  return ec == std::errc{} && ptr == end && out >= 1;
}

auto parse_u32(const char* s, std::uint32_t& out) -> bool {
  if(!s || !*s) return false;
  const char* end = s + std::strlen(s);
  auto [ptr, ec] = std::from_chars(s, end, out, 10);
  return ec == std::errc{} && ptr == end;
}

}  // namespace

auto main(int argc, char** argv) -> int {
  long frames = 0;
  snes2dhd::HdMode7Settings hd_settings{};
  const char* rom_path = nullptr;

  for(int i = 1; i < argc; i++) {
    const char* arg = argv[i];
    if(std::strcmp(arg, "--frames") == 0) {
      if(i + 1 >= argc || !parse_frames(argv[++i], frames)) {
        usage();
        return 2;
      }
    } else if(std::strcmp(arg, "--hd-scale") == 0) {
      if(i + 1 >= argc || !parse_u32(argv[++i], hd_settings.scale)) {
        usage();
        return 2;
      }
    } else if(std::strcmp(arg, "--hd-ss") == 0) {
      if(i + 1 >= argc || !parse_u32(argv[++i], hd_settings.supersample)) {
        usage();
        return 2;
      }
    } else if(std::strcmp(arg, "--hd-persp") == 0) {
      if(i + 1 >= argc || !parse_u32(argv[++i], hd_settings.perspective)) {
        usage();
        return 2;
      }
    } else if(std::strcmp(arg, "--hd-mosaic") == 0) {
      if(i + 1 >= argc || !parse_u32(argv[++i], hd_settings.mosaic)) {
        usage();
        return 2;
      }
    } else if(std::strcmp(arg, "--hd-bg-grad") == 0) {
      if(i + 1 >= argc || !parse_u32(argv[++i], hd_settings.bg_grad)) {
        usage();
        return 2;
      }
    } else if(std::strcmp(arg, "--hd-wind-rad") == 0) {
      if(i + 1 >= argc || !parse_u32(argv[++i], hd_settings.wind_rad)) {
        usage();
        return 2;
      }
    } else if(arg[0] == '-' || rom_path != nullptr) {
      usage();
      return 2;
    } else {
      rom_path = arg;
    }
  }

  if(frames < 1 || rom_path == nullptr) {
    usage();
    return 2;
  }

  snes2dhd::set_hd_mode7(hd_settings);
  if(auto error = snes2dhd::load(rom_path); !error.empty()) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }

  const snes2dhd::Frame* frame = nullptr;
  for(long n = 0; n < frames; n++) frame = &snes2dhd::run_frame();

  nall::Hash::SHA256 sha256;
  sha256.input(std::span<const u8>((const u8*)frame->pixels.data(), frame->pixels.size() * sizeof(std::uint32_t)));
  auto digest = sha256.digest();

  std::printf("frame %ld %ux%u sha256=%s\n", frames, frame->width, frame->height, (const char*)digest);
  snes2dhd::unload();
  return 0;
}
