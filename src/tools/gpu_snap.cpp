// SPDX-License-Identifier: AGPL-3.0-or-later
// D4-safe offscreen Vulkan GPU playtest snapshot and BG tile-hash inspector.
// Keep all captured outputs strictly local and outside the repository.

#include <core/core.hpp>
#include <core/hd_frame.hpp>
#include <frontend/hd_preview.hpp>
#include <profile/profile.hpp>
#include <renderer/gpu_presenter.hpp>
#include <scene/scene_builder.hpp>
#include <tools/tile_hash.hpp>

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

auto usage() -> int {
  std::fputs(
      "usage: snes2dhd-gpu-snap --profile <path> [--load-state <path>] [--frames N]\n"
      "                         [--input MASK:FRAMES,...] [--stock <out.ppm>] [--hd <out.ppm>]\n"
      "                         [--dump-tiles <0..3>] [--dump-oam] [--save-state <path>] [--size WxH] <rom>\n",
      stderr);
  return 2;
}

auto write_ppm(const std::string& path, int w, int h, const std::vector<std::uint8_t>& rgba) -> bool {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if(!out) return false;
  const std::string hdr = "P6\n" + std::to_string(w) + " " + std::to_string(h) + "\n255\n";
  out.write(hdr.data(), static_cast<std::streamsize>(hdr.size()));
  std::vector<std::uint8_t> rgb;
  rgb.reserve(static_cast<std::size_t>(w) * h * 3u);
  for(std::size_t i = 0; i < static_cast<std::size_t>(w) * h; ++i) {
    rgb.push_back(rgba[i * 4u + 0u]);
    rgb.push_back(rgba[i * 4u + 1u]);
    rgb.push_back(rgba[i * 4u + 2u]);
  }
  out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
  return static_cast<bool>(out);
}

auto dump_bg_tiles(const snes2dhd::HdFrame& hf, int layer) -> void {
  if(layer < 0 || layer >= 4 || hf.vram.size() != 32768u) return;
  const auto& bg = hf.bg_layouts[static_cast<std::size_t>(layer)];
  if(bg.mode > 2u) return;
  const unsigned tile_shift = 3u + bg.tile_size;
  const unsigned hmask = (256u << bg.tile_size << ((bg.screen_size & 1u) ? 1u : 0u)) - 1u;
  const unsigned vmask = (256u << bg.tile_size << ((bg.screen_size & 2u) ? 1u : 0u)) - 1u;
  const unsigned sx = (bg.screen_size & 1u) ? (32u << 5u) : 0u;
  const unsigned sy = (bg.screen_size & 2u) ? (32u << (5u + (bg.screen_size & 1u))) : 0u;
  const unsigned cs = 3u + bg.mode;
  const unsigned tw = 1u << cs;
  const unsigned tmask = 0x0fffu >> bg.mode;
  const unsigned tbase = bg.tiledata_address >> cs;
  std::unordered_map<std::string, std::vector<std::pair<int, int>>> by_hash;
  for(int py = 0; py < hf.height; py += 8) {
    for(int px = 0; px < hf.width; px += 8) {
      const unsigned hoff = (static_cast<unsigned>(px) + bg.hoffset) & hmask;
      const unsigned voff = (static_cast<unsigned>(py) + bg.voffset) & vmask;
      const unsigned tx = hoff >> tile_shift;
      const unsigned ty = voff >> tile_shift;
      unsigned off = ((ty & 0x1fu) << 5u) | (tx & 0x1fu);
      if(tx & 0x20u) off += sx;
      if(ty & 0x20u) off += sy;
      const std::uint16_t entry = hf.vram[(bg.screen_address + off) & 0x7fffu];
      unsigned tn = entry & 0x03ffu;
      if(bg.tile_size) {
        if(((hoff & 8u) != 0u) ^ ((entry & 0x4000u) != 0u)) tn += 1u;
        if(((voff & 8u) != 0u) ^ ((entry & 0x8000u) != 0u)) tn += 16u;
      }
      const unsigned eff = (tbase + tn) & tmask;
      std::array<std::uint8_t, 64> raw{};
      const unsigned bw = (eff << cs) & 0x7fffu;
      for(unsigned w = 0; w < tw; ++w) {
        const std::uint16_t wd = hf.vram[(bw + w) & 0x7fffu];
        raw[w * 2u] = static_cast<std::uint8_t>(wd & 0xffu);
        raw[w * 2u + 1u] = static_cast<std::uint8_t>((wd >> 8u) & 0xffu);
      }
      const auto sha = snes2dhd::tools::hash_tile_bytes(std::span<const std::uint8_t>(raw.data(), tw * 2u));
      by_hash[sha].push_back({px / 8, py / 8});
    }
  }
  for(const auto& [sha, pts] : by_hash) {
    int minx = 99, maxx = -1, miny = 99, maxy = -1;
    for(const auto [x, y] : pts) {
      minx = std::min(minx, x);
      maxx = std::max(maxx, x);
      miny = std::min(miny, y);
      maxy = std::max(maxy, y);
    }
    std::printf("TILE bg=%d %s count=%zu x=[%d..%d] y=[%d..%d]\n",
        layer + 1, sha.c_str(), pts.size(), minx, maxx, miny, maxy);
  }
}

}  // namespace

