#include "roe_metal.h"

#include <cmath>

namespace roe {

PlatformKind CurrentPlatform() noexcept {
#if defined(__APPLE__)
    return PlatformKind::Apple;
#elif defined(_WIN32)
    return PlatformKind::Windows;
#elif defined(__ANDROID__)
    return PlatformKind::Android;
#elif defined(__EMSCRIPTEN__)
    return PlatformKind::Web;
#elif defined(__linux__)
    return PlatformKind::Linux;
#else
    return PlatformKind::Other;
#endif
}

namespace {
bool IsValidColor(MetalColor color) noexcept {
    const float channels[] = {color.r, color.g, color.b, color.a};
    for (float channel : channels) {
        if (!std::isfinite(channel) || channel < 0.0f || channel > 1.0f) {
            return false;
        }
    }
    return true;
}
} // namespace

bool IsValidMetalFrameRequest(std::uint32_t width, std::uint32_t height,
                              MetalColor clear, MetalColor triangle) noexcept {
    if (width == 0 || height == 0 || width > 4096 || height > 4096) {
        return false;
    }
    return IsValidColor(clear) && IsValidColor(triangle);
}

#if !defined(__APPLE__)
// The real probe and first frame live in roe_metal_device.mm (Apple
// only). Everywhere else Metal simply does not exist, which is a normal
// result, not a crash.
MetalDeviceInfo ProbeMetalDevice() { return MetalDeviceInfo{}; }

MetalFrame RenderMetalFirstFrame(std::uint32_t width, std::uint32_t height,
                                 MetalColor clear, MetalColor triangle) {
    MetalFrame frame{};
    frame.width = width;
    frame.height = height;
    frame.error = IsValidMetalFrameRequest(width, height, clear, triangle)
                      ? "Metal is only available on Apple platforms"
                      : "invalid Metal frame request";
    return frame;
}
#endif

} // namespace roe
