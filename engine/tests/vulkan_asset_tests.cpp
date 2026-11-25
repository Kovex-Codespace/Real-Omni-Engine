#include "roe_vulkan_asset_bridge.h"

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::abort();
    }
}
}

int main() {
    const auto path = std::filesystem::temp_directory_path() / "roe-vulkan-import-test.gltf";
    {
        std::ofstream file(path);
        require(static_cast<bool>(file), "create temporary glTF fixture");
        file << R"({"asset":{"version":"2.0","generator":"ROE Vulkan integration test"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"ImportedTriangle","mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"buffers":[{"uri":"data:application/octet-stream;base64,AAAAvwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAD8AAAAAAAABAAIA","byteLength":42}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36,"target":34962},{"buffer":0,"byteOffset":36,"byteLength":6,"target":34963}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[-0.5,0,0],"max":[0.5,0.5,0]},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
    }

    roe::ModelAsset asset;
    const auto imported = roe::ImportModel(path.string(), asset);
    std::error_code error;
    std::filesystem::remove(path, error);
    require(imported.success && imported.mesh_count == 1, "import GLTF mesh before GPU upload");

    roe::VulkanBackend backend;
    if (!backend.Initialize()) {
        std::cout << "SKIP: no Vulkan 1.2 graphics device is available.\n";
        return 77;
    }
    require(backend.CreateOffscreenTarget(64, 64), "create offscreen target");
    require(backend.ClearOffscreenTarget(0.02f, 0.02f, 0.02f, 1.0f), "clear target");
    const auto gpu_mesh = roe::UploadImportedMesh(backend, asset, 0);
    require(gpu_mesh.IsValid(), "upload imported mesh to persistent Vulkan buffers");
    require(backend.RenderIndexedMesh(gpu_mesh), "render imported GLTF mesh through Vulkan");
    std::array<std::uint8_t, 4> pixel{};
    require(backend.ReadPixel(32, 40, pixel), "read pixel from imported mesh");
    require(pixel[0] > 20 || pixel[1] > 20 || pixel[2] > 20,
            "imported GLTF geometry produces a non-background pixel");
    require(backend.DestroyMesh(gpu_mesh), "release imported GPU mesh");
    require(!roe::UploadImportedMesh(backend, asset, 99).IsValid(),
            "reject out-of-range imported mesh index");

    std::cout << "Imported GLTF to Vulkan GPU rendering test passed on: "
              << backend.DeviceName() << '\n';
}
