#include "roe_model_scene.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace roe {
namespace {
bool apply_imported_transform(Entity entity, const Mat4& matrix) noexcept {
    auto* transform = entity.LocalTransform();
    if (!transform) return false;

    const auto length = [&matrix](int offset) {
        const float x = matrix.values[offset];
        const float y = matrix.values[offset + 1];
        const float z = matrix.values[offset + 2];
        return std::sqrt(x * x + y * y + z * z);
    };
    const float sx = length(0), sy = length(4), sz = length(8);
    if (!std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(sz) ||
        sx < 1.0e-7f || sy < 1.0e-7f || sz < 1.0e-7f) return false;

    // Assimp matrices are converted to ROE's column-major Mat4 at import time.
    // Extract translation and scale, then recover XYZ Euler angles from the
    // normalized rotation basis (R = Rz * Ry * Rx).
    const float r00 = matrix.values[0] / sx;
    const float r10 = matrix.values[1] / sx;
    const float r20 = matrix.values[2] / sx;
    const float r21 = matrix.values[6] / sy;
    const float r22 = matrix.values[10] / sz;
    const float r01 = matrix.values[4] / sy;
    const float r11 = matrix.values[5] / sy;
    const float r12 = matrix.values[9] / sz;

    constexpr float radians_to_degrees = 57.29577951308232f;
    const float y = std::asin(std::clamp(-r20, -1.0f, 1.0f));
    const float cy = std::cos(y);
    float x = 0.0f, z = 0.0f;
    if (std::abs(cy) > 1.0e-6f) {
        x = std::atan2(r21, r22);
        z = std::atan2(r10, r00);
    } else {
        x = std::atan2(-r12, r11);
    }

    transform->position = {matrix.values[12], matrix.values[13], matrix.values[14]};
    transform->rotation = {x * radians_to_degrees, y * radians_to_degrees, z * radians_to_degrees};
    transform->scale = {sx, sy, sz};
    return std::isfinite(transform->position.x) && std::isfinite(transform->position.y) &&
           std::isfinite(transform->position.z);
}
} // namespace

namespace {
bool has_model_extension(const std::string& source) noexcept {
    const auto dot = source.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= source.size()) return false;
    std::string ext;
    for (std::size_t i = dot + 1; i < source.size(); ++i)
        ext.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(source[i]))));
    return ext == "glb" || ext == "gltf" || ext == "fbx";
}
std::vector<std::string> split_path_components(const std::string& source) {
    std::vector<std::string> parts;
    std::string current;
    for (char c : source) {
        if (c == '/' || c == '\\') {
            if (!current.empty()) { parts.push_back(current); current.clear(); }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty()) parts.push_back(current);
    return parts;
}
} // namespace

bool IsPortableModelSource(const std::string& source) noexcept {
    if (source.empty() || source.find('\0') != std::string::npos) return false;
    if (source.front() == '/' || source.front() == '\\') return false;
    if (source.size() >= 2 && source[1] == ':' &&
        std::isalpha(static_cast<unsigned char>(source[0])))
        return false;
    if (!has_model_extension(source)) return false;
    for (const auto& part : split_path_components(source))
        if (part == "..") return false;
    return true;
}

