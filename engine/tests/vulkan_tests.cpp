#include "roe_vulkan_backend.h"
#include "roe_camera.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>

void require(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::abort(); }
}

int main() {
    roe::VulkanBackend backend;
    if (!backend.Initialize()) {
        std::cout << "SKIP: no Vulkan 1.2 graphics device is available.\n";
        return 77;
    }
    require(backend.IsInitialized(), "Vulkan backend initialized");
    require(backend.DeviceName()[0] != '\0', "physical device name available");
    require(backend.CreateOffscreenTarget(64, 64), "create offscreen render target");
    require(backend.ClearOffscreenTarget(0.05f, 0.05f, 0.05f, 1.0f), "clear render target");
    std::array<std::uint8_t, 4> pixel{};
    require(backend.ReadPixel(0, 0, pixel), "read background pixel");
    require(pixel[3] == 255, "background alpha");

    const std::array<roe::TriangleVertex, 3> triangle{{
        {-0.8f, -0.8f, 1.0f, 0.0f, 0.0f},
        { 0.8f, -0.8f, 0.0f, 1.0f, 0.0f},
        { 0.0f,  0.8f, 0.0f, 0.0f, 1.0f}
    }};
    require(backend.RenderTriangle(triangle), "submit graphics pipeline triangle draw");
    require(backend.ReadPixel(32, 32, pixel), "read center pixel after triangle draw");
    require(pixel[0] > 10 && pixel[1] > 10 && pixel[2] > 10,
            "triangle center contains interpolated non-background color");
    require(backend.ReadPixel(0, 0, pixel), "read corner after triangle draw");
    require(pixel[0] >= 12 && pixel[0] <= 14 && pixel[1] >= 12 && pixel[1] <= 14 &&
            pixel[2] >= 12 && pixel[2] <= 14, "corner remains clear color");
    const roe::MeshVertex indexed_vertices[4] = {
        {-0.7f, -0.7f, 0.0f, 1.0f, 0.0f, 0.0f},
        { 0.7f, -0.7f, 0.0f, 0.0f, 1.0f, 0.0f},
        { 0.7f,  0.7f, 0.0f, 0.0f, 0.0f, 1.0f},
        {-0.7f,  0.7f, 0.0f, 1.0f, 1.0f, 0.0f}
    };
    const std::uint32_t indexed_indices[6] = {0, 1, 2, 2, 3, 0};
    const auto mesh = backend.CreateMesh(indexed_vertices, 4, indexed_indices, 6);
    require(mesh.IsValid(), "upload persistent indexed mesh to device-local GPU buffers");
    require(backend.RenderIndexedMesh(mesh), "draw indexed mesh with identity transforms");
    require(backend.ReadPixel(32, 32, pixel), "read indexed mesh center");
    require(pixel[0] > 10 || pixel[1] > 10 || pixel[2] > 10, "indexed mesh writes center pixel");

    roe::Camera camera;
    camera.position = {0.0f, 0.0f, 3.0f};
    camera.target = {0.0f, 0.0f, 0.0f};
    roe::Mat4 view{}, projection{};
    require(camera.ViewMatrix(view), "build camera view matrix");
    require(camera.ProjectionMatrix(1.0f, projection), "build camera projection matrix");
    const roe::Mat4 view_projection = projection * view;
    roe::Mat4 model = roe::Mat4::Identity();
    model.values[12] = 0.25f;
    require(backend.ClearOffscreenTarget(0.05f, 0.05f, 0.05f, 1.0f), "clear before transformed mesh");
    require(backend.RenderIndexedMesh(mesh, view_projection.values, model.values),
            "draw indexed mesh using camera and model matrices");
    require(backend.ReadPixel(37, 32, pixel), "read translated mesh pixel");
    require(pixel[0] > 20 || pixel[1] > 20 || pixel[2] > 20, "camera and model transforms move mesh into expected pixel");
    require(backend.ReadPixel(20, 32, pixel), "read pixel outside translated mesh");
    require(pixel[0] >= 12 && pixel[0] <= 14 && pixel[1] >= 12 && pixel[1] <= 14 &&
            pixel[2] >= 12 && pixel[2] <= 14, "translated mesh leaves original left area clear");
    // Two overlapping meshes are submitted in one pass. The nearer red mesh is
    // drawn first; the farther green mesh must fail the shared depth test.
    const roe::MeshVertex near_vertices[3] = {
        {-0.8f, -0.8f, 0.2f, 1.0f, 0.0f, 0.0f},
        { 0.8f, -0.8f, 0.2f, 1.0f, 0.0f, 0.0f},
        { 0.0f,  0.8f, 0.2f, 1.0f, 0.0f, 0.0f}
    };
    const roe::MeshVertex far_vertices[3] = {
        {-0.8f, -0.8f, 0.8f, 0.0f, 1.0f, 0.0f},
        { 0.8f, -0.8f, 0.8f, 0.0f, 1.0f, 0.0f},
        { 0.0f,  0.8f, 0.8f, 0.0f, 1.0f, 0.0f}
    };
    const std::uint32_t triangle_indices[3] = {0, 1, 2};
    const auto near_mesh = backend.CreateMesh(near_vertices, 3, triangle_indices, 3);
    const auto far_mesh = backend.CreateMesh(far_vertices, 3, triangle_indices, 3);
    require(near_mesh.IsValid() && far_mesh.IsValid(), "upload overlapping depth-test meshes");
    require(backend.ClearOffscreenTarget(0.05f, 0.05f, 0.05f, 1.0f), "clear before multi-mesh pass");
    const roe::MeshDraw draws[2] = {{near_mesh}, {far_mesh}};
    require(backend.RenderIndexedMeshes(draws, 2, roe::Mat4::Identity().values),
            "render multiple indexed meshes in one depth-tested pass");
    require(backend.ReadPixel(32, 32, pixel), "read overlapping mesh pixel");
    require(pixel[0] > pixel[1] && pixel[0] > 20,
            "shared depth buffer keeps nearer mesh when farther mesh is drawn later");
    require(backend.DestroyMesh(near_mesh) && backend.DestroyMesh(far_mesh),
            "release batched mesh resources");

    require(!backend.DestroyMesh({mesh.index, mesh.generation + 1}), "stale mesh handle rejected");
    require(backend.DestroyMesh(mesh), "destroy GPU mesh");
    require(!backend.RenderIndexedMesh(mesh), "destroyed GPU mesh cannot be drawn");
    const auto invalid_mesh = backend.CreateMesh(indexed_vertices, 4, indexed_indices, 5);
    require(!invalid_mesh.IsValid(), "non-triangle index count rejected");

    require(backend.CreateOffscreenTarget(16, 16), "resize target and recreate framebuffer");
    require(backend.ClearOffscreenTarget(0, 0, 0, 1), "clear resized target");
    require(backend.ReadPixel(8, 8, pixel), "read resized target");
    require(pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0 && pixel[3] == 255,
            "resized target pixel contents");
    std::cout << "Vulkan graphics pipeline triangle test passed on: " << backend.DeviceName() << '\n';
}