int main(int argc, char** argv) {
  std::string profile_path, load_state_path, save_state_path, stock_out, hd_out, input_script;
  int run_frames = 3, dump_tiles_layer = -1, out_w = 1024, out_h = 768;
  bool dump_oam = false;

  int arg = 1;
  while(arg < argc && argv[arg][0] == '-') {
    const std::string opt = argv[arg];
    auto need_val = [&]() -> const char* {
      if(arg + 1 >= argc) return nullptr;
      return argv[++arg];
    };
    if(opt == "--help" || opt == "-h") {
      usage();
      return 0;
    } else if(opt == "--profile") {
      const char* v = need_val();
      if(!v) return usage();
      profile_path = v;
    } else if(opt == "--load-state") {
      const char* v = need_val();
      if(!v) return usage();
      load_state_path = v;
    } else if(opt == "--save-state") {
      const char* v = need_val();
      if(!v) return usage();
      save_state_path = v;
    } else if(opt == "--stock") {
      const char* v = need_val();
      if(!v) return usage();
      stock_out = v;
    } else if(opt == "--hd") {
      const char* v = need_val();
      if(!v) return usage();
      hd_out = v;
    } else if(opt == "--input") {
      const char* v = need_val();
      if(!v) return usage();
      input_script = v;
    } else if(opt == "--frames") {
      const char* v = need_val();
      if(!v || (run_frames = std::atoi(v)) < 1) return usage();
    } else if(opt == "--dump-tiles") {
      const char* v = need_val();
      if(!v) return usage();
      dump_tiles_layer = std::atoi(v);
      if(dump_tiles_layer < 0 || dump_tiles_layer > 3) return usage();
    } else if(opt == "--dump-oam") {
      dump_oam = true;
    } else if(opt == "--size") {
      const char* v = need_val();
      if(!v || std::sscanf(v, "%dx%d", &out_w, &out_h) != 2 || out_w < 16 || out_h < 16) return usage();
    } else {
      return usage();
    }
    ++arg;
  }
  if(arg + 1 != argc || profile_path.empty()) return usage();
  const std::string rom_path = argv[arg];

  auto res = snes2dhd::profile::load_profile_file(profile_path);
  if(!res.profile) {
    std::fprintf(stderr, "profile load failed: %s\n", res.error.c_str());
    return 1;
  }
  if(auto err = snes2dhd::load(rom_path); !err.empty()) {
    std::fprintf(stderr, "rom load failed: %s\n", err.c_str());
    return 1;
  }
  if(!res.profile->matches_rom(snes2dhd::loaded_rom_sha256())) {
    std::fprintf(stderr, "warning: ROM SHA-256 %s not listed in profile\n",
        std::string(snes2dhd::loaded_rom_sha256()).c_str());
  }
  if(!load_state_path.empty()) {
    std::ifstream in(load_state_path, std::ios::binary);
    if(!in) {
      std::fprintf(stderr, "cannot open state file: %s\n", load_state_path.c_str());
      snes2dhd::unload();
      return 1;
    }
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
    if(auto err = snes2dhd::load_state(bytes); !err.empty()) {
      std::fprintf(stderr, "load_state failed: %s\n", err.c_str());
      snes2dhd::unload();
      return 1;
    }
  }

  std::vector<std::uint32_t> selectors;
  for(const auto& scene : res.profile->scenes) {
    if(!scene.wram_match.empty()) {
      for(const auto& c : scene.wram_match) selectors.push_back(c.addr);
    } else if(scene.has_selector) {
      selectors.push_back(scene.wram_addr);
    }
  }
  std::sort(selectors.begin(), selectors.end());
  selectors.erase(std::unique(selectors.begin(), selectors.end()), selectors.end());
  snes2dhd::set_hd_frame_capture(true, selectors);

  if(!input_script.empty()) {
    std::size_t pos = 0;
    while(pos < input_script.size()) {
      const auto comma = input_script.find(',', pos);
      const std::string tok = input_script.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
      const auto colon = tok.find(':');
      if(colon != std::string::npos) {
        const auto mask = static_cast<std::uint16_t>(std::strtoul(tok.substr(0, colon).c_str(), nullptr, 0));
        const int cnt = std::atoi(tok.substr(colon + 1).c_str());
        snes2dhd::set_buttons(mask);
        for(int i = 0; i < cnt; ++i) (void)snes2dhd::run_frame();
      }
      if(comma == std::string::npos) break;
      pos = comma + 1;
    }
    snes2dhd::set_buttons(0);
  }

  const snes2dhd::Frame* last = nullptr;
  for(int i = 0; i < run_frames; ++i) last = &snes2dhd::run_frame();

  if(!save_state_path.empty()) {
    const auto st = snes2dhd::save_state();
    std::ofstream sf(save_state_path, std::ios::binary | std::ios::trunc);
    sf.write(reinterpret_cast<const char*>(st.data()), static_cast<std::streamsize>(st.size()));
  }

  const auto& hf = snes2dhd::last_hd_frame();
  const auto& fs = snes2dhd::last_frame_state();
  const auto scene = snes2dhd::scene::build_scene(fs, res.profile);
  constexpr float hd_aspect = 4.0f / 3.0f;
  const auto preview = snes2dhd::detail::make_hd_preview(hf, scene, hd_aspect);

  std::printf("SNAP valid=%d hd=%ux%u scene=%s stock=%d draws=%zu",
      static_cast<int>(hf.valid), hf.width, hf.height,
      scene.active_scene_id.empty() ? "(none)" : scene.active_scene_id.c_str(),
      static_cast<int>(scene.is_stock_2d), preview.draws.size());
  for(const auto& m : fs.mem_writes) {
    if(m.space == snes2dhd::MemorySpace::Wram) std::printf(" 0x%x=%u(0x%02x)", m.addr, m.value, m.value);
  }
  std::putchar('\n');
  if(dump_tiles_layer >= 0) dump_bg_tiles(hf, dump_tiles_layer);
  if(dump_oam && hf.sprites.size() == static_cast<std::size_t>(hf.width) * hf.height) {
    struct Box { int l = 9999, t = 9999, r = 0, b = 0; };
    std::array<Box, 128> boxes{};
    for(int y = 0; y < hf.height; ++y) {
      for(int x = 0; x < hf.width; ++x) {
        const unsigned tag = hf.sprites[static_cast<std::size_t>(y) * hf.width + x] >> 24;
        if(tag == 0 || tag > 128) continue;
        auto& bx = boxes[tag - 1];
        bx.l = std::min(bx.l, x); bx.t = std::min(bx.t, y);
        bx.r = std::max(bx.r, x + 1); bx.b = std::max(bx.b, y + 1);
      }
    }
    for(std::size_t i = 0; i < boxes.size(); ++i) {
      if(boxes[i].l < boxes[i].r) {
        std::printf("OAM tag=%zu x=[%d..%d](w=%d) y=[%d..%d](h=%d)\n",
            i + 1, boxes[i].l, boxes[i].r, boxes[i].r - boxes[i].l,
            boxes[i].t, boxes[i].b, boxes[i].b - boxes[i].t);
      }
    }
  }

  if(!stock_out.empty() || !hd_out.empty()) {
    if(!SDL_Init(SDL_INIT_VIDEO)) {
      std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
      snes2dhd::unload();
      return 1;
    }
    int rc = 0;
    {
      snes2dhd::renderer::GpuPresenter gpu;
      if(!gpu.init_offscreen()) {
        std::fprintf(stderr, "gpu.init_offscreen failed: %s\n", gpu.last_error().c_str());
        rc = 1;
      } else {
        std::vector<std::uint8_t> rgba;
        if(!stock_out.empty()) {
          constexpr snes2dhd::renderer::Mat4 identity{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
          constexpr snes2dhd::renderer::PreviewDraw stock_quad{{
              snes2dhd::renderer::Vertex{-1, -1, 0, 0, 1}, {1, -1, 0, 1, 1},
              {1, 1, 0, 1, 0}, {-1, 1, 0, 0, 0}}};
          const snes2dhd::renderer::PreviewTexture stock_tex{
              last->pixels, static_cast<int>(last->width), static_cast<int>(last->height)};
          if(!gpu.render_offscreen(std::span(&stock_tex, 1), std::span(&stock_quad, 1), identity, {}, false,
                                   static_cast<float>(last->width) / static_cast<float>(last->height),
                                   out_w, out_h, rgba)
              || !write_ppm(stock_out, out_w, out_h, rgba)) {
            std::fprintf(stderr, "stock capture failed: %s\n", gpu.last_error().c_str());
            rc = 1;
          }
        }
        if(rc == 0 && !hd_out.empty() && !preview.draws.empty()) {
          if(!gpu.render_offscreen(preview.textures, preview.draws, preview.view_proj, preview.lighting, true,
                                   hd_aspect, out_w, out_h, rgba)
              || !write_ppm(hd_out, out_w, out_h, rgba)) {
            std::fprintf(stderr, "hd capture failed: %s\n", gpu.last_error().c_str());
            rc = 1;
          }
        }
      }
    }
    SDL_Quit();
    snes2dhd::unload();
    return rc;
  }

  snes2dhd::unload();
  return 0;
}
