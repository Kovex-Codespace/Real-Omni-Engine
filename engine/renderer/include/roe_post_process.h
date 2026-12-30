#pragma once

#include "roe_image.h"
#include "roe_runtime_config.h"

#include <array>
#include <cstddef>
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

// Volumetric fog: a short raymarch through height-attenuated air between
// the camera and the scene depth, with Henyey-Greenstein forward scattering
// toward the key light so light shafts and aerial perspective appear without
// washing the frame white (inscatter is capped by max_opacity and a soft
// intensity curve). Composite order is contact shadows -> GTAO ->
// volumetric fog -> bloom -> ACES, and bloom samples the fogged image.
// Recommended enables volumetric fog instead of height fog so the two
// never stack. Fast Test always forces it off. Shadow occlusion darkens
// the inscatter of samples whose path to the key light is blocked, so
// light shafts break up behind geometry instead of shining through it.
// There is no shadow map yet: the Vulkan composite marches each fog
// sample toward the light through the scene depth buffer (the same
// screen-space basis as contact shadows/GTAO), and the CPU reference
// tests analytic sphere occluders. shadow_strength 0 keeps the legacy
// unoccluded fog exactly.
struct VolumetricFogSettings {
    bool enabled = false;
    std::array<float, 3> color{0.62f, 0.70f, 0.80f};
    float density = 0.02f; // [0, 1]
    float height_falloff = 0.35f; // [0, 10]
    float base_height = 0.0f; // [-10000, 10000]
    float anisotropy = 0.6f; // Henyey-Greenstein g, [-0.9, 0.9]
    float intensity = 0.35f; // inscatter strength, [0, 4]
    float start_distance = 2.0f; // [0, 100000]
    float max_distance = 80.0f; // raymarch far limit, [1, 100000]
    float max_opacity = 0.75f; // [0, 1]
    int steps = 16; // raymarch steps, [4, 32]
    // Direction TO the key light, world space (finite, [-1, 1], non-zero).
    std::array<float, 3> light_direction{0.4f, 0.8f, 0.3f};
    // Shadow occlusion of the inscatter: 0 = off (legacy), 1 = fully
    // shadowed samples add no direct inscatter (extinction is unchanged,
    // so shadowed fog still dims what is behind it).
    float shadow_strength = 0.0f; // [0, 1]
    float shadow_length = 12.0f; // march toward the light, world units [0, 1000]
    int shadow_steps = 6; // depth taps per fog sample, [1, 16]
    float shadow_bias = 0.25f; // soft-edge / tolerance width, world units [0, 4]
};

// GTAO: screen-space ambient occlusion from the scene depth buffer. The
// Vulkan composite pass reconstructs world positions from depth and darkens
// contacted surfaces; the CPU helper is an image-space reference for tests.
// Fast Test always forces GTAO off (minimum-spec baseline).
struct GtaoSettings {
    bool enabled = false;
    float radius = 0.5f; // world-space AO radius, [0.01, 10]
    float intensity = 1.0f; // [0, 4]
    float bias = 0.02f; // normal bias, [0, 0.5]
    int samples = 8; // taps per pixel, [1, 32] (shader caps at 16)
};

// Contact shadows: short screen-space shadow at depth discontinuities toward
// the key light, so objects feel grounded. Direction is the key-light
// direction in world space (finite, in [-1, 1] per channel, non-zero).
struct ContactShadowSettings {
    bool enabled = false;
    float strength = 0.6f; // [0, 1]
    float length = 0.35f; // ray length in world units, [0, 4]
    float thickness = 0.08f; // depth-difference tolerance, [0, 1]
    float bias = 0.02f; // [0, 1]
    std::array<float, 3> direction{0.4f, 0.8f, 0.3f};
};

struct PostProcessSettings {
    BloomSettings bloom{};
    HeightFogSettings height_fog{};
    VolumetricFogSettings volumetric_fog{};
    GtaoSettings gtao{};
    ContactShadowSettings contact_shadow{};
};

// Quality profile defaults: Fast Test keeps bloom, GTAO and contact shadows
// off. Recommended enables them with conservative values.
PostProcessSettings DefaultPostProcessSettings(RuntimeProfile profile) noexcept;

// Rejects non-finite and out-of-range values. A disabled effect is still
// validated so broken saved settings cannot be loaded silently.
bool ValidatePostProcessSettings(const PostProcessSettings& settings,
                                 std::string* error = nullptr) noexcept;

// Validates and applies the quality profile. Fast Test forces bloom and GTAO
// off. On failure the output is unchanged and false is returned.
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

// CPU reference for the volumetric fog raymarch (the Vulkan composite
// shader mirrors this math). camera_position and ray_direction are world
// space (direction need not be normalized); distance is the scene depth
// along the ray. Returns the inscattered light to ADD and the transmittance
// to multiply the scene color by: result = scene * transmittance + inscatter.
// Disabled or invalid input returns zero inscatter and transmittance 1.
struct VolumetricFogSample {
    std::array<float, 3> inscatter{0.0f, 0.0f, 0.0f};
    float transmittance = 1.0f;
};
VolumetricFogSample EvaluateVolumetricFog(
    const std::array<float, 3>& camera_position,
    const std::array<float, 3>& ray_direction, float distance,
    const VolumetricFogSettings& settings) noexcept;

// Analytic sphere occluder for the CPU reference shadow occlusion (tests
// and offline renders). The Vulkan composite instead marches the scene
// depth buffer; both reduce a sample's inscatter by
// 1 - shadow_strength * occlusion and leave transmittance unchanged.
struct VolumetricFogOccluder {
    std::array<float, 3> center{0.0f, 0.0f, 0.0f};
    float radius = 0.0f;
};
VolumetricFogSample EvaluateVolumetricFog(
    const std::array<float, 3>& camera_position,
    const std::array<float, 3>& ray_direction, float distance,
    const VolumetricFogSettings& settings,
    const VolumetricFogOccluder* occluders, std::size_t occluder_count) noexcept;

// CPU reference bloom over an RGBA8 image, used for tests and offline image
// passes. Returns immediately without touching pixels when bloom is disabled.
bool ApplyBloomToImage(ImageData& image, const BloomSettings& settings) noexcept;

// CPU reference GTAO over an RGBA8 image. Brightness stands in for nearest
// depth: darker pixels next to brighter (nearer) neighbors are occluded.
// Returns immediately without touching pixels when GTAO is disabled.
bool ApplyGtaoToImage(ImageData& image, const GtaoSettings& settings) noexcept;

// CPU reference contact shadow over an RGBA8 image: a short march along the
// screen-projected light direction darkens pixels near a nearer surface.
// Returns immediately without touching pixels when contact shadows are off.
bool ApplyContactShadowsToImage(ImageData& image,
                                const ContactShadowSettings& settings) noexcept;

// Applies the CPU reference post-process (contact shadow, GTAO, bloom); height
// fog is evaluated per fragment in the renderer shader. Disabled settings
// leave the image unchanged.
bool ApplyPostProcessToImage(ImageData& image,
                             const PostProcessSettings& settings) noexcept;

} // namespace roe
