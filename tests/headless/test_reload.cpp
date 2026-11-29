// In-process load/run/unload regression for the headless lifecycle.
//
// ares registers one Thread::EntryPoint per Thread::create(). A second power
// pass registers another entry for the same handle; after a run that entry is
// never consumed and survives unload. Step the real scheduler and require the
// entry list to be empty once every live thread has been entered.

#include <core/core.hpp>

#include <sfc/sfc.hpp>

#include <nall/hash/sha256.hpp>

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

using ares::SuperFamicom::Thread;

auto entry_count() -> std::size_t {
  return Thread::EntryPoints().size();
}

auto hash_frame(const snes2dhd::Frame& frame) -> std::string {
  nall::Hash::SHA256 sha256;
  sha256.input(std::span<const u8>((const u8*)frame.pixels.data(), frame.pixels.size() * sizeof(std::uint32_t)));
  return (const char*)sha256.digest();
}

auto fail(const std::string& rom, int round, const char* phase, std::size_t entries, std::size_t threads) -> int {
  std::fprintf(stderr, "reload %d %s: %s has %zu entries, %zu live threads\n",
               round, rom.c_str(), phase, entries, threads);
  return 1;
}

auto exercise(const std::string& rom, int round, int frames) -> int {
  if(auto error = snes2dhd::load(rom); !error.empty()) {
    std::fprintf(stderr, "reload %d %s: load failed: %s\n", round, rom.c_str(), error.c_str());
    return 1;
  }

  auto threads = ares::SuperFamicom::scheduler.threads();
  auto loaded = entry_count();
  if(loaded != threads) return fail(rom, round, "load", loaded, threads);

  std::string digest;
  for(int frame = 0; frame < frames; frame++) digest = hash_frame(snes2dhd::run_frame());

  auto ran = entry_count();
  if(ran != 0) return fail(rom, round, "run", ran, threads);

  snes2dhd::unload();
  auto unloaded = entry_count();
  if(unloaded != 0) return fail(rom, round, "unload", unloaded, threads);

  std::printf("reload %d loaded=%zu ran=%zu unloaded=%zu sha256=%s\n",
              round, loaded, ran, unloaded, digest.c_str());
  return 0;
}

struct CliResult {
  int code = -1;
  std::string out;
};

auto run_cli(const std::filesystem::path& bin, const std::vector<std::string>& args) -> CliResult {
  int pipefd[2] = {-1, -1};
  if(::pipe(pipefd) != 0) return {};

  std::fflush(nullptr);
  const pid_t pid = ::fork();
  if(pid < 0) {
    ::close(pipefd[0]);
    ::close(pipefd[1]);
    return {};
  }

  if(pid == 0) {
    ::close(pipefd[0]);
    const int devnull = ::open("/dev/null", O_WRONLY);
    if(devnull < 0 || ::dup2(pipefd[1], STDOUT_FILENO) < 0 || ::dup2(devnull, STDERR_FILENO) < 0) {
      if(devnull >= 0) ::close(devnull);
      ::close(pipefd[1]);
      ::_exit(127);
    }
    if(devnull != STDERR_FILENO) ::close(devnull);
    if(pipefd[1] != STDOUT_FILENO) ::close(pipefd[1]);

    std::string prog = bin.string();
    std::vector<std::string> storage;
    storage.reserve(args.size() + 1);
    storage.push_back(prog);
    for(const auto& a : args) storage.push_back(a);

    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for(auto& s : storage) argv.push_back(s.data());
    argv.push_back(nullptr);

    ::execv(prog.c_str(), argv.data());
    ::_exit(127);
  }

  ::close(pipefd[1]);
  std::string out;
  char buf[256];
  for(;;) {
    const ssize_t n = ::read(pipefd[0], buf, sizeof(buf));
    if(n > 0) out.append(buf, static_cast<std::size_t>(n));
    else if(n == 0 || errno != EINTR) break;
  }
  ::close(pipefd[0]);

  int status = 0;
  while(::waitpid(pid, &status, 0) < 0) {
    if(errno != EINTR) return {};
  }
  return WIFEXITED(status) ? CliResult{WEXITSTATUS(status), out} : CliResult{};
}

