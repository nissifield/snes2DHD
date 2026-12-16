#pragma once

#include <core/core.hpp>
#include <core/hd_frame.hpp>
#include <renderer/gpu_presenter.hpp>
#include <scene/scene.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace snes2dhd::detail {

inline constexpr float DisplayAspect = 4.0f / 3.0f;

struct StockView {
  int x, y, width, height;
  int logical_width, logical_height;
  float aspect() const { return static_cast<float>(logical_width) / logical_height; }
  renderer::PreviewDraw quad(const Frame& frame) const;
};

StockView stock_view(const Frame& frame);

struct HdPreview {
  std::vector<renderer::PreviewTexture> textures;
  std::vector<renderer::PreviewDraw> draws;
  renderer::Mat4 view_proj;
  renderer::LightingUniforms lighting;
  std::vector<std::uint32_t> terrain;
  std::vector<std::uint32_t> battle_ui;
};

class BackgroundAnimation {
public:
  // The preview borrows the interpolated layers until the next call.
  void apply(HdPreview& preview, const HdFrame& frame, const scene::Scene& scene, std::uint64_t tick);

private:
  struct Pixel {
    std::uint32_t from, to;
    std::uint64_t seen;
    float start, end;
    unsigned age = 0;
    std::uint32_t sample(std::uint32_t color, float distance, std::uint64_t tick, unsigned period);
  };
  struct Cell {
    unsigned entry = 0;
    std::array<Pixel, 64> pixels{};
  };
  std::array<std::unordered_map<unsigned, Cell>, 2> history;
  std::array<std::vector<std::uint32_t>, 2> output;
  std::string location;
};

HdPreview make_hd_preview(const HdFrame& frame, const scene::Scene& scene, float aspect,
                          const Frame* stock = nullptr);

}
