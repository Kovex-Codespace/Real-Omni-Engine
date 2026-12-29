#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace roe {

// Final output stage (v0.8 first slice): ACES filmic tonemapping.
//
// The fragment shader (triangle.frag) applies the exact same curve, so this
// header is the CPU reference the tests pin down. Input is the linear HDR
// color produced by shading; output is display-ready [0, 1]. The swapchain's
// sRGB format still performs the linear->sRGB encode afterwards, and the
// off-screen UNORM target stores the tonemapped value directly.
//
// Off is an exact passthrough (no exposure, no clamp), which is what the
// Fast Test / minimum-spec profile uses: tonemapping is a few ALU ops per
// pixel, but Fast Test keeps the cheapest possible output path and the exact
// colors existing content was authored with.
enum class TonemapMode : std::uint8_t { Off, Aces };

struct TonemapSettings {
    TonemapMode mode = TonemapMode::Off;
    // Linear exposure multiplier applied before the curve. 1.0 is neutral.
    float exposure = 1.0f;
};

inline constexpr float kMaxTonemapExposure = 16.0f;

inline bool IsValidTonemapSettings(const TonemapSettings& settings) noexcept {
    if (settings.mode != TonemapMode::Off && settings.mode != TonemapMode::Aces)
        return false;
    return std::isfinite(settings.exposure) && settings.exposure > 0.0f &&
           settings.exposure <= kMaxTonemapExposure;
}

// Quality default: Fast Test (minimum-spec profile) keeps tonemapping off,
// every other profile gets ACES at neutral exposure.
inline constexpr TonemapSettings DefaultTonemapSettings(bool fast_test_profile) noexcept {
    return fast_test_profile ? TonemapSettings{TonemapMode::Off, 1.0f}
                             : TonemapSettings{TonemapMode::Aces, 1.0f};
}

// ACES filmic approximation (Krzysztof Narkowicz's fit of the ACES curve).
// Maps 0 -> 0, 0.18 (middle gray) -> ~0.267, 1.0 -> ~0.804 and rolls bright
// HDR values smoothly toward 1 instead of clipping them flat.
inline float AcesFilm(float x) noexcept {
    if (!(x > 0.0f)) return 0.0f; // negatives and NaN become black
    const float numerator = x * (2.51f * x + 0.03f);
    const float denominator = x * (2.43f * x + 0.59f) + 0.14f;
    return std::clamp(numerator / denominator, 0.0f, 1.0f);
}

inline std::array<float, 3> ApplyTonemap(std::array<float, 3> linear_rgb,
                                         const TonemapSettings& settings) noexcept {
    if (settings.mode == TonemapMode::Off) return linear_rgb;
    return {AcesFilm(linear_rgb[0] * settings.exposure),
            AcesFilm(linear_rgb[1] * settings.exposure),
            AcesFilm(linear_rgb[2] * settings.exposure)};
}

} // namespace roe