auto exercise_hd_settings(const char* argv0, const std::string& rom) -> int {
  using snes2dhd::HdMode7Settings;
  const HdMode7Settings defaults{0, 1, 1, 1};
  if(snes2dhd::get_hd_mode7() != defaults) {
    std::fputs("hd_mode7: unexpected initial defaults\n", stderr);
    return 1;
  }

  struct Case {
    HdMode7Settings in;
    HdMode7Settings expected;
  };
  static constexpr Case cases[] = {
    {{0, 0, 0, 0}, {0, 1, 0, 0}},
    {{0, 15, 9, 5}, {0, 10, 6, 2}},
    {{12, 1, 6, 2}, {10, 1, 6, 2}},
    {{2, 8, 1, 1}, {2, 8, 1, 1}},
    {{2, 9, 1, 1}, {2, 8, 1, 1}},
    {{3, 6, 1, 1}, {3, 5, 1, 1}},
    {{4, 4, 1, 1}, {4, 4, 1, 1}},
    {{4, 5, 1, 1}, {4, 4, 1, 1}},
    {{99, 99, 99, 99}, {10, 1, 6, 2}},
    {{0, 1, 1, 1, 99, 99}, {0, 1, 1, 1, 8, 8}},
    {{2, 1, 1, 1, 4, 3}, {2, 1, 1, 1, 4, 3}},
    {{0, 1, 1, 1, 0, 0, 99, 10000, true, {17, 999, 3000, 16}, 99, 99, 99, 0, 99, 999, true},
     {0, 1, 1, 1, 0, 0, 2, 9999, true, {0, 0, 0, 16}, 3, 2, 2, 1, 3, 255, true}},
    {{0, 1, 1, 1, 0, 0, 1, 1609, false, {0, 16, 1000, 2999}, 1, 0, 1, 99, 1, 64},
     {0, 1, 1, 1, 0, 0, 1, 1609, false, {0, 16, 1000, 2999}, 1, 0, 1, 10, 1, 64}},
  };
  for(const auto& c : cases) {
    snes2dhd::set_hd_mode7(c.in);
    if(snes2dhd::get_hd_mode7() != c.expected) {
      std::fputs("hd_mode7: normalization mismatch\n", stderr);
      return 1;
    }
  }

  snes2dhd::set_hd_mode7({2, 2, 3, 2});
  if(auto err = snes2dhd::load(rom); !err.empty() || snes2dhd::get_hd_mode7() != HdMode7Settings{2, 2, 3, 2}) {
    std::fputs("hd_mode7: pre-load settings not preserved\n", stderr);
    return 1;
  }
  const snes2dhd::Frame hd_frame = snes2dhd::run_frame();
  const std::string hd_digest = hash_frame(hd_frame);
  if(hd_frame.width != 512u || hd_frame.height != 448u || hd_frame.pixels.size() != 512u * 448u ||
     hd_frame.pixels[0] != 0xFFFF0000u || hd_digest.empty()) {
    std::fputs("hd_mode7: scale 2 frame mismatch\n", stderr);
    return 1;
  }

  snes2dhd::set_hd_mode7({2, 1, 1, 1, 0, 0});
  const snes2dhd::Frame m0_fast = snes2dhd::run_frame();
  snes2dhd::set_hd_mode7({2, 1, 1, 1, 2, 2});
  const snes2dhd::Frame m0_defer = snes2dhd::run_frame();
  if(m0_fast.width != 512u || m0_fast.height != 448u || m0_defer.width != 512u || m0_defer.height != 448u ||
     m0_defer.pixels != m0_fast.pixels || m0_defer.pixels[0] != 0xFFFF0000u) {
    std::fputs("hd_mode7: mode 0 deferred HD parity mismatch\n", stderr);
    return 1;
  }

  snes2dhd::set_hd_mode7({0, 1, 1, 1});
  if(snes2dhd::get_hd_mode7() != defaults) {
    std::fputs("hd_mode7: in-session stock toggle failed\n", stderr);
    return 1;
  }
  const snes2dhd::Frame toggled_frame = snes2dhd::run_frame();
  const std::string toggled_digest = hash_frame(toggled_frame);
  if(toggled_frame.width != 564u || toggled_frame.height != 242u || toggled_frame.pixels.size() != 564u * 242u) {
    std::fputs("hd_mode7: in-session stock frame dimensions mismatch\n", stderr);
    return 1;
  }
  if(entry_count() != 0) {
    std::fputs("hd_mode7: thread entry points leaked after run\n", stderr);
    return 1;
  }

  HdMode7Settings ws_settings{2, 1, 1, 1, 0, 0, 2, 64};
  for(const auto mode : {2u, 1u}) {
    ws_settings.ws_mode = mode;
    snes2dhd::set_hd_mode7(ws_settings);
    const auto& frame = snes2dhd::run_frame();
    const std::uint32_t wing = mode == 2u ? 0xFFFF0000u : 0xFF000000u;
    const auto row = frame.pixels.size() / 2;
    if(frame.width != 768u || frame.height != 448u || frame.pixels.size() != 768u * 448u ||
       frame.pixels[row] != wing || frame.pixels[row + 127] != wing ||
       frame.pixels[row + 128] != 0xFFFF0000u || frame.pixels[row + 639] != 0xFFFF0000u ||
       frame.pixels[row + 640] != wing || frame.pixels[row + 767] != wing) {
      std::fprintf(stderr, "hd_mode7: ws_mode %u frame mismatch\n", mode);
      return 1;
    }
  }
  if(snes2dhd::get_hd_mode7() != ws_settings) {
    std::fputs("hd_mode7: in-session update failed\n", stderr);
    return 1;
  }
  snes2dhd::unload();
  if(entry_count() != 0 || snes2dhd::get_hd_mode7() != defaults) {
    std::fputs("hd_mode7: unload did not reset state\n", stderr);
    return 1;
  }

  if(auto err = snes2dhd::load(rom); !err.empty() || snes2dhd::get_hd_mode7() != defaults) {
    std::fputs("hd_mode7: reload defaults mismatch\n", stderr);
    return 1;
  }
  const snes2dhd::Frame stock_frame = snes2dhd::run_frame();
  const std::string stock_digest = hash_frame(stock_frame);
  if(entry_count() != 0) {
    std::fputs("hd_mode7: stock run leaked thread entry points\n", stderr);
    return 1;
  }
  snes2dhd::unload();
  if(entry_count() != 0) {
    std::fputs("hd_mode7: stock unload leaked thread entry points\n", stderr);
    return 1;
  }
  // Stock ares 564x242 includes 26px left / 9px top overscan border.
  if(stock_frame.width != 564u || stock_frame.height != 242u || stock_frame.pixels.size() != 564u * 242u ||
     stock_digest.empty() || toggled_digest != stock_digest || hd_frame.pixels[0] != stock_frame.pixels[9u * 564u + 26u]) {
    std::fputs("hd_mode7: stock frame comparison failed\n", stderr);
    return 1;
  }

  snes2dhd::set_hd_mode7({2, 1, 1, 1});
  if(snes2dhd::load("").empty() || snes2dhd::get_hd_mode7() != defaults) {
    std::fputs("hd_mode7: failed load did not reset settings\n", stderr);
    return 1;
  }

  const auto bin = std::filesystem::absolute(argv0).parent_path() / "snes2dhd-headless";
  const auto stock_cli = run_cli(bin, {"--frames", "1", rom});
  const std::vector<std::string> hd_args = {"--frames", "1", "--hd-scale", "2", "--hd-ss", "2", "--hd-persp", "1", "--hd-mosaic", "1", rom};
  const auto hd_cli = run_cli(bin, hd_args);
  const auto hd_cli_repeat = run_cli(bin, hd_args);
  const std::vector<std::string> gw_args = {"--frames", "1", "--hd-scale", "2", "--hd-bg-grad", "2", "--hd-wind-rad", "2", rom};
  const auto gw_cli = run_cli(bin, gw_args);
  const auto gw_cli_repeat = run_cli(bin, gw_args);
  if(stock_cli.code != 0 || !stock_cli.out.starts_with("frame 1 564x242 sha256=") ||
     hd_cli.code != 0 || !hd_cli.out.starts_with("frame 1 512x448 sha256=") ||
     hd_cli_repeat.code != 0 || hd_cli.out != hd_cli_repeat.out ||
     gw_cli.code != 0 || !gw_cli.out.starts_with("frame 1 512x448 sha256=") ||
     gw_cli_repeat.code != 0 || gw_cli.out != gw_cli_repeat.out) {
    std::fputs("hd_mode7: headless CLI valid run mismatch\n", stderr);
    return 1;
  }

  const std::vector<std::string> ws_args = {"--frames", "1", "--hd-scale", "2", "--hd-ws-mode", "2", "--hd-ws", "64", rom};
  const auto ws_cli = run_cli(bin, ws_args);
  const auto ws_repeat = run_cli(bin, ws_args);
  const auto varied_ws = run_cli(bin, {"--frames", "1", "--hd-scale", "2", "--hd-ws-mode", "2", "--hd-ws", "64",
      "--hd-ws-aspect", "1", "--hd-ws-bg1", "15", "--hd-ws-bg2", "13", "--hd-ws-bg3", "16", "--hd-ws-bg4", "1000",
      "--hd-ws-obj", "3", "--hd-ws-bg-col", "2", "--hd-ws-marker", "1", "--hd-ws-marker-alpha", "5",
      "--hd-igwin", "1", "--hd-igwinx", "64", "--hd-strwin", "1", rom});
  if(ws_cli.code != 0 || !ws_cli.out.starts_with("frame 1 768x448 sha256=") ||
     ws_repeat.code != 0 || ws_cli.out != ws_repeat.out || varied_ws.code != 0) {
    std::fputs("hd_mode7: widescreen CLI run mismatch\n", stderr);
    return 1;
  }

  const std::vector<std::string> bad_cases[] = {
    {"--frames", "1", "--hd-scale", "abc", rom},
    {"--frames", "1", "--hd-ss", "2x", rom},
    {"--frames", "1", "--hd-scale", "-1", rom},
    {"--frames", "1", "--hd-mosaic", "-1", rom},
    {"--frames", "1", "--hd-scale", "4294967296", rom},
    {"--frames", "1", "--hd-scale"},
    {"--frames", "1", "--hd-bg-grad", "abc", rom},
    {"--frames", "1", "--hd-wind-rad", "-1", rom},
    {"--frames", "1", "--hd-bg-grad"},
    {"--frames", "1", "--hd-wind-rad"},
    {"--frames", "1", "--hd-ws-mode", "-1", rom},
    {"--frames", "1", "--hd-ws", "abc", rom},
    {"--frames", "1", "--hd-ws-aspect", "2", rom},
    {"--frames", "1", "--hd-ws-bg1", "-1", rom},
    {"--frames", "1", "--hd-strwin", "true", rom},
    {"--frames", "1", "--hd-ws"},
    {"--frames", "1", "--hd-bad", "1", rom},
  };
  for(const auto& args : bad_cases) {
    if(run_cli(bin, args).code != 2) {
      std::fputs("hd_mode7: headless CLI did not reject invalid args with exit 2\n", stderr);
      return 1;
    }
  }
  return 0;
}

}  // namespace

auto main(int argc, char** argv) -> int {
  if(argc != 3) {
    std::fputs("usage: test_reload <rom> <rom>\n", stderr);
    return 2;
  }

  if(auto status = exercise_hd_settings(argv[0], argv[1])) return status;

  static constexpr int Frames = 60;
  static constexpr int Rounds = 3;
  for(int round = 0; round < Rounds; round++) {
    if(auto status = exercise(argv[1], round * 2 + 0, Frames)) return status;
    if(auto status = exercise(argv[2], round * 2 + 1, Frames)) return status;
  }
  return 0;
}
