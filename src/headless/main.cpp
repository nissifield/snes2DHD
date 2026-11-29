#include <core/core.hpp>

#include <nall/hash/sha256.hpp>
#include <nall/string.hpp>

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <span>

namespace {

auto usage() -> void {
  std::fputs("usage: snes2dhd-headless --frames N [--hd-scale N] [--hd-ss N] [--hd-persp N] [--hd-mosaic N]\n"
             "  [--hd-bg-grad N] [--hd-wind-rad N] [--hd-ws-mode N] [--hd-ws N] [--hd-ws-aspect 0|1]\n"
             "  [--hd-ws-bg1 N] [--hd-ws-bg2 N] [--hd-ws-bg3 N] [--hd-ws-bg4 N] [--hd-ws-obj N]\n"
             "  [--hd-ws-bg-col N] [--hd-ws-marker N] [--hd-ws-marker-alpha N]\n"
             "  [--hd-igwin N] [--hd-igwinx N] [--hd-strwin 0|1] <rom>\n", stderr);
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

auto parse_bool01(const char* s, bool& out) -> bool {
  if((s[0] != '0' && s[0] != '1') || s[1] != '\0') return false;
  out = s[0] == '1';
  return true;
}

}  // namespace

auto main(int argc, char** argv) -> int {
  long frames = 0;
  snes2dhd::HdMode7Settings hd_settings{};
  const char* rom_path = nullptr;
  const struct { const char* name; std::uint32_t* value; } ws_options[] = {
    {"--hd-ws-mode", &hd_settings.ws_mode}, {"--hd-ws", &hd_settings.widescreen},
    {"--hd-ws-bg1", &hd_settings.ws_bg[0]}, {"--hd-ws-bg2", &hd_settings.ws_bg[1]},
    {"--hd-ws-bg3", &hd_settings.ws_bg[2]}, {"--hd-ws-bg4", &hd_settings.ws_bg[3]},
    {"--hd-ws-obj", &hd_settings.ws_obj}, {"--hd-ws-bg-col", &hd_settings.ws_bg_col},
    {"--hd-ws-marker", &hd_settings.ws_marker}, {"--hd-ws-marker-alpha", &hd_settings.ws_marker_alpha},
    {"--hd-igwin", &hd_settings.igwin}, {"--hd-igwinx", &hd_settings.igwinx},
  };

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
    } else if(std::strcmp(arg, "--hd-ws-aspect") == 0 || std::strcmp(arg, "--hd-strwin") == 0) {
      auto& value = std::strcmp(arg, "--hd-ws-aspect") == 0 ? hd_settings.ws_aspect : hd_settings.strwin;
      if(i + 1 >= argc || !parse_bool01(argv[++i], value)) {
        usage();
        return 2;
      }
    } else if(arg[0] == '-') {
      const auto* end = std::end(ws_options);
      const auto* option = std::find_if(std::begin(ws_options), end,
                                        [&](const auto& op) { return std::strcmp(arg, op.name) == 0; });
      if(option == end || i + 1 >= argc || !parse_u32(argv[++i], *option->value)) {
        usage();
        return 2;
      }
    } else if(rom_path != nullptr) {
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
