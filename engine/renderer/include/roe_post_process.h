#pragma once

#include "roe_image.h"
#include "roe_runtime_config.h"

#include <array>
#include <string>

namespace roe {

// Bloom: bright pixels bleed a soft glow into neighboring pixels. The
// backend composites a small screen-space blur of pixels above threshold.
// Fast Test always forces bloom off; Recommended may enable it.
struct BloomSettings {
    bool enabled = false;
    float intensity = 0.7f; // [0, 4]
    float threshold = 0.75f; // [0, 1]
    float radius = 6.0f; // blur radius in pixels, [0, 16]
};

// Height fog: distance fog whose density drops with height above base_height.
// The color is in [0, 1] per channel; the shader evaluates the same formula
// as EvaluateHeightFogFactor (no volumetric light shafts).
struct HeightFogSettings {
    bool enabled = false;
    std::array<float, 3> color{0.62f, 0.70f, 0.80f};
    float density = 0.015f; // [0, 1]
    float height_falloff = 0.35f; // [0, 10]
    float base_height = 0.0f; // [-10000, 10000]
    float start_distance = 5.0f; // [0, 100000]
    float max_opacity = 0.8f; // [0, 1]
};

struct PostProcessSettings {
    BloomSettings bloom{};
    HeightFogSettings height_fog{};
};

// Quality profile defaults: Fast Test keeps bloom off and leaves both effects
// off by default. Recommended enables both with conservative values.
PostProcessSettings DefaultPostProcessSettings(RuntimeProfile profile) noexcept;

// Rejects non-finite and out-of-range values. A disabled effect is still
// validated so broken saved settings cannot be loaded silently.
bool ValidatePostProcessSettings(const PostProcessSettings& settings,
                                 std::string* error = nullptr) noexcept;

// Validates and applies the quality profile. Fast Test forces bloom off.
// On failure the output is unchanged and false is returned.
bool ResolvePostProcessSettings(const PostProcessSettings& requested,
                                RuntimeProfile profile,
                                PostProcessSettings& resolved,
                                std::string* error = nullptr) noexcept;

// Stable JSON settings read/write (no third-party JSON dependency).
bool SerializePostProcessSettings(const PostProcessSettings& settings,
                                  std::string& out,
                                  std::string* error = nullptr);
bool ParsePostProcessSettings(const std::string& text,
                              PostProcessSettings& out,
                              std::string* error = nullptr);
bool LoadPostProcessSettingsFile(const std::string& path,
                                 PostProcessSettings& out,
                                 std::string* error = nullptr);
bool SavePostProcessSettingsFile(const std::string& path,
                                 const PostProcessSettings& settings,
                                 std::string* error = nullptr);

// Shared height-fog math: 0 when disabled or no fog reaches the fragment.
// height and distance are in world units.
float EvaluateHeightFogFactor(float height, float distance,
                              const HeightFogSettings& settings) noexcept;

// CPU reference bloom over an RGBA8 image, used for tests and offline image
// passes. Returns immediately without touching pixels when bloom is disabled.
bool ApplyBloomToImage(ImageData& image, const BloomSettings& settings) noexcept;

// Applies the CPU reference post-process (bloom); height fog is evaluated per
// fragment in the renderer shader. Disabled settings leave the image unchanged.
bool ApplyPostProcessToImage(ImageData& image,
                             const PostProcessSettings& settings) noexcept;

} // namespace roe
