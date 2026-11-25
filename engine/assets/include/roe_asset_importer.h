#pragma once
#include "roe_scene.h"
#include <cstdint>
#include <string>
#include <vector>
namespace roe {
struct ImportedVertex { Vec3 position{}; Vec3 normal{0.0f,1.0f,0.0f}; float uv_x=0.0f,uv_y=0.0f; };
struct MeshData { std::string name; std::vector<ImportedVertex> vertices; std::vector<std::uint32_t> indices; std::uint32_t material_index=0; bool IsValid() const noexcept; };
struct ModelMaterial { std::string name; float base_color[4]{1,1,1,1}; float metallic=0,roughness=1; std::string base_color_texture; };
struct ModelNode { std::string name; Mat4 local_transform=Mat4::Identity(); std::int32_t parent=-1; std::vector<std::uint32_t> mesh_indices; };
struct ModelAsset { std::string source_path; std::vector<MeshData> meshes; std::vector<ModelMaterial> materials; std::vector<ModelNode> nodes; void Clear() noexcept; bool IsValid() const noexcept; };
struct ImportOptions { bool triangulate=true,generate_normals=true,join_identical_vertices=true,flip_uvs=false; };
struct ImportResult { bool success=false; std::string error; std::uint32_t mesh_count=0,material_count=0,node_count=0; };
ImportResult ImportModel(const std::string& path,ModelAsset& output,const ImportOptions& options={});
} // namespace roe