bool ResolveModelSourcePath(const std::string& project_root, const std::string& source, std::string& out) {
    if (project_root.empty() || !IsPortableModelSource(source)) return false;
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path canonical_root = fs::canonical(fs::path(project_root), ec);
    if (ec || !fs::is_directory(canonical_root, ec)) return false;
    const auto within = [](const fs::path& base, const fs::path& target) {
        auto b = base.begin();
        auto t = target.begin();
        for (; b != base.end(); ++b, ++t) {
            if (t == target.end() || *b != *t) return false;
        }
        return true;
    };
    // Same containment rule as textures: Assets/ itself and the model
    // file must resolve inside the project, so a symlink such as
    // Assets/evil.glb -> /outside/evil.glb cannot smuggle a model in.
    const fs::path canonical_assets = fs::weakly_canonical(canonical_root / "Assets", ec);
    if (ec || !within(canonical_root, canonical_assets) ||
        canonical_assets == canonical_root) {
        return false;
    }
    const auto parts = split_path_components(source);
    fs::path candidate = canonical_root;
    if (parts.size() >= 2 && parts[0] == "Assets") {
        for (const auto& part : parts) candidate /= part;
    } else {
        candidate /= "Assets";
        for (const auto& part : parts) candidate /= part;
    }
    const fs::path canonical_candidate = fs::weakly_canonical(candidate, ec);
    if (ec || !within(canonical_assets, canonical_candidate) ||
        canonical_candidate == canonical_assets) {
        return false;
    }
    // Keep the caller's spelling for the reported path (tests and error
    // messages compare against project/Assets/<name>), but only after
    // containment above has passed.
    fs::path resolved(project_root);
    if (parts.size() >= 2 && parts[0] == "Assets") {
        for (const auto& part : parts) resolved /= part;
    } else {
        resolved /= "Assets";
        for (const auto& part : parts) resolved /= part;
    }
    out = resolved.string();
    return true;
}


bool ResolveModelTextureReference(const std::string& model_source,
                                  const std::string& texture_path,
                                  std::string& out_reference) {
    out_reference.clear();
    if (texture_path.empty() || texture_path.front() == '*' ||
        texture_path.find("://") != std::string::npos ||
        texture_path.rfind("data:", 0) == 0)
        return false;
    if (!IsSupportedTextureExtension(texture_path)) return false;
    std::string portable_error;
    if (!IsPortableTextureReference(texture_path, portable_error)) {
        // ".." segments are handled below by containment, but absolute paths
        // and drive prefixes are never acceptable.
        if (texture_path.front() == '/' || texture_path.front() == '\\' ||
            (texture_path.size() >= 2 && texture_path[1] == ':' &&
             std::isalpha(static_cast<unsigned char>(texture_path[0]))))
            return false;
    }
    // Start from the model file's folder inside Assets/.
    std::vector<std::string> resolved;
    const auto model_parts = split_path_components(model_source);
    if (model_parts.size() >= 2 && model_parts[0] == "Assets") {
        resolved.assign(model_parts.begin(), model_parts.end() - 1);
    } else {
        resolved.push_back("Assets");
        if (model_parts.size() >= 2)
            resolved.insert(resolved.end(), model_parts.begin(), model_parts.end() - 1);
    }
    for (const auto& part : split_path_components(texture_path)) {
        if (part == ".") continue;
        if (part == "..") {
            if (resolved.size() <= 1) return false; // would leave Assets/
            resolved.pop_back();
            continue;
        }
        resolved.push_back(part);
    }
    if (resolved.size() < 2 || resolved[0] != "Assets") return false;
    std::string reference;
    for (std::size_t i = 0; i < resolved.size(); ++i) {
        if (i) reference += '/';
        reference += resolved[i];
    }
    if (!IsPortableTextureReference(reference, portable_error)) return false;
    out_reference = reference;
    return true;
}

ModelSourceResult InstantiateModelFromSource(Scene& scene, const std::string& project_root, const std::string& source, const char* name) {
    ModelSourceResult result;
    std::string resolved;
    if (!ResolveModelSourcePath(project_root, source, resolved)) {
        result.error = "Model source reference is not a portable project asset path: " + source;
        return result;
    }
    ModelAsset asset;
    const auto imported = ImportModel(resolved, asset);
    if (!imported.success) {
        result.error = "Could not import model '" + resolved + "': " + imported.error;
        return result;
    }
    result.resolved_path = resolved;
    auto shared = std::make_shared<const ModelAsset>(std::move(asset));
    auto instantiated = InstantiateModel(scene, shared, name);
    if (!instantiated.success) {
        result.error = instantiated.error;
        return result;
    }
    result.instance = std::move(instantiated.instance);
    for (auto& mesh_entity : result.instance.mesh_entities) {
        const auto* component = mesh_entity.GetComponent<ImportedMeshComponent>();
        auto* material = mesh_entity.GetComponent<Material>();
        if (!component || !material) continue;
        const auto& model_material =
            shared->materials[shared->meshes[component->mesh_index].material_index];
        std::string reference;
        if (model_material.embedded_texture_index < 0 &&
            ResolveModelTextureReference(source, model_material.base_color_texture,
                                         reference)) {
            material->base_color_texture = reference;
        }
    }
    result.success = result.instance.IsValid();
    if (!result.success) result.error = "Instantiated model is invalid.";
    return result;
}

