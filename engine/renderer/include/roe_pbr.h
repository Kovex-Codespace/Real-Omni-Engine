#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace roe {

// Metallic/roughness PBR shading (v0.8). The fragment shader
// (triangle.frag) implements the same model, so this header is the CPU
// reference the tests pin down, mirroring roe_tonemap.h.
//
// Model: one white directional light, GGX normal distribution, Schlick-GGX
// geometry, Schlick Fresnel, Lambert diffuse scaled by (1 - metallic) so
// metals have no diffuse lobe and tint their specular by the base color
// (F0 = mix(0.04, albedo, metallic)). A small constant ambient term keeps
// back faces readable until image-based lighting / Omni-GI exist; it is
// split the same way (diffuse ambient for dielectrics, F0-tinted ambient
// for metals) so a metal never goes pure black away from the highlight.
//
// Modes: Off is the exact flat albedo passthrough existing content and
// pixel tests were authored with. Cheap is the Fast Test path: Lambert
// diffuse plus a Blinn-Phong lobe whose exponent comes from roughness, no
// GGX distribution/geometry terms. Full is the GGX model above.
enum class PbrMode : std::uint8_t { Off, Cheap, Full };

struct PbrSettings {
    PbrMode mode = PbrMode::Off;
    // Direction TO the light in world space; normalized before use.
    std::array<float, 3> light_direction{-0.45f, 0.8f, 0.35f};
    // Linear radiance scale of the directional light. The diffuse term
    // divides by pi, so ~3.0 makes a fully facing white dielectric come
    // out near its albedo before ACES.
    float light_intensity = 3.0f;
};

// Constant ambient split described above; same value in triangle.frag.
inline constexpr float kPbrAmbientIntensity = 0.2f;
inline constexpr float kMaxPbrLightIntensity = 16.0f;
// Roughness floor: a perfect mirror (0) makes the GGX lobe a delta
// function; glTF renderers clamp the same way.
inline constexpr float kMinPbrRoughness = 0.04f;

struct PbrMaterial {
    std::array<float, 3> base_color{1.0f, 1.0f, 1.0f}; // linear, [0, 1]
    float metallic = 0.0f;  // [0, 1]
    float roughness = 1.0f; // [0, 1]
};

inline bool IsValidPbrMaterial(const PbrMaterial& material) noexcept {
    for (float channel : material.base_color)
        if (!std::isfinite(channel) || channel < 0.0f || channel > 1.0f)
            return false;
    return std::isfinite(material.metallic) && material.metallic >= 0.0f &&
           material.metallic <= 1.0f && std::isfinite(material.roughness) &&
           material.roughness >= 0.0f && material.roughness <= 1.0f;
}

inline bool IsValidPbrSettings(const PbrSettings& settings) noexcept {
    if (settings.mode != PbrMode::Off && settings.mode != PbrMode::Cheap &&
        settings.mode != PbrMode::Full)
        return false;
    float length_squared = 0.0f;
    for (float component : settings.light_direction) {
        if (!std::isfinite(component)) return false;
        length_squared += component * component;
    }
    if (!(length_squared > 0.0f) || !std::isfinite(length_squared))
        return false;
    return std::isfinite(settings.light_intensity) &&
           settings.light_intensity >= 0.0f &&
           settings.light_intensity <= kMaxPbrLightIntensity;
}

// Quality default: Fast Test (minimum-spec profile) gets the cheap path,
// every other profile gets full GGX. The backend itself still defaults to
// Off until a caller opts in, like tonemapping and post-processing.
inline constexpr PbrSettings DefaultPbrSettings(bool fast_test_profile) noexcept {
    PbrSettings settings{};
    settings.mode = fast_test_profile ? PbrMode::Cheap : PbrMode::Full;
    return settings;
}

namespace pbr_detail {
inline std::array<float, 3> Normalize(std::array<float, 3> v) noexcept {
    const float length =
        std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (!(length > 0.0f) || !std::isfinite(length)) return {0.0f, 1.0f, 0.0f};
    return {v[0] / length, v[1] / length, v[2] / length};
}
inline float Dot(const std::array<float, 3>& a,
                 const std::array<float, 3>& b) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
} // namespace pbr_detail

