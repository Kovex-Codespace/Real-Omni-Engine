// Imported GLB/glTF/FBX models as real Metal mesh draws (CPU half;
// presentation still needs a Mac). Mirrors the Vulkan asset bridge
// expectations: real geometry, node transforms, the model's own
// material and embedded texture, editor material override, and an
// honest placeholder cube when a model cannot load.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "roe_metal_asset_bridge.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);  \
            ++failures;                                                 \
        }                                                               \
    } while (0)

namespace {
// Triangle node at (2,3,4), rotated and scaled, no material.
const char* kTriangleGltf =
    R"({"asset":{"version":"2.0","generator":"ROE test"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"TriangleNode","mesh":0,"translation":[2,3,4],"rotation":[0,0,0.70710678,0.70710678],"scale":[2,2,2]}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"buffers":[{"uri":"data:application/octet-stream;base64,AAAAvwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAD8AAAAAAAABAAIA","byteLength":42}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36,"target":34962},{"buffer":0,"byteOffset":36,"byteLength":6,"target":34963}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[-0.5,0,0],"max":[0.5,0.5,0]},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
// Triangle with metallic/roughness material and an embedded 2x2 PNG.
const char* kEmbeddedGltf =
    R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"TexNode","mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"indices":2,"material":0}]}],"materials":[{"name":"Mat","pbrMetallicRoughness":{"baseColorFactor":[0.5,0.25,1,1],"metallicFactor":0.9,"roughnessFactor":0.35,"baseColorTexture":{"index":0}}}],"textures":[{"source":0}],"images":[{"bufferView":3,"mimeType":"image/png","name":"checker"}],"buffers":[{"uri":"data:application/octet-stream;base64,AAAAvwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAABAAIAAACJUE5HDQoaCgAAAA1JSERSAAAAAgAAAAIIBgAAAHK2DSQAAAAYSURBVHicBcEBAQAACMMgbv/OE0TSTcIDPu0F/n/GVa4AAAAASUVORK5CYII=","byteLength":149}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36,"target":34962},{"buffer":0,"byteOffset":36,"byteLength":24,"target":34962},{"buffer":0,"byteOffset":60,"byteLength":6,"target":34963},{"buffer":0,"byteOffset":68,"byteLength":81}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[-0.5,0,0],"max":[0.5,0.5,0]},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},{"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}]})";
} // namespace

int main() {
    using namespace roe;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "roe_metal_asset_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "Assets");
    { std::ofstream f(root / "Assets" / "triangle.gltf"); f << kTriangleGltf; }
    { std::ofstream f(root / "Assets" / "embedded.gltf"); f << kEmbeddedGltf; }

    const std::array<float, 16> identity{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const std::array<float, 3> camera{0.0f, 0.0f, 5.0f};
    const MetalColor clear{0.0f, 0.0f, 0.25f, 1.0f};
    const MetalQualitySettings fast =
        ResolveMetalQuality(RuntimeProfile::FastTest);

    // Real mesh: geometry, node transform, no placeholder warning.
    {
        SceneDocument document;
        SceneDocumentObject object;
        object.name = "Ship";
        object.source = "Assets/triangle.gltf";
        object.position = {1.0f, 0.0f, 0.0f};
        document.objects.push_back(object);
        // Same model again: the loader cache serves the second copy.
        SceneDocumentObject copy = object;
        copy.name = "ShipCopy";
        copy.position = {-1.0f, 0.0f, 0.0f};
        document.objects.push_back(copy);
        Scene scene("MetalAssetTest");
        std::string error;
        const std::vector<Entity> entities =
            InstantiateSceneDocument(scene, document, error);
        CHECK(entities.size() == 2);
        MetalSceneDrawList list = BuildMetalSceneDraws(
            document, entities, root.string(), MakeMetalModelLoader());
        CHECK(list.warnings.empty());
        CHECK(list.draws.size() == 2);
        if (list.draws.size() == 2) {
            CHECK(list.draws[0].vertex_count == 3);  // not a cube (24)
            CHECK(list.draws[0].index_count == 3);
            CHECK(list.draws[0].vertices != nullptr);
            // Object (1,0,0) * node translation (2,3,4).
            CHECK(std::abs(list.draws[0].model[12] - 3.0f) < 0.01f);
            CHECK(std::abs(list.draws[0].model[13] - 3.0f) < 0.01f);
            CHECK(std::abs(list.draws[0].model[14] - 4.0f) < 0.01f);
            CHECK(std::abs(list.draws[1].model[12] - 1.0f) < 0.01f);
            CHECK(IsValidMetalSceneRequest(
                64, 64, clear, list.draws.data(), 2, identity, camera,
                fast));
        }
    }

    // Model material + embedded texture; editor material overrides.
    {
        SceneDocument document;
        SceneDocumentObject object;
        object.name = "Textured";
        object.source = "Assets/embedded.gltf";
        document.objects.push_back(object);
        SceneDocumentObject overridden = object;
        overridden.name = "Overridden";
        overridden.has_material = true;
        overridden.material.base_color = {1.0f, 0.0f, 0.0f, 1.0f};
        overridden.material.roughness = 0.25f;
        document.objects.push_back(overridden);
        Scene scene("MetalAssetMaterialTest");
        std::string error;
        const std::vector<Entity> entities =
            InstantiateSceneDocument(scene, document, error);
        MetalSceneDrawList list = BuildMetalSceneDraws(
            document, entities, root.string(), MakeMetalModelLoader());
        CHECK(list.warnings.empty());
        CHECK(list.draws.size() == 2);
        if (list.draws.size() == 2) {
            CHECK(list.draws[0].base_color[0] == 0.5f);
            CHECK(list.draws[0].base_color[1] == 0.25f);
            CHECK(std::abs(list.draws[0].metallic - 0.9f) < 0.01f);
            CHECK(std::abs(list.draws[0].roughness - 0.35f) < 0.01f);
            CHECK(list.draws[0].texture_width == 2);
            CHECK(list.draws[0].texture_height == 2);
            CHECK(list.draws[0].texture_rgba != nullptr);
            CHECK(list.draws[1].base_color[0] == 1.0f);
            CHECK(list.draws[1].base_color[1] == 0.0f);
            CHECK(list.draws[1].roughness == 0.25f);
            CHECK(list.draws[1].texture_rgba == nullptr);
        }
    }

    // Missing model and OBJ (unsupported by design): placeholder cube
    // plus a warning each, never a crash or a silent skip.
    {
        SceneDocument document;
        SceneDocumentObject missing;
        missing.name = "Missing";
        missing.source = "Assets/missing.glb";
        document.objects.push_back(missing);
        SceneDocumentObject obj;
        obj.name = "Obj";
        obj.source = "Assets/ship.obj";
        document.objects.push_back(obj);
        Scene scene("MetalAssetMissingTest");
        std::string error;
        const std::vector<Entity> entities =
            InstantiateSceneDocument(scene, document, error);
        MetalSceneDrawList list = BuildMetalSceneDraws(
            document, entities, root.string(), MakeMetalModelLoader());
        CHECK(list.draws.size() == 2);
        CHECK(list.warnings.size() == 2);
        if (list.draws.size() == 2) {
            CHECK(list.draws[0].vertex_count == 24);  // placeholder cube
            CHECK(list.draws[1].vertex_count == 24);
        }
    }

    fs::remove_all(root, ec);
    if (failures == 0) std::printf("roe_metal_asset_tests: all passed\n");
    return failures == 0 ? 0 : 1;
}
