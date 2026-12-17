#pragma once

#include <renderer/renderer.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace snes2dhd::renderer {

struct PreviewTexture {
  std::span<const std::uint32_t> pixels;
  int width = 0;
  int height = 0;
};

enum class PreviewBlend : std::uint8_t { Normal, Add, AddHalf, Sub, SubHalf };

struct PreviewDraw {
  std::array<Vertex, 4> vertices;
  std::size_t texture = 0;
  unsigned sprite_tag = 0;
  bool shadow = false;
  bool repeat = false;
  bool overlay = false;
  bool shadow_receiver = true;
  bool depth_tested = false;
  PreviewBlend blend = PreviewBlend::Normal;
  std::vector<Vertex> mesh_vertices;
  std::vector<std::uint32_t> mesh_indices;
};

class GpuPresenter {
public:
  GpuPresenter();
  ~GpuPresenter();

  bool init(SDL_Window* window);
  bool init_offscreen();
  bool supports_anisotropy() const;
  void set_anisotropy(bool enabled) { anisotropy_ = enabled; }
  bool present(std::span<const PreviewTexture> textures, std::span<const PreviewDraw> draws,
               const Mat4& view_proj, const LightingUniforms& lighting, bool hd, float aspect);
  bool render_offscreen(std::span<const PreviewTexture> textures, std::span<const PreviewDraw> draws,
                        const Mat4& view_proj, const LightingUniforms& lighting, bool hd, float aspect,
                        int width, int height, std::vector<std::uint8_t>& out_rgba);
  const std::string& last_error() const noexcept { return last_error_; }

private:
  bool anisotropy_ = true;
  struct State;
  std::unique_ptr<State> state_;
  std::string last_error_;
};

}  // namespace snes2dhd::renderer
