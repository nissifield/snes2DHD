#include <renderer/gpu_presenter.hpp>

#include "shaders/preview_spirv.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_video.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace snes2dhd::renderer {
namespace {

constexpr auto ColorFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
constexpr auto DepthFormat = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
constexpr auto TargetUsage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
constexpr std::array<std::uint32_t, 6> QuadIndices{0, 1, 2, 0, 2, 3};

auto shader(SDL_GPUDevice* device, std::span<const std::uint32_t> code, SDL_GPUShaderStage stage,
            Uint32 samplers, Uint32 uniforms) -> SDL_GPUShader* {
  SDL_GPUShaderCreateInfo info{};
  info.code_size = code.size_bytes();
  info.code = reinterpret_cast<const Uint8*>(code.data());
  info.entrypoint = "main";
  info.format = SDL_GPU_SHADERFORMAT_SPIRV;
  info.stage = stage;
  info.num_samplers = samplers;
  info.num_uniform_buffers = uniforms;
  return SDL_CreateGPUShader(device, &info);
}

enum class PipelineKind { Scene, SceneMesh, SceneAdd, SceneSub, Shadow, Bloom, Post, Overlay };

auto pipeline(SDL_GPUDevice* device, SDL_GPUTextureFormat hdr_format, SDL_GPUTextureFormat swapchain_format,
              PipelineKind kind, SDL_GPUTextureFormat stencil_format) -> SDL_GPUGraphicsPipeline* {
  const bool is_fullscreen = kind == PipelineKind::Post || kind == PipelineKind::Bloom;
  const bool uses_scene_shaders = !is_fullscreen;
  const bool is_scene_pass = kind == PipelineKind::Scene || kind == PipelineKind::SceneMesh
      || kind == PipelineKind::SceneAdd || kind == PipelineKind::SceneSub || kind == PipelineKind::Shadow;
  const bool shadow = kind == PipelineKind::Shadow;
  const bool depth_mesh = kind == PipelineKind::SceneMesh;
  SDL_GPUShader* vert = uses_scene_shaders ? shader(device, shaders::SceneVertex, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1)
                                           : shader(device, shaders::PostVertex, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
  if(!vert) return nullptr;
  SDL_GPUShader* frag = nullptr;
  if(uses_scene_shaders) {
    frag = shader(device, shaders::SceneFragment, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
  } else if(kind == PipelineKind::Bloom) {
    frag = shader(device, shaders::BloomFragment, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
  } else {
    frag = shader(device, shaders::PostFragment, SDL_GPU_SHADERSTAGE_FRAGMENT, 4, 1);
  }
  if(!frag) {
    SDL_ReleaseGPUShader(device, vert);
    return nullptr;
  }

  const SDL_GPUVertexBufferDescription vertex_buffer{0, sizeof(Vertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
  const SDL_GPUVertexAttribute attributes[] = {
    {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, x)},
    {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, u)},
    {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, nx)},
  };
  SDL_GPUColorTargetDescription targets[2]{};
  targets[0].format = (is_scene_pass || kind == PipelineKind::Bloom) ? hdr_format : swapchain_format;
  targets[1].format = DepthFormat;
  targets[1].blend_state.enable_color_write_mask = shadow;
  if(uses_scene_shaders) {
    auto& blend = targets[0].blend_state;
    if(kind == PipelineKind::SceneAdd || kind == PipelineKind::SceneSub) {
      blend.src_color_blendfactor = SDL_GPU_BLENDFACTOR_CONSTANT_COLOR;
      blend.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_CONSTANT_COLOR;
      blend.color_blend_op = kind == PipelineKind::SceneAdd ? SDL_GPU_BLENDOP_ADD : SDL_GPU_BLENDOP_REVERSE_SUBTRACT;
    } else {
      blend.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
      blend.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
      blend.color_blend_op = SDL_GPU_BLENDOP_ADD;
    }
    blend.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    blend.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    blend.enable_blend = true;
  }

  SDL_GPUGraphicsPipelineCreateInfo info{};
  info.vertex_shader = vert;
  info.fragment_shader = frag;
  if(uses_scene_shaders) info.vertex_input_state = {&vertex_buffer, 1, attributes, 3};
  info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = is_scene_pass ? SDL_GPU_CULLMODE_BACK : SDL_GPU_CULLMODE_NONE;
  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.rasterizer_state.enable_depth_clip = true;
  info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
  info.target_info.color_target_descriptions = targets;
  info.target_info.num_color_targets = is_scene_pass ? 2 : 1;
  if(is_scene_pass) {
    info.target_info.depth_stencil_format = stencil_format;
    info.target_info.has_depth_stencil_target = true;
    auto& stencil = info.depth_stencil_state;
    stencil.enable_depth_test = depth_mesh;
    stencil.enable_depth_write = depth_mesh;
    stencil.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    stencil.enable_stencil_test = true;
    stencil.compare_mask = 1;
    stencil.write_mask = shadow ? 0 : 1;
    stencil.front_stencil_state.compare_op = shadow ? SDL_GPU_COMPAREOP_EQUAL : SDL_GPU_COMPAREOP_ALWAYS;
    stencil.front_stencil_state.fail_op = SDL_GPU_STENCILOP_KEEP;
    stencil.front_stencil_state.depth_fail_op = SDL_GPU_STENCILOP_KEEP;
    stencil.front_stencil_state.pass_op = shadow ? SDL_GPU_STENCILOP_KEEP : SDL_GPU_STENCILOP_REPLACE;
    stencil.back_stencil_state = stencil.front_stencil_state;
  }
  auto* result = SDL_CreateGPUGraphicsPipeline(device, &info);
  SDL_ReleaseGPUShader(device, frag);
  SDL_ReleaseGPUShader(device, vert);
  return result;
}

auto make_texture(SDL_GPUDevice* device, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage,
                  Uint32 width, Uint32 height) -> SDL_GPUTexture* {
  SDL_GPUTextureCreateInfo info{};
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = format;
  info.usage = usage;
  info.width = width;
  info.height = height;
  info.layer_count_or_depth = 1;
  info.num_levels = 1;
  info.sample_count = SDL_GPU_SAMPLECOUNT_1;
  return SDL_CreateGPUTexture(device, &info);
}

auto letterbox(Uint32 width, Uint32 height, float aspect) -> SDL_GPUViewport {
  const double target_aspect = static_cast<double>(width) / height;
  const auto requested = std::isfinite(aspect) && aspect > 0.0f ? static_cast<double>(aspect) : target_aspect;
  const auto box_width = requested < target_aspect ? std::max(1u, static_cast<Uint32>(std::round(height * requested))) : width;
  const auto box_height = requested > target_aspect ? std::max(1u, static_cast<Uint32>(std::round(width / requested))) : height;
  return {static_cast<float>((width - box_width) / 2), static_cast<float>((height - box_height) / 2),
          static_cast<float>(box_width), static_cast<float>(box_height), 0.0f, 1.0f};
}

auto target(SDL_GPUTexture* texture, bool cycle) -> SDL_GPUColorTargetInfo {
  SDL_GPUColorTargetInfo info{};
  info.texture = texture;
  info.load_op = SDL_GPU_LOADOP_CLEAR;
  info.store_op = SDL_GPU_STOREOP_STORE;
  info.cycle = cycle;
  return info;
}

// Latch a lower scene resolution after repeated misses. Retry native on resize
// so a demanding scene doesn't cause repeated texture reallocations.
struct SceneResolution {
  int width = 0, height = 0;
  unsigned frames = 0, misses = 0;
  int limit = 0;
  bool enabled = true;

  constexpr void set_enabled(bool value) {
    if(value == enabled) return;
    *this = {};
    enabled = value;
  }

  constexpr void record(int w, int h, bool busy) {
    if(!enabled) return;
    if(w != width || h != height) *this = {w, h, 0, 0, h};
    misses += busy;
    if(++frames < 60) return;
    if(misses >= 4 && limit > 1080) limit = limit > 1440 ? 1440 : 1080;
    frames = misses = 0;
  }
};

static_assert([] {
  SceneResolution size;
  for(int i = 0; i < 60; ++i) size.record(3840, 2400, i < 3);
  if(size.limit != 2400) return false;
  for(int i = 0; i < 60; ++i) size.record(3840, 2400, i < 4);
  if(size.limit != 1440) return false;
  for(int i = 0; i < 120; ++i) size.record(3840, 2400, true);
  if(size.limit != 1080) return false;
  size.set_enabled(false);
  for(int i = 0; i < 60; ++i) size.record(3840, 2400, true);
  if(size.limit || size.frames || size.misses) return false;
  size.set_enabled(true);
  size.record(3840, 2400, false);
  if(size.limit != 2400 || size.frames != 1) return false;
  size.record(1920, 1200, false);
  return size.limit == 1200;
}());

}  // namespace

struct GpuPresenter::State {
  struct Image {
    SDL_GPUTexture* texture = nullptr;
    int width = 0;
    int height = 0;
  };

  SDL_Window* window = nullptr;
  SDL_GPUDevice* device = nullptr;
  SDL_GPUGraphicsPipeline* scene_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* scene_mesh_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* scene_add_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* scene_sub_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* shadow_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* bloom_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* post_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* overlay_pipeline = nullptr;
  SDL_GPUSampler* sampler = nullptr;
  SDL_GPUSampler* linear_sampler = nullptr;
  std::array<SDL_GPUSampler*, 3> anisotropic{}; // 2x, 4x, 8x
  SDL_GPUSampler* terrain_sampler = nullptr; // Borrows linear_sampler or an entry above.
  SDL_GPUBuffer* vertex_buffer = nullptr;
  SDL_GPUBuffer* index_buffer = nullptr;
  SDL_GPUTransferBuffer* upload = nullptr;
  Uint32 vertex_capacity = 0;
  Uint32 index_capacity = 0;
  Uint32 upload_capacity = 0;
  SDL_GPUTexture* scene_color = nullptr;
  SDL_GPUTexture* scene_depth = nullptr;
  SDL_GPUTexture* scene_stencil = nullptr;
  SDL_GPUTexture* bloom_half_a = nullptr;
  SDL_GPUTexture* bloom_half_b = nullptr;
  SDL_GPUTexture* bloom_quarter_a = nullptr;
  SDL_GPUTexture* bloom_quarter_b = nullptr;
  SDL_GPUTexture* offscreen_out = nullptr;
  SDL_GPUTransferBuffer* download = nullptr;
  Uint32 offscreen_width = 0;
  Uint32 offscreen_height = 0;
  SDL_GPUTextureFormat hdr_format = ColorFormat;
  SDL_GPUTextureFormat stencil_format = SDL_GPU_TEXTUREFORMAT_INVALID;
  Uint32 target_width = 0;
  Uint32 target_height = 0;
  SceneResolution resolution;
  std::vector<Image> images;

  ~State() {
    if(!device) return;
    if(window) SDL_ReleaseWindowFromGPUDevice(device, window);
    for(const auto& image : images) SDL_ReleaseGPUTexture(device, image.texture);
    SDL_ReleaseGPUTransferBuffer(device, download);
    SDL_ReleaseGPUTexture(device, offscreen_out);
    SDL_ReleaseGPUTexture(device, bloom_quarter_b);
    SDL_ReleaseGPUTexture(device, bloom_quarter_a);
    SDL_ReleaseGPUTexture(device, bloom_half_b);
    SDL_ReleaseGPUTexture(device, bloom_half_a);
    SDL_ReleaseGPUTexture(device, scene_color);
    SDL_ReleaseGPUTexture(device, scene_depth);
    SDL_ReleaseGPUTexture(device, scene_stencil);
    SDL_ReleaseGPUBuffer(device, vertex_buffer);
    SDL_ReleaseGPUBuffer(device, index_buffer);
    SDL_ReleaseGPUTransferBuffer(device, upload);
    for(auto* filter : anisotropic) if(filter) SDL_ReleaseGPUSampler(device, filter);
    SDL_ReleaseGPUSampler(device, linear_sampler);
    SDL_ReleaseGPUSampler(device, sampler);
    SDL_ReleaseGPUGraphicsPipeline(device, overlay_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, post_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, bloom_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, shadow_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, scene_sub_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, scene_add_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, scene_mesh_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, scene_pipeline);
    SDL_DestroyGPUDevice(device);
  }

  bool prepare_upload(std::span<const PreviewTexture> textures, Uint32 vertex_size, Uint32 index_size, Uint32 upload_size) {
    if(vertex_size > vertex_capacity) {
      const SDL_GPUBufferCreateInfo desc{SDL_GPU_BUFFERUSAGE_VERTEX, vertex_size, 0};
      auto* replacement = SDL_CreateGPUBuffer(device, &desc);
      if(!replacement) return false;
      SDL_ReleaseGPUBuffer(device, vertex_buffer);
      vertex_buffer = replacement;
      vertex_capacity = vertex_size;
    }
    if(index_size > index_capacity) {
      const SDL_GPUBufferCreateInfo desc{SDL_GPU_BUFFERUSAGE_INDEX, index_size, 0};
      auto* replacement = SDL_CreateGPUBuffer(device, &desc);
      if(!replacement) return false;
      SDL_ReleaseGPUBuffer(device, index_buffer);
      index_buffer = replacement;
      index_capacity = index_size;
    }
    if(upload_size > upload_capacity) {
      const SDL_GPUTransferBufferCreateInfo desc{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, upload_size, 0};
      auto* replacement = SDL_CreateGPUTransferBuffer(device, &desc);
      if(!replacement) return false;
      SDL_ReleaseGPUTransferBuffer(device, upload);
      upload = replacement;
      upload_capacity = upload_size;
    }
    if(images.size() < textures.size()) images.resize(textures.size());
    for(std::size_t i = 0; i < textures.size(); ++i) {
      const auto& src = textures[i];
      auto& image = images[i];
      if(image.texture && image.width == src.width && image.height == src.height) continue;
      auto* replacement = make_texture(device, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER,
                                       static_cast<Uint32>(src.width), static_cast<Uint32>(src.height));
      if(!replacement) return false;
      SDL_ReleaseGPUTexture(device, image.texture);
      image = {replacement, src.width, src.height};
    }
    return true;
  }

  bool prepare_targets(Uint32 width, Uint32 height) {
    if(width == target_width && height == target_height) return true;
    const Uint32 hw = std::max(1u, width / 2u);
    const Uint32 hh = std::max(1u, height / 2u);
    const Uint32 qw = std::max(1u, width / 4u);
    const Uint32 qh = std::max(1u, height / 4u);
    auto* color = make_texture(device, hdr_format, TargetUsage, width, height);
    auto* depth = color ? make_texture(device, DepthFormat, TargetUsage, width, height) : nullptr;
    auto* stencil = depth ? make_texture(device, stencil_format, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, width, height) : nullptr;
    auto* bh_a = stencil ? make_texture(device, hdr_format, TargetUsage, hw, hh) : nullptr;
    auto* bh_b = bh_a ? make_texture(device, hdr_format, TargetUsage, hw, hh) : nullptr;
    auto* bq_a = bh_b ? make_texture(device, hdr_format, TargetUsage, qw, qh) : nullptr;
    auto* bq_b = bq_a ? make_texture(device, hdr_format, TargetUsage, qw, qh) : nullptr;
    if(!bq_b) {
      SDL_ReleaseGPUTexture(device, bq_a);
      SDL_ReleaseGPUTexture(device, bh_b);
      SDL_ReleaseGPUTexture(device, bh_a);
      SDL_ReleaseGPUTexture(device, stencil);
      SDL_ReleaseGPUTexture(device, depth);
      SDL_ReleaseGPUTexture(device, color);
      return false;
    }
    SDL_ReleaseGPUTexture(device, bloom_quarter_b);
    SDL_ReleaseGPUTexture(device, bloom_quarter_a);
    SDL_ReleaseGPUTexture(device, bloom_half_b);
    SDL_ReleaseGPUTexture(device, bloom_half_a);
    SDL_ReleaseGPUTexture(device, scene_color);
    SDL_ReleaseGPUTexture(device, scene_depth);
    SDL_ReleaseGPUTexture(device, scene_stencil);
    scene_color = color;
    scene_depth = depth;
    scene_stencil = stencil;
    bloom_half_a = bh_a;
    bloom_half_b = bh_b;
    bloom_quarter_a = bq_a;
    bloom_quarter_b = bq_b;
    target_width = width;
    target_height = height;
    return true;
  }
};

GpuPresenter::GpuPresenter() = default;
GpuPresenter::~GpuPresenter() = default;

bool GpuPresenter::init(SDL_Window* window) {
  state_.reset();
  last_error_.clear();
  auto fail = [&](const char* call) {
    last_error_ = std::string(call) + ": " + SDL_GetError();
    return false;
  };
  auto state = std::make_unique<State>();
  state->device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
  if(!state->device) return fail("create Vulkan device");
  SDL_GPUTextureFormat format = ColorFormat;
  if(window) {
    if(!SDL_ClaimWindowForGPUDevice(state->device, window)) return fail("claim GPU window");
    state->window = window;
    if(SDL_WindowSupportsGPUPresentMode(state->device, window, SDL_GPU_PRESENTMODE_IMMEDIATE))
      (void)SDL_SetGPUSwapchainParameters(state->device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_IMMEDIATE);
    format = SDL_GetGPUSwapchainTextureFormat(state->device, window);
  }
  state->hdr_format = SDL_GPUTextureSupportsFormat(state->device, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
      SDL_GPU_TEXTURETYPE_2D, TargetUsage)
      ? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT : ColorFormat;
  state->stencil_format = SDL_GPUTextureSupportsFormat(state->device, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT,
      SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)
      ? SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT : SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
  state->scene_pipeline = pipeline(state->device, state->hdr_format, format, PipelineKind::Scene, state->stencil_format);
  if(!state->scene_pipeline) return fail("create scene pipeline");
  state->scene_mesh_pipeline = pipeline(state->device, state->hdr_format, format, PipelineKind::SceneMesh, state->stencil_format);
  if(!state->scene_mesh_pipeline) return fail("create scene mesh pipeline");
  state->scene_add_pipeline = pipeline(state->device, state->hdr_format, format, PipelineKind::SceneAdd, state->stencil_format);
  if(!state->scene_add_pipeline) return fail("create additive scene pipeline");
  state->scene_sub_pipeline = pipeline(state->device, state->hdr_format, format, PipelineKind::SceneSub, state->stencil_format);
  if(!state->scene_sub_pipeline) return fail("create subtractive scene pipeline");
  state->shadow_pipeline = pipeline(state->device, state->hdr_format, format, PipelineKind::Shadow, state->stencil_format);
  if(!state->shadow_pipeline) return fail("create shadow pipeline");
  state->bloom_pipeline = pipeline(state->device, state->hdr_format, format, PipelineKind::Bloom, state->stencil_format);
  if(!state->bloom_pipeline) return fail("create bloom pipeline");
  state->post_pipeline = pipeline(state->device, state->hdr_format, format, PipelineKind::Post, state->stencil_format);
  if(!state->post_pipeline) return fail("create post-processing pipeline");
  state->overlay_pipeline = pipeline(state->device, state->hdr_format, format, PipelineKind::Overlay, state->stencil_format);
  if(!state->overlay_pipeline) return fail("create overlay pipeline");

  SDL_GPUSamplerCreateInfo sampler{};
  sampler.min_filter = SDL_GPU_FILTER_NEAREST;
  sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
  sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
  sampler.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  sampler.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  state->sampler = SDL_CreateGPUSampler(state->device, &sampler);
  if(!state->sampler) return fail("create nearest sampler");

  SDL_GPUSamplerCreateInfo linear{};
  linear.min_filter = SDL_GPU_FILTER_LINEAR;
  linear.mag_filter = SDL_GPU_FILTER_LINEAR;
  linear.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
  linear.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  linear.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  linear.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  state->linear_sampler = SDL_CreateGPUSampler(state->device, &linear);
  if(!state->linear_sampler) return fail("create linear sampler");
  // Keep the point sampler available for integer sprite tags and UI rows.
  state->terrain_sampler = state->linear_sampler;
  auto terrain = linear;
  terrain.enable_anisotropy = true;
  for(std::size_t i = 0; i < state->anisotropic.size(); ++i) {
    terrain.max_anisotropy = float(2u << i);
    state->anisotropic[i] = SDL_CreateGPUSampler(state->device, &terrain);
    if(!state->anisotropic[i]) break;
  }
  state_ = std::move(state);
  return true;
}

unsigned GpuPresenter::max_anisotropy() const {
  if(state_) {
    for(auto i = state_->anisotropic.size(); i > 0; --i)
      if(state_->anisotropic[i - 1]) return 1u << i;
  }
  return 0;
}

void GpuPresenter::set_anisotropy(unsigned level) {
  if(!state_) return;
  state_->terrain_sampler = state_->linear_sampler;
  for(std::size_t i = 0; i < state_->anisotropic.size(); ++i)
    if(level == (2u << i) && state_->anisotropic[i]) state_->terrain_sampler = state_->anisotropic[i];
}

void GpuPresenter::set_adaptive_resolution(bool enabled) {
  if(state_) state_->resolution.set_enabled(enabled);
}

bool GpuPresenter::init_offscreen() {
  return init(nullptr);
}

bool GpuPresenter::present(std::span<const PreviewTexture> textures, std::span<const PreviewDraw> draws,
                           const Mat4& view_proj, const LightingUniforms& lighting, bool hd, float aspect) {
  std::vector<std::uint8_t> unused;
  return render_offscreen(textures, draws, view_proj, lighting, hd, aspect, 0, 0, unused);
}

bool GpuPresenter::render_offscreen(std::span<const PreviewTexture> textures, std::span<const PreviewDraw> draws,
                                    const Mat4& view_proj, const LightingUniforms& lighting, bool hd, float aspect,
                                    int out_width, int out_height, std::vector<std::uint8_t>& out_rgba) {
  const bool offscreen = out_width > 0 && out_height > 0;
  last_error_.clear();
  auto invalid = [&](const char* message) { last_error_ = message; return false; };
  auto fail = [&](const char* call) {
    last_error_ = std::string(call) + ": " + SDL_GetError();
    return false;
  };
  if(!state_) return invalid("GPU presenter is uninitialized");
  if(textures.empty() || draws.empty()) return invalid("empty GPU preview frame");
  constexpr auto max_upload = std::numeric_limits<Uint32>::max();
  constexpr std::size_t quad_bytes = sizeof(PreviewDraw::vertices);
  struct DrawSpan {
    Uint32 vertex_offset = 0;
    Uint32 first_index = 0;
    Uint32 index_count = 0;
  };
  std::vector<DrawSpan> spans;
  spans.reserve(draws.size());
  Uint32 vertex_size = 0;
  Uint32 index_size = static_cast<Uint32>(sizeof(QuadIndices));
  Uint32 index_cursor = static_cast<Uint32>(QuadIndices.size());
  for(const auto& draw : draws) {
    if(draw.texture >= textures.size() || draw.sprite_tag > 128) return invalid("invalid GPU preview draw");
    const bool has_mesh = !draw.mesh_vertices.empty() || !draw.mesh_indices.empty();
    if(has_mesh) {
      if(draw.mesh_vertices.empty() || draw.mesh_indices.empty() || (draw.mesh_indices.size() % 3u) != 0u)
        return invalid("invalid GPU preview mesh");
      for(const auto idx : draw.mesh_indices) {
        if(idx >= draw.mesh_vertices.size()) return invalid("GPU preview mesh index out of bounds");
      }
      if(draw.mesh_vertices.size() > (max_upload - vertex_size) / sizeof(Vertex)
          || draw.mesh_indices.size() > (max_upload - index_size) / sizeof(std::uint32_t))
        return invalid("GPU preview mesh exceeds buffer limit");
      const auto vbytes = static_cast<Uint32>(draw.mesh_vertices.size() * sizeof(Vertex));
      const auto icount = static_cast<Uint32>(draw.mesh_indices.size());
      spans.push_back({vertex_size, index_cursor, icount});
      vertex_size += vbytes;
      index_size += static_cast<Uint32>(icount * sizeof(std::uint32_t));
      index_cursor += icount;
    } else {
      if(quad_bytes > max_upload - vertex_size) return invalid("GPU preview has too many draws");
      spans.push_back({vertex_size, 0u, static_cast<Uint32>(QuadIndices.size())});
      vertex_size += static_cast<Uint32>(quad_bytes);
    }
  }
  if(index_size > max_upload - vertex_size) return invalid("GPU preview geometry exceeds upload limit");
  Uint32 upload_size = vertex_size + index_size;
  for(const auto& src : textures) {
    if(src.width <= 0 || src.height <= 0 ||
       src.pixels.size() != static_cast<std::uint64_t>(src.width) * static_cast<std::uint64_t>(src.height) ||
       src.pixels.size() > (max_upload - upload_size) / sizeof(std::uint32_t))
      return invalid("invalid GPU preview texture dimensions");
    upload_size += static_cast<Uint32>(src.pixels.size_bytes());
  }

  auto& s = *state_;
  int width = out_width, height = out_height;
  if(!offscreen) {
    if(!s.window) return invalid("GPU presenter has no window");
    if(!SDL_GetWindowSizeInPixels(s.window, &width, &height)) return fail("get drawable size");
  }
  if(width <= 0 || height <= 0) return true;
  if(offscreen && (static_cast<Uint32>(width) != s.offscreen_width || static_cast<Uint32>(height) != s.offscreen_height)) {
    auto* tex = make_texture(s.device, ColorFormat, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
                             static_cast<Uint32>(width), static_cast<Uint32>(height));
    const SDL_GPUTransferBufferCreateInfo dl_info{
        SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, static_cast<Uint32>(width) * static_cast<Uint32>(height) * 4u, 0};
    auto* dl = tex ? SDL_CreateGPUTransferBuffer(s.device, &dl_info) : nullptr;
    if(!dl) {
      SDL_ReleaseGPUTexture(s.device, tex);
      return fail("create offscreen readback target");
    }
    SDL_ReleaseGPUTransferBuffer(s.device, s.download);
    SDL_ReleaseGPUTexture(s.device, s.offscreen_out);
    s.offscreen_out = tex;
    s.download = dl;
    s.offscreen_width = static_cast<Uint32>(width);
    s.offscreen_height = static_cast<Uint32>(height);
  }
  auto scene_box = letterbox(static_cast<Uint32>(width), static_cast<Uint32>(height), aspect);
  if(!offscreen && hd && s.resolution.enabled && s.resolution.width == width &&
     s.resolution.height == height && scene_box.h > s.resolution.limit) {
    scene_box = letterbox(static_cast<Uint32>(width), static_cast<Uint32>(s.resolution.limit), aspect);
  }
  if(!s.prepare_targets(static_cast<Uint32>(scene_box.w), static_cast<Uint32>(scene_box.h))) return fail("create scene targets");
  if(!s.prepare_upload(textures, vertex_size, index_size, upload_size)) return fail("allocate GPU preview upload");

  auto* staging = static_cast<std::byte*>(SDL_MapGPUTransferBuffer(s.device, s.upload, true));
  if(!staging) return fail("map GPU preview upload");
  for(std::size_t i = 0; i < draws.size(); ++i) {
    const auto& draw = draws[i];
    if(!draw.mesh_vertices.empty()) {
      std::memcpy(staging + spans[i].vertex_offset, draw.mesh_vertices.data(),
                  draw.mesh_vertices.size() * sizeof(Vertex));
    } else {
      std::memcpy(staging + spans[i].vertex_offset, draw.vertices.data(), quad_bytes);
    }
  }
  std::memcpy(staging + vertex_size, QuadIndices.data(), sizeof(QuadIndices));
  for(std::size_t i = 0; i < draws.size(); ++i) {
    const auto& draw = draws[i];
    if(draw.mesh_indices.empty()) continue;
    std::memcpy(staging + vertex_size + spans[i].first_index * sizeof(std::uint32_t),
                draw.mesh_indices.data(), draw.mesh_indices.size() * sizeof(std::uint32_t));
  }
  Uint32 upload_offset = vertex_size + index_size;
  for(const auto& src : textures) {
    std::memcpy(staging + upload_offset, src.pixels.data(), src.pixels.size_bytes());
    upload_offset += static_cast<Uint32>(src.pixels.size_bytes());
  }
  SDL_UnmapGPUTransferBuffer(s.device, s.upload);

  auto* cmd = SDL_AcquireGPUCommandBuffer(s.device);
  if(!cmd) return fail("acquire GPU command buffer");
  auto cancel = [&](const char* call) { fail(call); SDL_CancelGPUCommandBuffer(cmd); return false; };
  auto* copy = SDL_BeginGPUCopyPass(cmd);
  if(!copy) return cancel("begin GPU preview upload");
  const SDL_GPUTransferBufferLocation vertex_input{s.upload, 0}, index_input{s.upload, vertex_size};
  const SDL_GPUBufferRegion vertex_region{s.vertex_buffer, 0, vertex_size}, index_region{s.index_buffer, 0, index_size};
  SDL_UploadToGPUBuffer(copy, &vertex_input, &vertex_region, true);
  SDL_UploadToGPUBuffer(copy, &index_input, &index_region, true);
  upload_offset = vertex_size + index_size;
  for(std::size_t i = 0; i < textures.size(); ++i) {
    const auto& src = textures[i];
    const SDL_GPUTextureTransferInfo upload_info{s.upload, upload_offset, 0, 0};
    const SDL_GPUTextureRegion region{s.images[i].texture, 0, 0, 0, 0, 0,
                                      static_cast<Uint32>(src.width), static_cast<Uint32>(src.height), 1};
    SDL_UploadToGPUTexture(copy, &upload_info, &region, true);
    upload_offset += static_cast<Uint32>(src.pixels.size_bytes());
  }
  SDL_EndGPUCopyPass(copy);

  const std::array scene_targets{target(s.scene_color, true), target(s.scene_depth, true)};
  SDL_GPUDepthStencilTargetInfo stencil_target{};
  stencil_target.texture = s.scene_stencil;
  stencil_target.clear_depth = 1.0f;
  stencil_target.load_op = SDL_GPU_LOADOP_CLEAR;
  stencil_target.store_op = SDL_GPU_STOREOP_DONT_CARE;
  stencil_target.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
  stencil_target.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  stencil_target.cycle = true;
  auto* pass = SDL_BeginGPURenderPass(cmd, scene_targets.data(), static_cast<Uint32>(scene_targets.size()), &stencil_target);
  if(!pass) return cancel("begin GPU scene pass");
  auto* active_pipeline = s.scene_pipeline;
  SDL_BindGPUGraphicsPipeline(pass, active_pipeline);
  const SDL_GPUBufferBinding index_binding{s.index_buffer, 0};
  SDL_BindGPUIndexBuffer(pass, &index_binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
  SDL_PushGPUVertexUniformData(cmd, 0, &view_proj, sizeof(view_proj));
  auto bounded = [](float value, float limit, float fallback = 0.0f) {
    return std::isfinite(value) ? std::clamp(value, 0.0f, limit) : fallback;
  };
  auto direction = std::array{lighting.dir_x, lighting.dir_y, lighting.dir_z};
  const float max_component = std::max({std::fabs(direction[0]), std::fabs(direction[1]), std::fabs(direction[2])});
  if(!std::all_of(direction.begin(), direction.end(), [](float value) { return std::isfinite(value); })
      || max_component < 1e-6f) {
    direction = {0.0f, 0.0f, -1.0f};
  } else {
    for(auto& component : direction) component /= max_component;
  }
  const float ambient = bounded(lighting.ambient, 1.0f, 1.0f);
  const auto& sun = lighting.sunlight;
  const float terrain_mode = s.terrain_sampler == s.linear_sampler ? 2.0f : 3.0f;
  float active_blend_scale = -1.0f;
  for(std::size_t i = 0; i < draws.size(); ++i) {
    const auto& draw = draws[i];
    if(draw.overlay) continue;
    auto* next = s.scene_pipeline;
    if(hd) {
      if(draw.shadow) {
        next = s.shadow_pipeline;
      } else if(draw.blend == PreviewBlend::Add || draw.blend == PreviewBlend::AddHalf) {
        next = s.scene_add_pipeline;
      } else if(draw.blend == PreviewBlend::Sub || draw.blend == PreviewBlend::SubHalf) {
        next = s.scene_sub_pipeline;
      } else if(!draw.mesh_vertices.empty() || draw.depth_tested) {
        next = s.scene_mesh_pipeline;
      }
    }
    if(next != active_pipeline) {
      active_pipeline = next;
      SDL_BindGPUGraphicsPipeline(pass, active_pipeline);
    }
    if(next == s.scene_add_pipeline || next == s.scene_sub_pipeline) {
      const float scale = (draw.blend == PreviewBlend::AddHalf || draw.blend == PreviewBlend::SubHalf) ? 0.5f : 1.0f;
      if(scale != active_blend_scale) {
        active_blend_scale = scale;
        SDL_SetGPUBlendConstants(pass, {scale, scale, scale, 1.0f});
      }
    }
    // Mark sprites and non-receiver layers in stencil so shadows only darken designated ground receivers.
    SDL_SetGPUStencilReference(pass, hd && !draw.shadow && (draw.sprite_tag != 0 || !draw.shadow_receiver) ? 1 : 0);
    const SDL_GPUBufferBinding vertex_binding{s.vertex_buffer, spans[i].vertex_offset};
    SDL_BindGPUVertexBuffers(pass, 0, &vertex_binding, 1);
    const float draw_ambient = (hd && next == s.scene_add_pipeline) ? 1.35f : ambient;
    // Orthographic battle framing keeps its original sampling.
    const bool terrain = hd && view_proj.m[11] != 0.0f
        && !draw.sprite_tag && !draw.shadow && draw.blend == PreviewBlend::Normal && draw_ambient < 0.999f;
    const float sampling = terrain ? terrain_mode : (hd ? 1.0f : 0.0f);
    const SDL_GPUTextureSamplerBinding image{s.images[draw.texture].texture, terrain ? s.terrain_sampler : s.sampler};
    SDL_BindGPUFragmentSamplers(pass, 0, &image, 1);
    const float uniforms[] = {draw_ambient, direction[0], direction[1], direction[2],
        static_cast<float>(draw.sprite_tag), draw.shadow ? 1.0f : 0.0f, sampling, draw.repeat ? 1.0f : 0.0f,
        sun[0], sun[1], sun[2], sun[3]};
    SDL_PushGPUFragmentUniformData(cmd, 0, uniforms, sizeof(uniforms));
    SDL_DrawGPUIndexedPrimitives(pass, spans[i].index_count, 1, spans[i].first_index, 0, 0);
  }
  SDL_EndGPURenderPass(pass);

  const float bloom_strength = bounded(lighting.bloom, 10.0f);
  if(hd && bloom_strength > 0.0f) {
    auto run_bloom = [&](SDL_GPUTexture* src, SDL_GPUTexture* dst, float dx, float dy, float threshold, float mode) {
      const auto out = target(dst, true);
      auto* bpass = SDL_BeginGPURenderPass(cmd, &out, 1, nullptr);
      if(!bpass) return false;
      SDL_BindGPUGraphicsPipeline(bpass, s.bloom_pipeline);
      const SDL_GPUTextureSamplerBinding input{src, s.linear_sampler};
      SDL_BindGPUFragmentSamplers(bpass, 0, &input, 1);
      const float params[] = {dx, dy, threshold, mode};
      SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
      SDL_DrawGPUPrimitives(bpass, 3, 1, 0, 0);
      SDL_EndGPURenderPass(bpass);
      return true;
    };
    const float inv_w = 1.0f / static_cast<float>(std::max(1u, s.target_width));
    const float inv_h = 1.0f / static_cast<float>(std::max(1u, s.target_height));
    const float inv_hw = 1.0f / static_cast<float>(std::max(1u, s.target_width / 2u));
    const float inv_hh = 1.0f / static_cast<float>(std::max(1u, s.target_height / 2u));
    const float inv_qw = 1.0f / static_cast<float>(std::max(1u, s.target_width / 4u));
    const float inv_qh = 1.0f / static_cast<float>(std::max(1u, s.target_height / 4u));
    if(!run_bloom(s.scene_color, s.bloom_half_a, inv_w, inv_h, sun[2] > 0 ? 0.57f : 0.78f, 0.0f)
        || !run_bloom(s.bloom_half_a, s.bloom_half_b, inv_hw, 0.0f, 0.0f, 1.0f)
        || !run_bloom(s.bloom_half_b, s.bloom_half_a, 0.0f, inv_hh, 0.0f, 1.0f)
        || !run_bloom(s.bloom_half_a, s.bloom_quarter_b, inv_qw * 1.4f, 0.0f, 0.0f, 1.0f)
        || !run_bloom(s.bloom_quarter_b, s.bloom_quarter_a, 0.0f, inv_qh * 1.4f, 0.0f, 1.0f)) {
      return cancel("run GPU bloom pass");
    }
  }

  SDL_GPUTexture* swapchain = nullptr;
  Uint32 swap_width = 0, swap_height = 0;
  if(offscreen) {
    swapchain = s.offscreen_out;
    swap_width = s.offscreen_width;
    swap_height = s.offscreen_height;
  } else {
    if(!SDL_AcquireGPUSwapchainTexture(cmd, s.window, &swapchain, &swap_width, &swap_height))
      return cancel("acquire GPU swapchain");
    if(hd && !(SDL_GetWindowFlags(s.window) & SDL_WINDOW_MINIMIZED))
      s.resolution.record(width, height, !swapchain);
    // Never stall emulation or submit more work when the GPU is already behind.
    if(!swapchain) return SDL_CancelGPUCommandBuffer(cmd) || fail("cancel unpresented GPU preview");
  }
  const auto screen = target(swapchain, offscreen);
  pass = SDL_BeginGPURenderPass(cmd, &screen, 1, nullptr);
  if(!pass) {
    fail("begin GPU presentation pass");
    SDL_SubmitGPUCommandBuffer(cmd);
    return false;
  }
  const auto screen_box = letterbox(swap_width, swap_height, aspect);
  SDL_SetGPUViewport(pass, &screen_box);
  SDL_BindGPUGraphicsPipeline(pass, s.post_pipeline);
  const bool has_bloom = hd && bloom_strength > 0.0f;
  const SDL_GPUTextureSamplerBinding layers[] = {
      {s.scene_color, hd ? s.linear_sampler : s.sampler},
      {s.scene_depth, s.sampler},
      {has_bloom ? s.bloom_half_a : s.scene_color, s.linear_sampler},
      {has_bloom ? s.bloom_quarter_a : s.scene_color, s.linear_sampler},
  };
  SDL_BindGPUFragmentSamplers(pass, 0, layers, 4);
  const float effects[] = {bloom_strength, bounded(lighting.dof, 10.0f),
                           bounded(lighting.tilt_shift, 1.0f), hd ? std::max(view_proj.m[15], 0.001f) : 0.0f,
                           sun[0], sun[1], sun[2], sun[3]};
  SDL_PushGPUFragmentUniformData(cmd, 0, effects, sizeof(effects));
  SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
  bool overlay_bound = false;
  for(std::size_t i = 0; i < draws.size(); ++i) {
    const auto& draw = draws[i];
    if(!draw.overlay) continue;
    if(!overlay_bound) {
      overlay_bound = true;
      SDL_BindGPUGraphicsPipeline(pass, s.overlay_pipeline);
      SDL_BindGPUIndexBuffer(pass, &index_binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
      constexpr Mat4 identity{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
      SDL_PushGPUVertexUniformData(cmd, 0, &identity, sizeof(identity));
    }
    const SDL_GPUBufferBinding vertex_binding{s.vertex_buffer, spans[i].vertex_offset};
    SDL_BindGPUVertexBuffers(pass, 0, &vertex_binding, 1);
    const SDL_GPUTextureSamplerBinding image{s.images[draw.texture].texture, s.sampler};
    SDL_BindGPUFragmentSamplers(pass, 0, &image, 1);
    // Full ambient (1.0) with flags.z=1.0 keeps unattenuated RGB while discarding transparent overlay pixels.
    const float uniforms[12] = {1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    SDL_PushGPUFragmentUniformData(cmd, 0, uniforms, sizeof(uniforms));
    SDL_DrawGPUIndexedPrimitives(pass, spans[i].index_count, 1, spans[i].first_index, 0, 0);
  }
  SDL_EndGPURenderPass(pass);
  if(offscreen) {
    auto* dl_copy = SDL_BeginGPUCopyPass(cmd);
    if(!dl_copy) return cancel("begin offscreen readback pass");
    const SDL_GPUTextureRegion src_reg{s.offscreen_out, 0, 0, 0, 0, 0, s.offscreen_width, s.offscreen_height, 1};
    const SDL_GPUTextureTransferInfo dst_info{s.download, 0, s.offscreen_width, s.offscreen_height};
    SDL_DownloadFromGPUTexture(dl_copy, &src_reg, &dst_info);
    SDL_EndGPUCopyPass(dl_copy);
    auto* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if(!fence) return fail("submit offscreen GPU preview");
    const bool waited = SDL_WaitForGPUFences(s.device, true, &fence, 1);
    SDL_ReleaseGPUFence(s.device, fence);
    if(!waited) return fail("wait for offscreen GPU preview");
    const auto* mapped = static_cast<const std::uint8_t*>(SDL_MapGPUTransferBuffer(s.device, s.download, false));
    if(!mapped) return fail("map offscreen GPU readback");
    const std::size_t bytes = static_cast<std::size_t>(s.offscreen_width) * s.offscreen_height * 4u;
    out_rgba.assign(mapped, mapped + bytes);
    SDL_UnmapGPUTransferBuffer(s.device, s.download);
    return true;
  }
  return SDL_SubmitGPUCommandBuffer(cmd) || fail("submit GPU preview");
}

}  // namespace snes2dhd::renderer
