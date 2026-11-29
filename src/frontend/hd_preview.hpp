#pragma once

#include <core/hd_frame.hpp>
#include <renderer/gpu_presenter.hpp>
#include <scene/scene.hpp>

#include <vector>

namespace snes2dhd::detail {

struct HdPreview {
  std::vector<renderer::PreviewTexture> textures;
  std::vector<renderer::PreviewDraw> draws;
  renderer::Mat4 view_proj;
  renderer::LightingUniforms lighting;
};

HdPreview make_hd_preview(const HdFrame& frame, const scene::Scene& scene, float aspect);

}
