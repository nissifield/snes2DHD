#pragma once

#include <renderer/renderer.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace snes2dhd::renderer {

struct VoxelMesh {
  std::vector<Vertex> vertices;
  std::vector<std::uint32_t> indices;

  bool operator==(const VoxelMesh&) const = default;
};

VoxelMesh extrude_voxel_grid(std::span<const std::uint8_t> opaque_mask,
                             std::uint32_t width,
                             std::uint32_t height,
                             float extrusion_depth = 1.0f);

class VoxelMeshCache {
public:
  explicit VoxelMeshCache(std::size_t max_entries = 256u) noexcept;

  const VoxelMesh& get_or_build(std::string_view tile_hash,
                                std::span<const std::uint8_t> opaque_mask,
                                std::uint32_t width,
                                std::uint32_t height,
                                float extrusion_depth = 1.0f);

  std::size_t size() const noexcept { return entries_.size(); }
  std::size_t hits() const noexcept { return hits_; }
  std::size_t misses() const noexcept { return misses_; }
  void clear() noexcept;

private:
  std::size_t max_entries_ = 256u;
  std::unordered_map<std::string, VoxelMesh> entries_;
  std::deque<std::string> order_;
  std::size_t hits_ = 0u;
  std::size_t misses_ = 0u;
};

}  // namespace snes2dhd::renderer
