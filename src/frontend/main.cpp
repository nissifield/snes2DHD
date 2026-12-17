#include <core/core.hpp>
#include <core/hd_frame.hpp>

#include <frontend/frame_pacer.hpp>
#include <frontend/gamepad_input.hpp>
#include <frontend/hd_preview.hpp>
#include <frontend/keyboard_input.hpp>
#include <frontend/render_toggle.hpp>
#include <frontend/pause_menu.hpp>
#include <profile/profile.hpp>
#include <scene/scene_builder.hpp>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

constexpr std::uintmax_t MaxStateFileBytes = 64ULL * 1024ULL * 1024ULL;

auto usage() -> void {
  std::fputs("usage: snes2dhd [--quit-after N] [--profile <path>] [--hd] [--fullscreen] [--resume] <rom>\n", stderr);
}

auto sdl_error(const char* call) -> void {
  std::fprintf(stderr, "%s: %s\n", call, SDL_GetError());
}

auto write_state_atomic(const std::string& path, std::span<const std::uint8_t> bytes) -> std::string {
  const std::filesystem::path tmp = path + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if(!out) return "cannot open temporary state file: " + tmp.string();
    if(!bytes.empty()) {
      out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    out.flush();
    if(!out) {
      std::error_code ec;
      std::filesystem::remove(tmp, ec);
      return "failed to write state file: " + tmp.string();
    }
  }
  std::error_code ec;
  std::filesystem::rename(tmp, path, ec);
  if(ec) {
    std::error_code rm_ec;
    std::filesystem::remove(tmp, rm_ec);
    return "failed to replace state file " + path + ": " + ec.message();
  }
  return {};
}

auto read_state_file(const std::string& path, std::vector<std::uint8_t>& out) -> std::string {
  std::error_code ec;
  const auto size = std::filesystem::file_size(path, ec);
  if(ec) return "cannot stat state file " + path + ": " + ec.message();
  if(size == 0 || size > MaxStateFileBytes) return "state file size out of bounds: " + path;

  std::ifstream in(path, std::ios::binary);
  if(!in) return "cannot open state file: " + path;
  out.resize(static_cast<std::size_t>(size));
  in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
  if(!in || static_cast<std::uintmax_t>(in.gcount()) != size) {
    out.clear();
    return "failed to read state file: " + path;
  }
  return {};
}

// Shared with the GTK launcher so direct launches and in-game changes agree.
auto preference_path(const char* name) -> std::filesystem::path {
  if(const auto* dir = std::getenv("XDG_CONFIG_HOME"); dir && *dir)
    return std::filesystem::path(dir) / "snes2dhd" / name;
  if(const auto* home = std::getenv("HOME"); home && *home)
    return std::filesystem::path(home) / ".config" / "snes2dhd" / name;
  return {};
}

auto open_first_gamepad() -> SDL_Gamepad* {
  int count = 0;
  SDL_JoystickID* ids = SDL_GetGamepads(&count);
  if(!ids) return nullptr;
  SDL_Gamepad* pad = nullptr;
  for(int i = 0; i < count && !pad; i++) pad = SDL_OpenGamepad(ids[i]);
  SDL_free(ids);
  return pad;
}

auto read_gamepad(SDL_Gamepad* pad) -> snes2dhd::detail::GamepadSnapshot {
  snes2dhd::detail::GamepadSnapshot snap{};
  if(!pad) return snap;
  snap.south = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH);
  snap.east = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST);
  snap.west = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_WEST);
  snap.north = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_NORTH);
  snap.dpad_up = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP);
  snap.dpad_down = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
  snap.dpad_left = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
  snap.dpad_right = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
  snap.left_shoulder = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
  snap.right_shoulder = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
  snap.start = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START);
  snap.back = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK);
  snap.left_x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
  snap.left_y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
  return snap;
}

}  // namespace

