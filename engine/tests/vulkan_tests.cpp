#include "roe_vulkan_backend.h"

#include <array>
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
    require(backend.CreateOffscreenTarget(16, 16), "create offscreen image and readback buffer");
    require(backend.TargetWidth() == 16 && backend.TargetHeight() == 16, "target dimensions");
    std::array<std::uint8_t, 4> pixel{};
    require(!backend.ReadPixel(0, 0, pixel), "readback rejected before first clear");
    require(!backend.ClearOffscreenTarget(1.5f, 0, 0), "invalid clear color rejected");
    require(backend.ClearOffscreenTarget(0.25f, 0.5f, 0.75f, 1.0f), "GPU clear submitted");
    require(backend.ReadPixel(8, 8, pixel), "copy image to host and read pixel");
    require(std::abs(static_cast<int>(pixel[0]) - 64) <= 1, "red channel readback");
    require(std::abs(static_cast<int>(pixel[1]) - 128) <= 1, "green channel readback");
    require(std::abs(static_cast<int>(pixel[2]) - 191) <= 1, "blue channel readback");
    require(pixel[3] == 255, "alpha channel readback");
    require(!backend.ReadPixel(16, 0, pixel), "out-of-bounds pixel rejected");
    require(backend.CreateOffscreenTarget(4, 4), "target can be resized");
    require(!backend.ReadPixel(0, 0, pixel), "new target requires a clear before readback");
    require(backend.ClearOffscreenTarget(0, 0, 0, 1), "clear resized target");
    require(backend.ReadPixel(3, 3, pixel), "read resized target");
    require(pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0 && pixel[3] == 255,
            "resized target contents");
    std::cout << "Vulkan off-screen rendering passed on: " << backend.DeviceName() << '\n';
}
