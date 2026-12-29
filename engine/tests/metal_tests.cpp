#include <cstdio>

#include "roe_metal.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);  \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    using namespace roe;

    // Backend selection decision: Apple -> native Metal, else Vulkan.
    CHECK(PreferredRenderBackend(PlatformKind::Apple) == RenderBackend::Metal);
    CHECK(PreferredRenderBackend(PlatformKind::Windows) == RenderBackend::Vulkan);
    CHECK(PreferredRenderBackend(PlatformKind::Linux) == RenderBackend::Vulkan);
    CHECK(PreferredRenderBackend(PlatformKind::Android) == RenderBackend::Vulkan);
    CHECK(PreferredRenderBackend(PlatformKind::Web) == RenderBackend::Vulkan);
    CHECK(PreferredRenderBackend(PlatformKind::Other) == RenderBackend::Vulkan);

    // The probe never crashes and reports consistently. On non-Apple
    // builds Metal does not exist; on Apple CI runners a device may or
    // may not be present, but if one is, its facts must be sane.
    const MetalDeviceInfo info = ProbeMetalDevice();
#if defined(__APPLE__)
    CHECK(CurrentPlatform() == PlatformKind::Apple);
    if (info.available) {
        CHECK(!info.name.empty());
        CHECK(info.max_buffer_length > 0);
    }
#else
    CHECK(!info.available);
    CHECK(info.name.empty());
    CHECK(info.max_buffer_length == 0);
#endif

    if (failures == 0) std::printf("roe_metal_tests: all passed\n");
    return failures == 0 ? 0 : 1;
}
