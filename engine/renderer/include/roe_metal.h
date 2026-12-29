#pragma once

#include <cstdint>
#include <string>

#include "roe_renderer.h"

namespace roe {

// Metal is essential on Apple platforms: there is no native Vulkan there,
// and Mac must not be abandoned. Decision (v0.8): the shipped Mac/iPhone/
// iPad backend is native Metal. A Vulkan translation layer (MoltenVK) may
// be used only as an interim proof that Mac runs; it is not the backend
// ROE ships, so no translation-layer dependency enters the engine.
//
// This first slice is the foundation: backend selection plus a real
// MTLDevice probe on Apple platforms. Rendering through Metal (command
// queue, pipelines, swapchain/CAMetalLayer) is the next slice and is not
// claimed here.
enum class PlatformKind : std::uint8_t { Apple, Windows, Linux, Android, Web, Other };

// Pure selection, testable on every platform: Apple -> Metal, else Vulkan
// (DirectX is not planned; Windows uses Vulkan).
constexpr RenderBackend PreferredRenderBackend(PlatformKind platform) noexcept {
    return platform == PlatformKind::Apple ? RenderBackend::Metal
                                            : RenderBackend::Vulkan;
}

// The platform this binary was built for.
PlatformKind CurrentPlatform() noexcept;

struct MetalDeviceInfo {
    bool available = false;        // a usable MTLDevice was found
    std::string name;              // device name when available
    bool unified_memory = false;   // Apple-silicon style unified memory
    std::uint64_t max_buffer_length = 0;
};

// On Apple platforms this creates the system default MTLDevice and reads
// its properties. Elsewhere (and on Apple hardware/VMs without a Metal
// device) it returns available=false; it never throws or crashes.
MetalDeviceInfo ProbeMetalDevice();

} // namespace roe
