// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace snes2dhd::detail {

struct PauseMenu {
  enum Action { Resume, Save, Load, Display, Anisotropy, Adaptive, Fullscreen, Quit, Count, None };
  static constexpr int Width = 320, Height = 240;
  static constexpr int RowHeight = 17;
  bool open = false;
  bool adaptive_resolution = true;
  unsigned anisotropy = 0;
  unsigned max_anisotropy = 0;
  int selected = Resume;
  bool confirming = false;
  const char* message = nullptr;
  std::vector<std::uint32_t> pixels;

  void load_adaptive_resolution(int saved) {
    adaptive_resolution = saved != '0';
  }

  void load_anisotropy(int saved) {
    // The old boolean '1' and missing preferences start at the new default.
    unsigned level = saved == '2' || saved == '4' || saved == '8' ? saved - '0' : 0;
    anisotropy = std::min(level, max_anisotropy);
  }

  void cycle_anisotropy() {
    anisotropy = anisotropy >= max_anisotropy ? 0 : anisotropy ? 2 * anisotropy : 2;
  }

  const char* filter_label() const {
    return anisotropy == 8 ? "8x" : anisotropy == 4 ? "4x" : anisotropy == 2 ? "2x" : "Off";
  }

  void toggle() {
    open = !open;
    selected = Resume;
    confirming = false;
    message = nullptr;
  }

  bool disabled(int item, bool available) const {
    return (!available && (item == Display || item == Adaptive || item == Anisotropy))
        || (item == Anisotropy && !max_anisotropy);
  }

  bool point(float x, float y, int width, int height, float aspect, bool available) {
    const float w = std::min(width * 1.0f, height * aspect);
    const float h = w / aspect;
    if(w <= 0 || h <= 0) return false;
    x = (x - (width - w) / 2) * Width / w;
    y = (y - (height - h) / 2) * Height / h - 54;
    if(x < 56 || x >= 264 || y < 0 || y >= Count * RowHeight) return false;
    const int item = static_cast<int>(y) / RowHeight;
    if(disabled(item, available)) return false;
    if(selected != item) {
      selected = item;
      confirming = false;
      message = nullptr;
    }
    return true;
  }

  Action input(SDL_Scancode key, bool available) {
    if(key == SDL_SCANCODE_ESCAPE) {
      if(confirming) confirming = false;
      else toggle();
      return None;
    }
    if(!open) return None;
    if(key == SDL_SCANCODE_UP || key == SDL_SCANCODE_DOWN) {
      const int step = key == SDL_SCANCODE_UP ? -1 : 1;
      do selected = (selected + step + Count) % Count;
      while(disabled(selected, available));
      confirming = false;
      message = nullptr;
    }
    if(key != SDL_SCANCODE_RETURN && key != SDL_SCANCODE_SPACE) return None;
    if(disabled(selected, available)) return None;
    if((selected == Quit || selected == Load) && !confirming) {
      confirming = true;
      message = nullptr;
      return None;
    }
    confirming = false;
    return static_cast<Action>(selected);
  }

  // The same straight-alpha pixel surface works with the Vulkan and SDL presenters.
  bool draw(bool available, bool enabled, bool fullscreen) {
    pixels.resize(Width * Height);
    auto* surface = SDL_CreateSurfaceFrom(Width, Height, SDL_PIXELFORMAT_ARGB8888, pixels.data(), Width * 4);
    if(!surface) return false;
    auto* r = SDL_CreateSoftwareRenderer(surface);
    if(!r) {
      SDL_DestroySurface(surface);
      return false;
    }
    auto color = [&](unsigned rgb) {
      SDL_SetRenderDrawColor(r, rgb >> 16, (rgb >> 8) & 255, rgb & 255, 255);
    };
    auto box = [&](float x, float y, float w, float h, unsigned rgb) {
      color(rgb);
      const SDL_FRect rect{x, y, w, h};
      SDL_RenderFillRect(r, &rect);
    };
    auto label = [&](float x, float y, const char* text, unsigned rgb) {
      color(rgb);
      SDL_RenderDebugText(r, x, y, text);
    };
    constexpr unsigned ink = 0x101c2c, mint = 0x7ce0c3, ivory = 0xf4f1e7, amber = 0xffc078;
    SDL_SetRenderDrawColor(r, 5, 11, 22, 152);
    SDL_RenderClear(r);
    box(48, 22, 224, 196, ink);
    box(48, 22, 224, 2, mint);
    label(62, 35, "snes2DHD", mint);
    label(210, 35, "PAUSED", amber);
    const std::array<const char*, Count> names{
        "Resume", "Save state", "Load state", "Graphics", "Anisotropy", "Adaptive resolution", "Fullscreen", "Close game"};
    for(int i = 0; i < Count; ++i) {
      const float y = 54 + RowHeight * i;
      const bool active = i == selected;
      if(active) box(56, y, 208, RowHeight - 1, mint);
      const auto fg = active ? ink : disabled(i, available) ? 0x8195a5u : ivory;
      label(64, y + 5, names[i], fg);
      const char* value = i == Display ? (!available ? "Stock" : enabled ? "HD-2D" : "2D")
          : i == Anisotropy ? (disabled(i, available) ? "--" : filter_label())
          : i == Adaptive ? (!available ? "--" : adaptive_resolution ? "On" : "Off")
          : i == Fullscreen ? (fullscreen ? "On" : "Off") : i == Save ? "F5" : i == Load ? "F9" : "";
      label(256 - SDL_strlen(value) * 8, y + 5, value, fg);
    }
    box(62, 190, 196, 1, 0x30475e);
    label(62, 199, confirming ? "Select again to confirm" : message ? message : "Bottom: OK   Right: back",
          confirming || message ? amber : mint);
    const bool ok = SDL_RenderPresent(r);
    SDL_DestroyRenderer(r);
    SDL_DestroySurface(surface);
    return ok;
  }
};

}  // namespace snes2dhd::detail
