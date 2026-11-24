#pragma once

#include <array>
#include <cstdint>

namespace roe {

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