// Shades one surface point. normal and view_direction (surface -> camera)
// are world space and normalized internally. Invalid material/settings
// return black rather than NaN; callers validate up front and reject, this
// is only a last-resort guard matching AcesFilm's NaN handling.
inline std::array<float, 3> EvaluatePbr(const PbrMaterial& material,
                                        std::array<float, 3> normal,
                                        std::array<float, 3> view_direction,
                                        const PbrSettings& settings) noexcept {
    if (!IsValidPbrMaterial(material) || !IsValidPbrSettings(settings))
        return {0.0f, 0.0f, 0.0f};
    const auto& albedo = material.base_color;
    if (settings.mode == PbrMode::Off) return albedo;

    const auto n = pbr_detail::Normalize(normal);
    const auto v = pbr_detail::Normalize(view_direction);
    const auto l = pbr_detail::Normalize(settings.light_direction);
    const float roughness =
        std::clamp(material.roughness, kMinPbrRoughness, 1.0f);
    const float metallic = material.metallic;

    std::array<float, 3> f0{};
    for (int c = 0; c < 3; ++c)
        f0[c] = 0.04f + (albedo[c] - 0.04f) * metallic;

    // Ambient: dielectric diffuse ambient + metal F0 ambient.
    std::array<float, 3> result{};
    for (int c = 0; c < 3; ++c)
        result[c] = kPbrAmbientIntensity *
                    (albedo[c] * (1.0f - metallic) + f0[c] * metallic);

    const float n_dot_l = pbr_detail::Dot(n, l);
    if (!(n_dot_l > 0.0f)) return result; // light behind the surface

    std::array<float, 3> h = {v[0] + l[0], v[1] + l[1], v[2] + l[2]};
    h = pbr_detail::Normalize(h);
    const float n_dot_v = std::max(pbr_detail::Dot(n, v), 0.0f);
    const float n_dot_h = std::max(pbr_detail::Dot(n, h), 0.0f);
    const float v_dot_h = std::max(pbr_detail::Dot(v, h), 0.0f);

    // Schlick Fresnel.
    const float fresnel_factor = std::pow(1.0f - v_dot_h, 5.0f);
    std::array<float, 3> fresnel{};
    for (int c = 0; c < 3; ++c)
        fresnel[c] = f0[c] + (1.0f - f0[c]) * fresnel_factor;

    constexpr float kPi = 3.14159265358979323846f;
    std::array<float, 3> specular{};
    if (settings.mode == PbrMode::Cheap) {
        // Blinn-Phong lobe; exponent shrinks as roughness grows.
        const float exponent = 2.0f / (roughness * roughness) - 2.0f;
        const float lobe = std::pow(n_dot_h, std::max(exponent, 0.0f));
        // Rough normalization so smooth surfaces peak higher than rough
        // ones, matching the GGX ordering without its cost.
        const float scale = 1.0f / (kPi * (roughness * roughness + 0.02f));
        for (int c = 0; c < 3; ++c) specular[c] = fresnel[c] * lobe * scale;
    } else {
        // GGX distribution.
        const float alpha = roughness * roughness;
        const float alpha2 = alpha * alpha;
        const float denom =
            n_dot_h * n_dot_h * (alpha2 - 1.0f) + 1.0f;
        const float distribution = alpha2 / (kPi * denom * denom);
        // Schlick-GGX geometry (direct-lighting k).
        const float k = (roughness + 1.0f) * (roughness + 1.0f) / 8.0f;
        const auto geometry1 = [k](float n_dot_x) noexcept {
            return n_dot_x / (n_dot_x * (1.0f - k) + k);
        };
        const float geometry = geometry1(n_dot_v) * geometry1(n_dot_l);
        const float denominator =
            4.0f * n_dot_v * n_dot_l + 0.0001f;
        for (int c = 0; c < 3; ++c)
            specular[c] =
                distribution * geometry * fresnel[c] / denominator;
    }

    for (int c = 0; c < 3; ++c) {
        const float kd = (1.0f - fresnel[c]) * (1.0f - metallic);
        const float diffuse = kd * albedo[c] / kPi;
        result[c] += (diffuse + specular[c]) * settings.light_intensity *
                     n_dot_l;
    }
    return result;
}

} // namespace roe
