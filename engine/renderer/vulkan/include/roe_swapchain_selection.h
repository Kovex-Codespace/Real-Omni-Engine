#pragma once

#include <algorithm>
#include <cstdint>

// Pure swapchain choice logic, kept free of Vulkan types so it can be unit
// tested on machines without a display or a Vulkan SDK. The numeric values
// mirror the corresponding VkFormat / VkColorSpaceKHR / VkPresentModeKHR
// enumerators; the backend static_asserts that they still match.
namespace roe::swapchain_selection {

inline constexpr std::uint32_t kFormatUndefined = 0;
inline constexpr std::uint32_t kFormatR8G8B8A8Unorm = 37;
inline constexpr std::uint32_t kFormatR8G8B8A8Srgb = 43;
inline constexpr std::uint32_t kFormatB8G8R8A8Unorm = 44;
inline constexpr std::uint32_t kFormatB8G8R8A8Srgb = 50;
inline constexpr std::uint32_t kColorSpaceSrgbNonlinear = 0;

inline constexpr std::uint32_t kPresentImmediate = 0;
inline constexpr std::uint32_t kPresentMailbox = 1;
inline constexpr std::uint32_t kPresentFifo = 2;
inline constexpr std::uint32_t kPresentFifoRelaxed = 3;

struct SurfaceFormat {
    std::uint32_t format = kFormatUndefined;
    std::uint32_t color_space = kColorSpaceSrgbNonlinear;
};

struct Extent {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

// Prefer an sRGB swapchain so the existing shader colors are presented the
// way they were authored. A single UNDEFINED entry means "any format".
inline SurfaceFormat ChooseSurfaceFormat(const SurfaceFormat* formats,
                                         std::uint32_t count) noexcept {
    if (!formats || count == 0) return {};
    if (count == 1 && formats[0].format == kFormatUndefined)
        return {kFormatB8G8R8A8Srgb, kColorSpaceSrgbNonlinear};
    constexpr std::uint32_t preferred[] = {kFormatB8G8R8A8Srgb, kFormatR8G8B8A8Srgb,
                                           kFormatB8G8R8A8Unorm, kFormatR8G8B8A8Unorm};
    for (const std::uint32_t want : preferred)
        for (std::uint32_t i = 0; i < count; ++i)
            if (formats[i].format == want &&
                formats[i].color_space == kColorSpaceSrgbNonlinear)
                return formats[i];
    return formats[0];
}

// FIFO is vsync: the editor viewport should not spin the GPU on weak PCs.
// FIFO is also the one mode every Vulkan implementation must support, so it
// doubles as the fallback. MAILBOX/IMMEDIATE only if FIFO is missing.
inline std::uint32_t ChoosePresentMode(const std::uint32_t* modes,
                                       std::uint32_t count) noexcept {
    if (!modes || count == 0) return kPresentFifo;
    constexpr std::uint32_t preferred[] = {kPresentFifo, kPresentMailbox,
                                           kPresentFifoRelaxed, kPresentImmediate};
    for (const std::uint32_t want : preferred)
        for (std::uint32_t i = 0; i < count; ++i)
            if (modes[i] == want) return want;
    return modes[0];
}

// A current extent of UINT32_MAX means the surface lets us choose; clamp the
// desired framebuffer size into the supported range. A zero desired size
// (minimized window) stays zero so the caller can pause presentation.
inline Extent ChooseExtent(Extent current, Extent minimum, Extent maximum,
                           Extent desired) noexcept {
    if (current.width != UINT32_MAX && current.height != UINT32_MAX) return current;
    if (desired.width == 0 || desired.height == 0) return {0, 0};
    return {std::clamp(desired.width, minimum.width, maximum.width),
            std::clamp(desired.height, minimum.height, maximum.height)};
}

// One more than the minimum keeps presentation smooth; a maximum of zero
// means there is no upper limit.
inline std::uint32_t ChooseImageCount(std::uint32_t minimum,
                                      std::uint32_t maximum) noexcept {
    std::uint32_t count = minimum + 1;
    if (maximum > 0) count = std::min(count, maximum);
    return count;
}

} // namespace roe::swapchain_selection
