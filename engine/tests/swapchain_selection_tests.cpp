#include "roe_swapchain_selection.h"

#include <cstdlib>
#include <iostream>

namespace sel = roe::swapchain_selection;

void require(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::abort(); }
}

int main() {
    // Format: sRGB preferred, UNDEFINED means any, first entry as fallback.
    const sel::SurfaceFormat formats[] = {
        {sel::kFormatR8G8B8A8Unorm, sel::kColorSpaceSrgbNonlinear},
        {sel::kFormatB8G8R8A8Srgb, sel::kColorSpaceSrgbNonlinear},
    };
    require(sel::ChooseSurfaceFormat(formats, 2).format == sel::kFormatB8G8R8A8Srgb,
            "prefer B8G8R8A8 sRGB surface format");
    const sel::SurfaceFormat any[] = {{sel::kFormatUndefined, 0}};
    require(sel::ChooseSurfaceFormat(any, 1).format == sel::kFormatB8G8R8A8Srgb,
            "undefined format means any, choose sRGB");
    const sel::SurfaceFormat odd[] = {{97, 0}, {98, 0}};
    require(sel::ChooseSurfaceFormat(odd, 2).format == 97,
            "unknown formats fall back to the first entry");
    require(sel::ChooseSurfaceFormat(nullptr, 0).format == sel::kFormatUndefined,
            "no formats yields undefined");

    // Present mode: FIFO (vsync) first, guaranteed fallback.
    const std::uint32_t modes[] = {sel::kPresentMailbox, sel::kPresentFifo};
    require(sel::ChoosePresentMode(modes, 2) == sel::kPresentFifo,
            "prefer FIFO present mode");
    const std::uint32_t mailbox_only[] = {sel::kPresentMailbox};
    require(sel::ChoosePresentMode(mailbox_only, 1) == sel::kPresentMailbox,
            "mailbox when FIFO is unavailable");
    require(sel::ChoosePresentMode(nullptr, 0) == sel::kPresentFifo,
            "no modes yields FIFO");

    // Extent: fixed current wins, otherwise clamp, zero stays zero.
    auto extent = sel::ChooseExtent({800, 600}, {1, 1}, {4096, 4096}, {1024, 768});
    require(extent.width == 800 && extent.height == 600, "fixed current extent wins");
    extent = sel::ChooseExtent({UINT32_MAX, UINT32_MAX}, {64, 64}, {1920, 1080},
                               {3840, 32});
    require(extent.width == 1920 && extent.height == 64, "desired extent is clamped");
    extent = sel::ChooseExtent({UINT32_MAX, UINT32_MAX}, {1, 1}, {1920, 1080}, {0, 0});
    require(extent.width == 0 && extent.height == 0, "minimized extent stays zero");

    // Image count: minimum + 1, capped by a non-zero maximum.
    require(sel::ChooseImageCount(2, 0) == 3, "image count is minimum plus one");
    require(sel::ChooseImageCount(2, 2) == 2, "image count respects maximum");
    require(sel::ChooseImageCount(1, 0) == 2, "single minimum still double buffers");

    std::cout << "swapchain selection tests passed\n";
    return 0;
}
