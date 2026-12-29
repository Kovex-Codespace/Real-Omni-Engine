#include <cmath>
#include <cstdio>
#include <limits>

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

    // First-frame request validation is identical on every platform.
    const MetalColor clear{0.0f, 0.0f, 0.25f, 1.0f};
    const MetalColor triangle{0.0f, 1.0f, 1.0f, 1.0f};
    CHECK(IsValidMetalFrameRequest(64, 64, clear, triangle));
    CHECK(!IsValidMetalFrameRequest(0, 64, clear, triangle));
    CHECK(!IsValidMetalFrameRequest(64, 0, clear, triangle));
    CHECK(!IsValidMetalFrameRequest(4097, 64, clear, triangle));
    MetalColor bad = triangle;
    bad.g = std::numeric_limits<float>::quiet_NaN();
    CHECK(!IsValidMetalFrameRequest(64, 64, clear, bad));
    bad.g = 1.5f;
    CHECK(!IsValidMetalFrameRequest(64, 64, clear, bad));
    const MetalFrame invalid = RenderMetalFirstFrame(0, 64, clear, triangle);
    CHECK(!invalid.rendered);
    CHECK(!invalid.error.empty());
    CHECK(invalid.rgba.empty());

    // The first drawn frame: clear + centered triangle, pixels read
    // back. Where a Metal device exists the center pixel is the
    // triangle color and the corner is the clear color; where none
    // exists the result says so instead of faking pixels.
    const MetalFrame frame = RenderMetalFirstFrame(64, 64, clear, triangle);
    if (info.available) {
        CHECK(frame.rendered);
        CHECK(frame.error.empty());
        CHECK(frame.rgba.size() == 64u * 64u * 4u);
        if (frame.rgba.size() == 64u * 64u * 4u) {
            const std::uint8_t* corner = frame.rgba.data();
            const std::uint8_t* center =
                frame.rgba.data() + (32u * 64u + 32u) * 4u;
            CHECK(std::abs(corner[0] - 0) <= 2);
            CHECK(std::abs(corner[1] - 0) <= 2);
            CHECK(std::abs(corner[2] - 64) <= 2);
            CHECK(std::abs(center[0] - 0) <= 2);
            CHECK(std::abs(center[1] - 255) <= 2);
            CHECK(std::abs(center[2] - 255) <= 2);
        }
        std::printf("roe_metal_tests: first frame rendered on %s\n",
                    info.name.c_str());
    } else {
        CHECK(!frame.rendered);
        CHECK(!frame.error.empty());
        CHECK(frame.rgba.empty());
        std::printf("roe_metal_tests: no Metal device, frame skipped (%s)\n",
                    frame.error.c_str());
    }

    if (failures == 0) std::printf("roe_metal_tests: all passed\n");
    return failures == 0 ? 0 : 1;
}
