#pragma once
#include "roe_asset_importer.h"
#include <memory>
namespace roe {
struct ImportedNodeTransform { Mat4 local_matrix=Mat4::Identity(); };
struct ImportedMeshComponent { std::shared_ptr<const ModelAsset> asset; std::uint32_t mesh_index=0; };
struct ModelInstance {
 Entity root;
 std::vector<Entity> nodes;
 std::vector<Entity> mesh_entities;
 bool IsValid() const noexcept;
};
struct ModelInstantiateResult { bool success=false; std::string error; ModelInstance instance; };
ModelInstantiateResult InstantiateModel(Scene& scene,std::shared_ptr<const ModelAsset> asset,const char* instance_name="Imported Model");
} // namespace roe