auto main(int argc, char** argv) -> int {
  long quit_after = 0;
  bool start_hd = false, start_fullscreen = false, resume = false;
  std::optional<std::string> profile_path;
  int arg = 1;
  while(arg < argc && argv[arg][0] == '-') {
    if(std::strcmp(argv[arg], "--hd") == 0) {
      start_hd = true;
      ++arg;
    } else if(std::strcmp(argv[arg], "--fullscreen") == 0) {
      start_fullscreen = true;
      ++arg;
    } else if(std::strcmp(argv[arg], "--resume") == 0) {
      resume = true;
      ++arg;
    } else if(std::strcmp(argv[arg], "--quit-after") == 0) {
      if(arg + 1 >= argc) {
        usage();
        return 2;
      }
      char* end = nullptr;
      quit_after = std::strtol(argv[arg + 1], &end, 10);
      if(end == argv[arg + 1] || *end || quit_after < 1) {
        usage();
        return 2;
      }
      arg += 2;
    } else if(std::strcmp(argv[arg], "--profile") == 0) {
      if(arg + 1 >= argc || argv[arg + 1][0] == '\0') {
        usage();
        return 2;
      }
      profile_path = argv[arg + 1];
      arg += 2;
    } else {
      usage();
      return 2;
    }
  }
  if(arg + 1 != argc) {
    usage();
    return 2;
  }

  snes2dhd::detail::RenderToggle render_toggle;
  if(profile_path.has_value()) {
    auto res = snes2dhd::profile::load_profile_file(*profile_path);
    for(const auto& warning : res.warnings) {
      std::fprintf(stderr, "profile warning: %s\n", warning.c_str());
    }
    if(res.profile.has_value()) {
      render_toggle.loaded_profile = std::move(res.profile);
    } else {
      std::fprintf(stderr, "profile load: %s\n", res.error.c_str());
    }
  }

  const std::string rom_path = argv[arg];
  const std::string state_path = rom_path + ".state";
  const std::string srm_path = rom_path + ".srm";

  if(auto error = snes2dhd::load(rom_path); !error.empty()) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }

  std::vector<std::uint32_t> selectors;
  if(render_toggle.loaded_profile) {
    if(!render_toggle.loaded_profile->matches_rom(snes2dhd::loaded_rom_sha256())) {
      std::fputs("profile does not match this ROM. Using stock 2D.\n", stderr);
      render_toggle.loaded_profile.reset();
    } else {
      for(const auto& scene : render_toggle.loaded_profile->scenes) {
        if(!scene.wram_match.empty()) {
          for(const auto& cond : scene.wram_match) selectors.push_back(cond.addr);
        } else if(scene.has_selector) {
          selectors.push_back(scene.wram_addr);
        }
      }
      std::sort(selectors.begin(), selectors.end());
      selectors.erase(std::unique(selectors.begin(), selectors.end()), selectors.end());
    }
  }

  if(snes2dhd::has_sram()) {
    std::error_code ec;
    if(std::filesystem::exists(srm_path, ec)) {
      if(auto error = snes2dhd::load_sram(srm_path); !error.empty()) {
        std::fprintf(stderr, "sram load: %s\n", error.c_str());
      }
    }
  }

  auto load_saved = [&]() -> std::string {
    std::vector<std::uint8_t> bytes;
    if(auto error = read_state_file(state_path, bytes); !error.empty()) return error;
    return snes2dhd::load_state(bytes);
  };
  if(resume) {
    if(auto error = load_saved(); !error.empty()) {
      std::fprintf(stderr, "Cannot resume: %s\n", error.c_str());
      snes2dhd::unload();
      return 1;
    }
  }

  SDL_SetAppMetadata("snes2DHD", nullptr, "io.github.nissifield.snes2DHD");
  if(!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
    sdl_error("SDL_Init");
    if(snes2dhd::has_sram()) {
      if(auto error = snes2dhd::save_sram(srm_path); !error.empty()) {
        std::fprintf(stderr, "sram save: %s\n", error.c_str());
      }
    }
    snes2dhd::unload();
    return 1;
  }

  SDL_Window* window = nullptr;
  SDL_Renderer* renderer = nullptr;
  std::optional<snes2dhd::renderer::GpuPresenter> gpu;
  using Menu = snes2dhd::detail::PauseMenu;
  Menu menu;
  SDL_Texture* menu_texture = nullptr;
  SDL_Texture* texture = nullptr;
  SDL_AudioStream* audio_stream = nullptr;
  SDL_Gamepad* gamepad = open_first_gamepad();
  bool audio_inited = false;
  std::uint32_t texture_width = 0, texture_height = 0;

  // One exit path, so every failure still tears down SDL, saves SRAM and unloads the core.
  auto finish = [&](int code) {
    if(snes2dhd::has_sram()) {
      if(auto error = snes2dhd::save_sram(srm_path); !error.empty()) {
        std::fprintf(stderr, "sram save: %s\n", error.c_str());
      }
    }
    if(gamepad) SDL_CloseGamepad(gamepad);
    if(audio_stream) SDL_DestroyAudioStream(audio_stream);
    if(audio_inited) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    if(texture) SDL_DestroyTexture(texture);
    if(menu_texture) SDL_DestroyTexture(menu_texture);
    if(renderer) SDL_DestroyRenderer(renderer);
    gpu.reset();
    if(window) SDL_DestroyWindow(window);
    snes2dhd::unload();
    SDL_Quit();
    return code;
  };

  auto start_stock_renderer = [&] {
    renderer = SDL_CreateRenderer(window, nullptr);
    if(!renderer) {
      sdl_error("SDL_CreateRenderer");
      return false;
    }
    // Pacing follows the audio queue and region frame interval.
    (void)SDL_SetRenderVSync(renderer, 0);
    return true;
  };

  SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE;
  if(render_toggle.loaded_profile && render_toggle.loaded_profile->game_id == "chrono-trigger-us")
    flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
  window = SDL_CreateWindow("snes2dhd [Stock 2D]", 896, 672, flags);
  if(!window) {
    sdl_error("SDL_CreateWindow");
    return finish(1);
  }

  if(render_toggle.loaded_profile) {
    gpu.emplace();
    if(!gpu->init(window)) {
      std::fprintf(stderr, "HD-2D unavailable. Using stock 2D. %s\n", gpu->last_error().c_str());
      gpu.reset();
    }
  }
  if(!gpu && !start_stock_renderer()) return finish(1);

  const auto filter_path = preference_path("anisotropy");
  const auto adaptive_path = preference_path("adaptive-resolution");
  auto save_preference = [&](const std::filesystem::path& path, std::uint8_t value) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if(ec || !write_state_atomic(path.string(), {&value, 1}).empty()) {
      std::fputs("Could not save graphics setting. Change applies this session only.\n", stderr);
      menu.message = "Setting not saved";
    } else {
      menu.message = nullptr;
    }
  };
  if(gpu) {
    menu.load_adaptive_resolution(std::ifstream(adaptive_path).get());
    gpu->set_adaptive_resolution(menu.adaptive_resolution);
    menu.max_anisotropy = gpu->max_anisotropy();
    menu.load_anisotropy(std::ifstream(filter_path).get());
    gpu->set_anisotropy(menu.anisotropy);
  }
  if(start_hd && gpu) snes2dhd::set_hd_frame_capture(render_toggle.toggle(), selectors);
  if(start_fullscreen && !SDL_SetWindowFullscreen(window, true)) sdl_error("SDL_SetWindowFullscreen");

  const char* last_title = nullptr;
  unsigned last_level = 0;
  auto update_title = [&](bool hd) {
    const char* title = !gpu ? "snes2dhd [Stock 2D]   Esc Menu"
        : hd && menu.max_anisotropy ? "snes2dhd [HD-2D]   F2 Stock 2D   F3 Anisotropy %s   Esc Menu"
        : hd ? "snes2dhd [HD-2D]   F2 Stock 2D   Esc Menu"
        : render_toggle.hd2d_enabled ? "snes2dhd [Stock 2D · HD-2D on standby]   F2 Disable HD-2D   Esc Menu"
        : "snes2dhd [Stock 2D]   F2 HD-2D   Esc Menu";
    if(last_title == title && last_level == menu.anisotropy) return;
    char text[128];
    SDL_snprintf(text, sizeof(text), title, menu.filter_label());
    if(!SDL_SetWindowTitle(window, text)) sdl_error("SDL_SetWindowTitle");
    last_level = menu.anisotropy;
    last_title = title;
  };

  auto draw_stock = [&](const snes2dhd::Frame& frame) {
    const auto view = snes2dhd::detail::stock_view(frame);
    const SDL_FRect source{float(view.x), float(view.y), float(view.width), float(view.height)};
    // The SNES can change resolution mid-game.
    if(!texture || frame.width != texture_width || frame.height != texture_height) {
      if(texture) SDL_DestroyTexture(texture);
      texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING,
                                  (int)frame.width, (int)frame.height);
      if(!texture || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST) ||
         !SDL_SetRenderLogicalPresentation(renderer, view.logical_width, view.logical_height,
                                           SDL_LOGICAL_PRESENTATION_LETTERBOX)) return false;
      texture_width = frame.width;
      texture_height = frame.height;
    }
    if(!SDL_UpdateTexture(texture, nullptr, frame.pixels.data(), (int)(frame.width * 4)) ||
       !SDL_RenderClear(renderer) || !SDL_RenderTexture(renderer, texture, &source, nullptr)) return false;
    if(menu.open) {
      if(!menu_texture) {
        menu_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                         Menu::Width, Menu::Height);
        if(!menu_texture || !SDL_SetTextureScaleMode(menu_texture, SDL_SCALEMODE_NEAREST) ||
           !SDL_SetTextureBlendMode(menu_texture, SDL_BLENDMODE_BLEND)) return false;
      }
      if(!SDL_UpdateTexture(menu_texture, nullptr, menu.pixels.data(), Menu::Width * 4) ||
         !SDL_RenderTexture(renderer, menu_texture, nullptr, nullptr)) return false;
    }
    return SDL_RenderPresent(renderer);
  };

  constexpr snes2dhd::renderer::Mat4 identity{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
  // Audio playback is best-effort so headless/offscreen runs without an audio device still succeed.
  if(SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    audio_inited = true;
    const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, snes2dhd::AudioSampleRate};
    audio_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
  }

  const snes2dhd::Region active_region = snes2dhd::region();
  const auto interval_ns = snes2dhd::detail::frame_interval_ns(active_region);
  bool audio_started = false;
  std::uint64_t next_deadline_ns = quit_after ? 0 : SDL_GetTicksNS() + interval_ns;
  auto pause_audio = [&] {
    if(audio_started && !SDL_PauseAudioStreamDevice(audio_stream)) sdl_error("SDL_PauseAudioStreamDevice");
    audio_started = false;
  };

  const snes2dhd::Frame* current = nullptr;
  float menu_aspect = snes2dhd::detail::DisplayAspect;
  bool suppress_menu_buttons = false;
  snes2dhd::detail::BackgroundAnimation background_animation;
  long frames = 0;
  for(;;) {
    SDL_Event event;
    bool quit = false;
    while(SDL_PollEvent(&event)) {
      if(event.type == SDL_EVENT_QUIT) {
        quit = true;
      } else if(menu.open && event.type == SDL_EVENT_MOUSE_MOTION) {
        int w, h;
        if(SDL_GetWindowSize(window, &w, &h))
          menu.point(event.motion.x, event.motion.y, w, h, menu_aspect, gpu.has_value());
      } else if((menu.open && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) ||
                (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) ||
                (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && gamepad &&
                 event.gbutton.which == SDL_GetGamepadID(gamepad) && SDL_GetKeyboardFocus() == window)) {
        SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
        if(event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
          int w, h;
          if(!SDL_GetWindowSize(window, &w, &h) ||
             !menu.point(event.button.x, event.button.y, w, h, menu_aspect, gpu.has_value())) continue;
          key = SDL_SCANCODE_RETURN;
        } else if(event.type == SDL_EVENT_KEY_DOWN) key = event.key.scancode;
        else if(event.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) key = SDL_SCANCODE_ESCAPE;
        else if(menu.open) {
          switch(event.gbutton.button) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: key = SDL_SCANCODE_UP; break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: key = SDL_SCANCODE_DOWN; break;
            case SDL_GAMEPAD_BUTTON_SOUTH: key = SDL_SCANCODE_RETURN; break;
            case SDL_GAMEPAD_BUTTON_EAST: key = SDL_SCANCODE_ESCAPE; break;
          }
        }
        if(menu.open) suppress_menu_buttons = true;
        auto action = menu.input(key, gpu.has_value());
        if(key == SDL_SCANCODE_F2 && gpu) action = Menu::Display;
        if(key == SDL_SCANCODE_F3 && render_toggle.hd2d_enabled) action = Menu::Anisotropy;
        if(key == SDL_SCANCODE_F11) action = Menu::Fullscreen;
        if(key == SDL_SCANCODE_F5) action = Menu::Save;
        if(key == SDL_SCANCODE_F9) action = Menu::Load;
        if(action == Menu::Quit) quit = true;
        if(action == Menu::Resume) menu.toggle();
        if(action == Menu::Display && gpu) {
          snes2dhd::set_hd_frame_capture(render_toggle.toggle(), selectors);
          if(menu.open) menu.toggle();
        }
        if(action == Menu::Anisotropy && gpu && menu.max_anisotropy) {
          menu.cycle_anisotropy();
          gpu->set_anisotropy(menu.anisotropy);
          save_preference(filter_path, '0' + menu.anisotropy);
        }
        if(action == Menu::Adaptive && gpu) {
          menu.adaptive_resolution = !menu.adaptive_resolution;
          gpu->set_adaptive_resolution(menu.adaptive_resolution);
          save_preference(adaptive_path, menu.adaptive_resolution ? '1' : '0');
        }
        if(action == Menu::Fullscreen) {
          const bool fullscreen = SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN;
          if(!SDL_SetWindowFullscreen(window, !fullscreen)) sdl_error("SDL_SetWindowFullscreen");
        }
        if(action == Menu::Save || action == Menu::Load) {
          std::string error;
          if(action == Menu::Save) {
            const auto state = snes2dhd::save_state();
            error = state.empty() ? "Core returned empty state" : write_state_atomic(state_path, state);
            if(error.empty()) menu.message = "State saved";
          } else {
            error = load_saved();
            if(error.empty()) {
              background_animation = {};
              if(audio_stream) {
                pause_audio();
                SDL_ClearAudioStream(audio_stream);
              }
              if(menu.open) menu.toggle();
            }
          }
          if(!error.empty()) {
            std::fprintf(stderr, "%s\n", error.c_str());
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Save state", error.c_str(), window);
          }
        }
      } else if(event.type == SDL_EVENT_GAMEPAD_ADDED && !gamepad) {
        gamepad = SDL_OpenGamepad(event.gdevice.which);
      } else if(event.type == SDL_EVENT_GAMEPAD_REMOVED && gamepad &&
                event.gdevice.which == SDL_GetGamepadID(gamepad)) {
        SDL_CloseGamepad(gamepad);
        gamepad = open_first_gamepad();
      }
    }
    if(quit) break;

    // Polling SDL_PollEvent above refreshed keyboard and gamepad state. Only a
    // focused window drives the core, so held inputs cannot survive a focus change.
    const bool* keys = SDL_GetKeyboardState(nullptr);
    const bool focused = SDL_GetKeyboardFocus() == window;
    const auto pressed = keys ? std::span<const bool>(keys, SDL_SCANCODE_COUNT)
                              : std::span<const bool>();
    const auto pad_snapshot = read_gamepad(gamepad);
    auto buttons = snes2dhd::detail::keyboard_buttons(pressed, focused) |
                   snes2dhd::detail::gamepad_buttons(pad_snapshot, focused);
    if(suppress_menu_buttons) {
      constexpr auto mask = snes2dhd::ButtonStart | snes2dhd::ButtonA | snes2dhd::ButtonB;
      if(!(buttons & mask)) suppress_menu_buttons = false;
      buttons &= ~mask;
    }
    snes2dhd::set_buttons(menu.open ? 0 : buttons);

    if(!menu.open || !current) current = &snes2dhd::run_frame();
    const auto& frame = *current;
    if(menu.open && !menu.draw(gpu.has_value(), render_toggle.hd2d_enabled,
                               SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)) {
      sdl_error("pause menu");
      menu.toggle();
    }

    bool skip_present = false;
    if(menu.open) pause_audio();
    if(audio_stream && !menu.open) {
      const auto samples = snes2dhd::audio_samples();
      const int max_queued = snes2dhd::AudioSampleRate * 2 * (int)sizeof(std::int16_t) / 4;
      if(!samples.empty() && SDL_GetAudioStreamQueued(audio_stream) < max_queued) {
        if(!SDL_PutAudioStreamData(audio_stream, samples.data(), (int)(samples.size() * sizeof(std::int16_t)))) {
          sdl_error("SDL_PutAudioStreamData");
          return finish(1);
        }
        const int queued = SDL_GetAudioStreamQueued(audio_stream);
        if(snes2dhd::detail::audio_low(active_region, queued, snes2dhd::AudioSampleRate)) {
          // Keep emulation, audio and animation running even when presentation falls behind.
          skip_present = audio_started && !quit_after;
        } else if(!audio_started) {
          audio_started = SDL_ResumeAudioStreamDevice(audio_stream);
          if(!audio_started) {
            sdl_error("SDL_ResumeAudioStreamDevice");
            SDL_DestroyAudioStream(audio_stream);
            audio_stream = nullptr;
          }
        }
      }
    }

    bool hd = false;
    if(gpu && frame.width && frame.height) {
      const auto view = snes2dhd::detail::stock_view(frame);
      const auto stock_quad = view.quad(frame);
      constexpr float hd_aspect = snes2dhd::detail::DisplayAspect;
      snes2dhd::detail::HdPreview preview;
      if(render_toggle.hd2d_enabled && snes2dhd::last_hd_frame().valid) {
        const auto scene = snes2dhd::scene::build_scene(
            snes2dhd::last_frame_state(), render_toggle.active_profile());
        preview = snes2dhd::detail::make_hd_preview(snes2dhd::last_hd_frame(), scene, hd_aspect, &frame);
        background_animation.apply(preview, snes2dhd::last_hd_frame(), scene, snes2dhd::last_frame_state().frame_index);
      }
      const snes2dhd::renderer::PreviewTexture stock{
          frame.pixels, static_cast<int>(frame.width), static_cast<int>(frame.height)};
      hd = !preview.draws.empty();
      static const bool diag_enabled = std::getenv("SNES2DHD_DIAG") != nullptr;
      if(diag_enabled && render_toggle.hd2d_enabled) {
        static std::string last_diag;
        const auto& hf = snes2dhd::last_hd_frame();
        const auto& fs = snes2dhd::last_frame_state();
        int w47e = -1, w6c4 = -1;
        for(const auto& m : fs.mem_writes) {
          if(m.space == snes2dhd::MemorySpace::Wram && m.addr == 1150) w47e = m.value;
          if(m.space == snes2dhd::MemorySpace::Wram && m.addr == 1732) w6c4 = m.value;
        }
        char buf[192];
        std::snprintf(buf, sizeof(buf), "hd=%d valid=%d 0x47E=%d 0x6C4=0x%x cm=%d m7=%d",
            (int)hd, (int)hf.valid, w47e, w6c4 < 0 ? 0 : w6c4, (int)hf.color_math_used, (int)hf.mode7);
        if(last_diag != buf) {
          last_diag = buf;
          std::fprintf(stderr, "[DIAG] %s\n", buf);
          std::fflush(stderr);
        }
      }
      if(!hd) {
        preview.textures.push_back(stock);
        preview.draws.push_back(stock_quad);
        preview.view_proj = identity;
      }
      if(menu.open) {
        snes2dhd::renderer::PreviewDraw overlay{{
            snes2dhd::renderer::Vertex{-1, -1, 0, 0, 1}, {1, -1, 0, 1, 1},
            {1, 1, 0, 1, 0}, {-1, 1, 0, 0, 0}}};
        overlay.texture = preview.textures.size();
        overlay.overlay = true;
        preview.textures.push_back({menu.pixels, Menu::Width, Menu::Height});
        preview.draws.push_back(std::move(overlay));
      }
      const bool presented = skip_present || gpu->present(preview.textures, preview.draws, preview.view_proj,
                                                          preview.lighting, hd, hd ? hd_aspect : view.aspect());
      if(!presented) {
        std::fprintf(stderr, "GPU presentation failed. Using stock 2D. %s\n", gpu->last_error().c_str());
        gpu.reset();
        snes2dhd::set_hd_frame_capture(false);
        if(!start_stock_renderer()) return finish(1);
        hd = false;
      }
    }
    if(!gpu && !skip_present && !draw_stock(frame)) {
      sdl_error("stock presentation");
      return finish(1);
    }
    menu_aspect = hd ? snes2dhd::detail::DisplayAspect : snes2dhd::detail::stock_view(frame).aspect();
    update_title(hd);

    if(menu.open) {
      SDL_WaitEventTimeout(nullptr, 100);
      next_deadline_ns = SDL_GetTicksNS() + interval_ns;
      continue;
    }
    if(quit_after) {
      if(++frames >= quit_after) break;
    } else {
      if(skip_present) next_deadline_ns = 0;
      const std::uint64_t now_ns = SDL_GetTicksNS();
      const std::optional<int> queued = audio_stream
          ? std::optional<int>(SDL_GetAudioStreamQueued(audio_stream))
          : std::nullopt;
      const std::uint64_t wait_ns = snes2dhd::detail::compute_wait_ns(
          active_region, now_ns, next_deadline_ns, queued, snes2dhd::AudioSampleRate);
      if(wait_ns > 0) SDL_DelayNS(wait_ns);
      const std::uint64_t after_ns = wait_ns > 0 ? SDL_GetTicksNS() : now_ns;
      // An audio wait moves the schedule forward. Do not immediately catch back up.
      if(wait_ns > 0) next_deadline_ns = now_ns + wait_ns;
      next_deadline_ns = snes2dhd::detail::advance_deadline_ns(active_region, after_ns, next_deadline_ns);
    }
  }

  return finish(0);
}
