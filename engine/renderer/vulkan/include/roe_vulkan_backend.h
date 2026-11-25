#pragma once

#include <array>
#include <cstdint>

namespace roe {

struct MeshVertex {
    float x, y, z;
    float r, g, b;
};

struct MeshHandle {
    std::uint32_t index = UINT32_MAX;
    std::uint32_t generation = 0;
    constexpr bool IsValid() const noexcept { return index != UINT32_MAX && generation != 0; }
};

struct MeshDraw {
    MeshHandle mesh{};
    std::array<float, 16> model{
        1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1
    };
};

struct TriangleVertex {
    float x, y;
    float r, g, b;
};

// Optional Vulkan 1.2 off-screen renderer. No window or swapchain yet.
class VulkanBackend {
public:
    VulkanBackend() = default;
    ~VulkanBackend();
    VulkanBackend(const VulkanBackend&) = delete;
    VulkanBackend& operator=(const VulkanBackend&) = delete;
    VulkanBackend(VulkanBackend&&) = delete;
    VulkanBackend& operator=(VulkanBackend&&) = delete;

    bool Initialize() noexcept;
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept;
    const char* DeviceName() const noexcept;

    bool CreateOffscreenTarget(std::uint32_t width, std::uint32_t height) noexcept;
    bool ClearOffscreenTarget(float r, float g, float b, float a = 1.0f) noexcept;
    MeshHandle CreateMesh(const MeshVertex* vertices, std::uint32_t vertex_count,
                          const std::uint32_t* indices, std::uint32_t index_count) noexcept;
    bool DestroyMesh(MeshHandle mesh) noexcept;
    bool RenderIndexedMesh(MeshHandle mesh) noexcept;
    bool RenderIndexedMesh(MeshHandle mesh, const float* view_projection, const float* model) noexcept;
    // Draws all meshes in one render pass so depth testing is shared across the frame.
    bool RenderIndexedMeshes(const MeshDraw* draws, std::uint32_t draw_count,
                             const float* view_projection) noexcept;
    bool RenderTriangle(const std::array<TriangleVertex, 3>& vertices) noexcept;
    bool ReadPixel(std::uint32_t x, std::uint32_t y,
                   std::array<std::uint8_t, 4>& rgba) noexcept;

    std::uint32_t TargetWidth() const noexcept;
    std::uint32_t TargetHeight() const noexcept;

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace roe
