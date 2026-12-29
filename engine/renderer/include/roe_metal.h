#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "roe_renderer.h"

namespace roe {

// Metal is essential on Apple platforms: there is no native Vulkan there,
// and Mac must not be abandoned. Decision (v0.8): the shipped Mac/iPhone/
// iPad backend is native Metal. A Vulkan translation layer (MoltenVK) may
// be used only as an interim proof that Mac runs; it is not the backend
// ROE ships, so no translation-layer dependency enters the engine.
//
// Slices so far: backend selection, a real MTLDevice probe, and the
// first drawn frame (offscreen clear + triangle with pixel readback, so
// CI can prove pixels, not just compilation). CAMetalLayer presentation
// to a real window is still to come and is not claimed here.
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

struct MetalColor {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;
};

struct MetalFrame {
    bool rendered = false;  // a frame was drawn and read back
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;  // width*height*4, top row first
    std::string error;               // why not, when rendered is false
};

// Pure request validation, identical on every platform: dimensions in
// [1, 4096], every color channel finite and in [0, 1].
bool IsValidMetalFrameRequest(std::uint32_t width, std::uint32_t height,
                              MetalColor clear, MetalColor triangle) noexcept;

// Draws ROE's first Metal frame offscreen: clear to `clear`, draw one
// centered triangle in `triangle`, read the pixels back. This exercises
// the real command queue, shader library, pipeline, render pass and
// blit on Apple platforms. Elsewhere, or without a Metal device, it
// returns rendered=false with a reason; it never throws or crashes.
// Presentation to a window (CAMetalLayer) is a later slice.
MetalFrame RenderMetalFirstFrame(std::uint32_t width, std::uint32_t height,
                                 MetalColor clear, MetalColor triangle);

} // namespace roe