bool ModelInstance::IsValid() const noexcept {
 if(!root.IsValid())return false;
 for(const auto& node:nodes)if(!node.IsValid())return false;
 for(const auto& mesh:mesh_entities)if(!mesh.IsValid())return false;
 return true;
}
ModelInstantiateResult InstantiateModel(Scene& scene,std::shared_ptr<const ModelAsset> asset,const char* name){
 ModelInstantiateResult result;
 if(!asset||!asset->IsValid()){result.error="Cannot instantiate an invalid model asset.";return result;}
 try{
  result.instance.root=scene.CreateEntity(name&&*name?name:"Imported Model");
  result.instance.nodes.reserve(asset->nodes.size());
  for(const auto& source:asset->nodes){
   auto node=scene.CreateEntity(source.name.empty()?"Model Node":source.name.c_str());
   // Register before anything can fail, so cleanup cannot miss it.
   result.instance.nodes.push_back(node);
   if (!apply_imported_transform(node, source.local_transform))
       throw std::runtime_error("Imported node has a singular or invalid transform: " + source.name);
   node.AddComponent<ImportedNodeTransform>(ImportedNodeTransform{source.local_transform});
  }
  for(std::size_t i=0;i<asset->nodes.size();++i){
   const auto parent=asset->nodes[i].parent;
   const bool attached=parent<0?result.instance.nodes[i].SetParent(result.instance.root):
    result.instance.nodes[i].SetParent(result.instance.nodes[static_cast<std::size_t>(parent)]);
   if(!attached)throw std::runtime_error("Failed to construct imported node hierarchy.");
  }
  for(std::size_t i=0;i<asset->nodes.size();++i){
   for(const auto mesh_index:asset->nodes[i].mesh_indices){
    auto mesh=scene.CreateEntity(asset->meshes[mesh_index].name.empty()?"Mesh":asset->meshes[mesh_index].name.c_str());
    result.instance.mesh_entities.push_back(mesh);
    if(!mesh.SetParent(result.instance.nodes[i]))throw std::runtime_error("Failed to attach imported mesh.");
    mesh.AddComponent<ImportedMeshComponent>(ImportedMeshComponent{asset,mesh_index});
    // The model's own material rides on the mesh entity: base color always,
    // external texture reference filled in by InstantiateModelFromSource
    // (embedded textures stay in the asset for the renderer to decode).
    const auto& model_material=asset->materials[asset->meshes[mesh_index].material_index];
    Material material;
    for(int c=0;c<4;++c)
     material.base_color[static_cast<std::size_t>(c)]=
      std::clamp(model_material.base_color[c],0.0f,1.0f);
    material.roughness=std::clamp(model_material.roughness,0.0f,1.0f);
    mesh.AddComponent<Material>(material);
   }
  }
  result.success=result.instance.IsValid();
  if(!result.success)throw std::runtime_error("Imported scene contains invalid entity handles.");
 }catch(const std::exception& error){
  // Nodes/meshes may not be parented under the root yet when a failure
  // hits, so destroying only the root would leave ghosts behind.
  for(auto it=result.instance.mesh_entities.rbegin();it!=result.instance.mesh_entities.rend();++it)
   if(it->IsValid())scene.DestroyEntity(*it);
  for(auto it=result.instance.nodes.rbegin();it!=result.instance.nodes.rend();++it)
   if(it->IsValid())scene.DestroyEntity(*it);
  if(result.instance.root.IsValid())scene.DestroyEntity(result.instance.root);
  result.instance={};result.error=error.what();return result;
 }
 return result;
}
} // namespace roe
