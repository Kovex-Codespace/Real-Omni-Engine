#include "roe_metal.h"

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

#if !defined(__APPLE__)
// The real probe lives in roe_metal_device.mm (Apple only). Everywhere
// else Metal simply does not exist, which is a normal result, not an error.
MetalDeviceInfo ProbeMetalDevice() { return MetalDeviceInfo{}; }
#endif

} // namespace roe
