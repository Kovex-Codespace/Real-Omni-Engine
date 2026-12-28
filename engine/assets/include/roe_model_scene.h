#pragma once
#include "roe_asset_importer.h"
#include "roe_material.h"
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
// Portable scene-document model references (slice 3, spec v0.4).
// A reference is either "Assets/<name>.glb" or a bare "<name>.glb" (legacy
// documents), resolved under "<project_root>/Assets/". Absolute paths and
// ".." components are rejected, so a saved scene can never escape the
// project folder. Only .glb/.gltf/.fbx are accepted.
struct ModelSourceResult { bool success=false; std::string error; std::string resolved_path; ModelInstance instance; };
bool IsPortableModelSource(const std::string& source) noexcept;
bool ResolveModelSourcePath(const std::string& project_root, const std::string& source, std::string& out);
ModelSourceResult InstantiateModelFromSource(Scene& scene, const std::string& project_root, const std::string& source, const char* instance_name="Imported Model");
} // namespace roe

namespace roe {
// Resolve a model material's external texture reference (as stored in the
// model file, relative to the model) to a portable project reference
// "Assets/<path>". Returns false when the reference is absolute, a URL/data
// URI, an unsupported image format, or would escape the project Assets/
// folder (for example "../secret.png" or "sub/../../secret.png").
bool ResolveModelTextureReference(const std::string& model_source,
                                  const std::string& texture_path,
                                  std::string& out_reference);
} // namespace roe
