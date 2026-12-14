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

enum class PipelineKind { Scene, SceneAdd, SceneSub, Shadow, Post, Overlay };

auto pipeline(SDL_GPUDevice* device, SDL_GPUTextureFormat swapchain_format,
              PipelineKind kind, SDL_GPUTextureFormat stencil_format) -> SDL_GPUGraphicsPipeline* {
  const bool uses_scene_shaders = kind != PipelineKind::Post;
  const bool is_scene_pass = kind == PipelineKind::Scene || kind == PipelineKind::SceneAdd
      || kind == PipelineKind::SceneSub || kind == PipelineKind::Shadow;
  const bool shadow = kind == PipelineKind::Shadow;
  SDL_GPUShader* vert = uses_scene_shaders ? shader(device, shaders::SceneVertex, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1)
                                           : shader(device, shaders::PostVertex, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
  if(!vert) return nullptr;
  SDL_GPUShader* frag = uses_scene_shaders ? shader(device, shaders::SceneFragment, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1)
                                           : shader(device, shaders::PostFragment, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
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
  targets[0].format = is_scene_pass ? ColorFormat : swapchain_format;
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
  SDL_GPUGraphicsPipeline* scene_add_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* scene_sub_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* shadow_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* post_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* overlay_pipeline = nullptr;
  SDL_GPUSampler* sampler = nullptr;
  SDL_GPUBuffer* vertex_buffer = nullptr;
  SDL_GPUBuffer* index_buffer = nullptr;
  SDL_GPUTransferBuffer* upload = nullptr;
  Uint32 vertex_capacity = 0;
  Uint32 index_capacity = 0;
  Uint32 upload_capacity = 0;
  SDL_GPUTexture* scene_color = nullptr;
  SDL_GPUTexture* scene_depth = nullptr;
  SDL_GPUTexture* scene_stencil = nullptr;
  SDL_GPUTextureFormat stencil_format = SDL_GPU_TEXTUREFORMAT_INVALID;
  Uint32 target_width = 0;
  Uint32 target_height = 0;
  std::vector<Image> images;

  ~State() {
    if(!device) return;
    if(window) SDL_ReleaseWindowFromGPUDevice(device, window);
    for(const auto& image : images) SDL_ReleaseGPUTexture(device, image.texture);
    SDL_ReleaseGPUTexture(device, scene_color);
    SDL_ReleaseGPUTexture(device, scene_depth);
    SDL_ReleaseGPUTexture(device, scene_stencil);
    SDL_ReleaseGPUBuffer(device, vertex_buffer);
    SDL_ReleaseGPUBuffer(device, index_buffer);
    SDL_ReleaseGPUTransferBuffer(device, upload);
    SDL_ReleaseGPUSampler(device, sampler);
    SDL_ReleaseGPUGraphicsPipeline(device, overlay_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, post_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, shadow_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, scene_sub_pipeline);
    SDL_ReleaseGPUGraphicsPipeline(device, scene_add_pipeline);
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
    auto* color = make_texture(device, ColorFormat, TargetUsage, width, height);
    if(!color) return false;
    auto* depth = make_texture(device, DepthFormat, TargetUsage, width, height);
    if(!depth) {
      SDL_ReleaseGPUTexture(device, color);
      return false;
    }
    auto* stencil = make_texture(device, stencil_format, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, width, height);
    if(!stencil) {
      SDL_ReleaseGPUTexture(device, color);
      SDL_ReleaseGPUTexture(device, depth);
      return false;
    }
    SDL_ReleaseGPUTexture(device, scene_color);
    SDL_ReleaseGPUTexture(device, scene_depth);
    SDL_ReleaseGPUTexture(device, scene_stencil);
    scene_color = color;
    scene_depth = depth;
    scene_stencil = stencil;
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
  if(!SDL_ClaimWindowForGPUDevice(state->device, window)) return fail("claim GPU window");
  state->window = window;
  if(SDL_WindowSupportsGPUPresentMode(state->device, window, SDL_GPU_PRESENTMODE_IMMEDIATE))
    (void)SDL_SetGPUSwapchainParameters(state->device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_IMMEDIATE);
  const auto format = SDL_GetGPUSwapchainTextureFormat(state->device, window);
  state->stencil_format = SDL_GPUTextureSupportsFormat(state->device, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT,
      SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)
      ? SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT : SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
  state->scene_pipeline = pipeline(state->device, format, PipelineKind::Scene, state->stencil_format);
  if(!state->scene_pipeline) return fail("create scene pipeline");
  state->scene_add_pipeline = pipeline(state->device, format, PipelineKind::SceneAdd, state->stencil_format);
  if(!state->scene_add_pipeline) return fail("create additive scene pipeline");
  state->scene_sub_pipeline = pipeline(state->device, format, PipelineKind::SceneSub, state->stencil_format);
  if(!state->scene_sub_pipeline) return fail("create subtractive scene pipeline");
  state->shadow_pipeline = pipeline(state->device, format, PipelineKind::Shadow, state->stencil_format);
  if(!state->shadow_pipeline) return fail("create shadow pipeline");
  state->post_pipeline = pipeline(state->device, format, PipelineKind::Post, state->stencil_format);
  if(!state->post_pipeline) return fail("create post-processing pipeline");
  state->overlay_pipeline = pipeline(state->device, format, PipelineKind::Overlay, state->stencil_format);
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
  state_ = std::move(state);
  return true;
}

bool GpuPresenter::present(std::span<const PreviewTexture> textures, std::span<const PreviewDraw> draws,
                           const Mat4& view_proj, const LightingUniforms& lighting, bool hd, float aspect) {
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
  int width = 0, height = 0;
  if(!SDL_GetWindowSizeInPixels(s.window, &width, &height)) return fail("get drawable size");
  if(width <= 0 || height <= 0) return true;
  const auto scene_box = letterbox(static_cast<Uint32>(width), static_cast<Uint32>(height), aspect);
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
  stencil_target.load_op = SDL_GPU_LOADOP_DONT_CARE;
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
    const SDL_GPUTextureSamplerBinding image{s.images[draw.texture].texture, s.sampler};
    SDL_BindGPUFragmentSamplers(pass, 0, &image, 1);
    const float uniforms[] = {ambient, direction[0], direction[1], direction[2],
        static_cast<float>(draw.sprite_tag), draw.shadow ? 1.0f : 0.0f, hd ? 1.0f : 0.0f, draw.repeat ? 1.0f : 0.0f};
    SDL_PushGPUFragmentUniformData(cmd, 0, uniforms, sizeof(uniforms));
    SDL_DrawGPUIndexedPrimitives(pass, spans[i].index_count, 1, spans[i].first_index, 0, 0);
  }
  SDL_EndGPURenderPass(pass);

  SDL_GPUTexture* swapchain = nullptr;
  Uint32 swap_width = 0, swap_height = 0;
  if(!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, s.window, &swapchain, &swap_width, &swap_height))
    return cancel("acquire GPU swapchain");
  if(!swapchain) return SDL_SubmitGPUCommandBuffer(cmd) || fail("submit minimized GPU preview");
  const auto screen = target(swapchain, false);
  pass = SDL_BeginGPURenderPass(cmd, &screen, 1, nullptr);
  if(!pass) {
    fail("begin GPU presentation pass");
    SDL_SubmitGPUCommandBuffer(cmd);
    return false;
  }
  const auto screen_box = letterbox(swap_width, swap_height, aspect);
  SDL_SetGPUViewport(pass, &screen_box);
  SDL_BindGPUGraphicsPipeline(pass, s.post_pipeline);
  const SDL_GPUTextureSamplerBinding layers[] = {{s.scene_color, s.sampler}, {s.scene_depth, s.sampler}};
  SDL_BindGPUFragmentSamplers(pass, 0, layers, 2);
  const float effects[] = {bounded(lighting.bloom, 10.0f), bounded(lighting.dof, 10.0f),
                           bounded(lighting.tilt_shift, 1.0f), hd ? 1.0f : 0.0f};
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
    const float uniforms[] = {1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    SDL_PushGPUFragmentUniformData(cmd, 0, uniforms, sizeof(uniforms));
    SDL_DrawGPUIndexedPrimitives(pass, spans[i].index_count, 1, spans[i].first_index, 0, 0);
  }
  SDL_EndGPURenderPass(pass);
  return SDL_SubmitGPUCommandBuffer(cmd) || fail("submit GPU preview");
}

}  // namespace snes2dhd::renderer
