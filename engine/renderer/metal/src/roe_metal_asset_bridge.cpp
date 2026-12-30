#include "roe_metal_asset_bridge.h"

#include <map>
#include <memory>
#include <utility>

#include "roe_asset_importer.h"
#include "roe_image.h"
#include "roe_model_scene.h"

namespace roe {
namespace {

// Node world matrix inside the model, same walk as the Vulkan
// viewport (depth-capped so a cyclic parent chain cannot hang).
Mat4 NodeWorldMatrix(const ModelAsset& asset, std::int32_t index,
                     int depth) {
    if (index < 0 || depth > 64 ||
        index >= static_cast<std::int32_t>(asset.nodes.size()))
        return Mat4::Identity();
    const ModelNode& node = asset.nodes[static_cast<std::size_t>(index)];
    if (node.parent < 0) return node.local_transform;
    return NodeWorldMatrix(asset, node.parent, depth + 1) *
           node.local_transform;
}

bool ConvertModel(const ModelAsset& asset, const std::string& source,
                  std::vector<MetalModelMeshDraw>& out,
                  std::string& error) {
    // One geometry per imported mesh, shared by every node using it
    // (copied into each draw; the draw list owns its geometry).
    std::vector<MetalSceneGeometry> geometries(asset.meshes.size());
    for (std::size_t m = 0; m < asset.meshes.size(); ++m) {
        const MeshData& mesh = asset.meshes[m];
        MetalSceneGeometry& geometry = geometries[m];
        geometry.vertices.reserve(mesh.vertices.size());
        for (const ImportedVertex& vertex : mesh.vertices) {
            MetalMeshVertex converted;
            converted.x = vertex.position.x;
            converted.y = vertex.position.y;
            converted.z = vertex.position.z;
            // White vertices: base color and texture apply cleanly,
            // like the Vulkan imported-mesh upload. Face normals are
            // derived in the shader, matching the Vulkan PBR path.
            converted.r = converted.g = converted.b = 1.0f;
            converted.u = vertex.uv_x;
            converted.v = vertex.uv_y;
            geometry.vertices.push_back(converted);
        }
        geometry.indices = mesh.indices;
    }
    for (std::size_t n = 0; n < asset.nodes.size(); ++n) {
        const Mat4 node_world =
            NodeWorldMatrix(asset, static_cast<std::int32_t>(n), 0);
        for (const std::uint32_t mesh_index :
             asset.nodes[n].mesh_indices) {
            if (mesh_index >= geometries.size() ||
                geometries[mesh_index].vertices.empty() ||
                geometries[mesh_index].indices.empty())
                continue;
            MetalModelMeshDraw draw;
            draw.geometry = geometries[mesh_index];
            draw.node_transform = node_world;
            if (mesh_index < asset.meshes.size() &&
                asset.meshes[mesh_index].material_index <
                    asset.materials.size()) {
                const ModelMaterial& material =
                    asset.materials[asset.meshes[mesh_index]
                                        .material_index];
                draw.base_color = {material.base_color[0],
                                   material.base_color[1],
                                   material.base_color[2],
                                   material.base_color[3]};
                draw.metallic = material.metallic;
                draw.roughness = material.roughness;
                if (material.embedded_texture_index >= 0 &&
                    material.embedded_texture_index <
                        static_cast<std::int32_t>(asset.textures.size())) {
                    const ModelTexture& texture =
                        asset.textures[static_cast<std::size_t>(
                            material.embedded_texture_index)];
                    if (texture.IsRawRgba()) {
                        draw.embedded_image.width = texture.width;
                        draw.embedded_image.height = texture.height;
                        draw.embedded_image.pixels = texture.bytes;
                        if (!draw.embedded_image.IsValid())
                            draw.embedded_image.Clear();
                    } else {
                        std::string decode_error;
                        if (!DecodeImageBytes(texture.bytes.data(),
                                              texture.bytes.size(),
                                              draw.embedded_image,
                                              decode_error))
                            draw.embedded_image.Clear();
                    }
                } else if (!material.base_color_texture.empty()) {
                    // Bundled texture next to the model: resolve to a
                    // portable project reference; the scene conversion
                    // loads it under the same containment rules as any
                    // material texture. A reference that escapes the
                    // project is dropped (flat color), never followed.
                    std::string reference;
                    if (ResolveModelTextureReference(
                            source, material.base_color_texture,
                            reference))
                        draw.texture_reference = reference;
                }
            }
            out.push_back(std::move(draw));
        }
    }
    if (out.empty()) {
        error = "model has no drawable meshes";
        return false;
    }
    return true;
}

} // namespace

MetalModelLoader MakeMetalModelLoader() {
    auto cache = std::make_shared<
        std::map<std::string, std::vector<MetalModelMeshDraw>>>();
    return [cache](const std::string& source,
                   const std::string& project_root,
                   std::vector<MetalModelMeshDraw>& out,
                   std::string& error) {
        const std::string key = project_root + "\n" + source;
        const auto cached = cache->find(key);
        if (cached != cache->end()) {
            out = cached->second;
            return true;
        }
        std::string resolved;
        if (!ResolveModelSourcePath(project_root, source, resolved)) {
            error = "cannot resolve under the project (only "
                    "Assets/<name>.glb/.gltf/.fbx)";
            return false;
        }
        ModelAsset asset;
        const ImportResult imported = ImportModel(resolved, asset);
        if (!imported.success || !asset.IsValid()) {
            error = imported.error.empty() ? "import failed"
                                           : imported.error;
            return false;
        }
        if (!ConvertModel(asset, source, out, error)) return false;
        (*cache)[key] = out;
        return true;
    };
}

} // namespace roe
