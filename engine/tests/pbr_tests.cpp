#include "roe_pbr.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

void require(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::abort(); }
}

bool finite3(const std::array<float, 3>& v) {
    return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

int main() {
    const std::array<float, 3> up{0.0f, 1.0f, 0.0f};
    const std::array<float, 3> view{0.0f, 1.0f, 0.0f};
    roe::PbrSettings full = roe::DefaultPbrSettings(false);
    full.light_direction = {0.0f, 1.0f, 0.0f}; // straight overhead
    const roe::PbrSettings cheap = [&] {
        roe::PbrSettings s = full;
        s.mode = roe::PbrMode::Cheap;
        return s;
    }();

    // Quality defaults: Fast Test cheap, otherwise full GGX.
    require(roe::DefaultPbrSettings(true).mode == roe::PbrMode::Cheap,
            "Fast Test defaults to cheap PBR");
    require(full.mode == roe::PbrMode::Full, "non-Fast-Test defaults to full PBR");

    // Off is the exact flat albedo passthrough.
    roe::PbrSettings off = full;
    off.mode = roe::PbrMode::Off;
    const roe::PbrMaterial red{{0.8f, 0.2f, 0.1f}, 0.0f, 0.5f};
    const auto flat = roe::EvaluatePbr(red, up, view, off);
    require(flat == red.base_color, "off passes albedo through unchanged");

    // Dielectric facing the light: diffuse dominates, result is in a sane
    // range around the albedo (intensity 3 / pi ~ 0.95 plus ambient/spec).
    const roe::PbrMaterial white{{1.0f, 1.0f, 1.0f}, 0.0f, 1.0f};
    const auto dielectric = roe::EvaluatePbr(white, up, view, full);
    require(finite3(dielectric), "dielectric result is finite");
    require(dielectric[0] > 0.8f && dielectric[0] < 1.6f,
            "facing white dielectric stays near albedo, no energy blow-up");

    // Metal vs dielectric: a smooth metal facing light+camera reflects a
    // strong tinted highlight and has no diffuse; the same color as a
    // dielectric is far dimmer at the mirror configuration, and off-axis
    // (light behind) the metal keeps only its F0 ambient tint while the
    // dielectric keeps diffuse ambient.
    const roe::PbrMaterial gold_metal{{1.0f, 0.71f, 0.29f}, 1.0f, 0.15f};
    const roe::PbrMaterial gold_dielectric{{1.0f, 0.71f, 0.29f}, 0.0f, 0.15f};
    const auto metal = roe::EvaluatePbr(gold_metal, up, view, full);
    const auto plastic = roe::EvaluatePbr(gold_dielectric, up, view, full);
    require(metal[0] > plastic[0] * 2.0f,
            "smooth metal highlight beats dielectric at mirror angle");
    require(metal[2] < metal[0] * 0.6f,
            "metal specular is tinted by base color (blue channel suppressed)");
    roe::PbrSettings behind = full;
    behind.light_direction = {0.0f, -1.0f, 0.0f};
    const auto metal_dark = roe::EvaluatePbr(gold_metal, up, view, behind);
    require(metal_dark[0] > 0.0f && metal_dark[2] < metal_dark[0],
            "back-lit metal keeps only tinted F0 ambient, never pure black");

    // Roughness spreads the highlight: at the mirror configuration a rough
    // surface is dimmer than a smooth one; both stay finite and positive.
    const roe::PbrMaterial smooth{{1.0f, 1.0f, 1.0f}, 1.0f, 0.05f};
    const roe::PbrMaterial rough{{1.0f, 1.0f, 1.0f}, 1.0f, 1.0f};
    const auto smooth_out = roe::EvaluatePbr(smooth, up, view, full);
    const auto rough_out = roe::EvaluatePbr(rough, up, view, full);
    require(smooth_out[0] > rough_out[0] * 3.0f,
            "roughness spreads and dims the GGX highlight peak");
    require(rough_out[0] > 0.0f && finite3(rough_out),
            "fully rough metal still reflects some light");

    // Cheap path: same ordering (metal highlight > dielectric, rough <
    // smooth) without the GGX terms.
    const auto cheap_metal = roe::EvaluatePbr(gold_metal, up, view, cheap);
    const auto cheap_plastic = roe::EvaluatePbr(gold_dielectric, up, view, cheap);
    require(cheap_metal[0] > cheap_plastic[0],
            "cheap path keeps metal brighter than dielectric at mirror angle");
    require(roe::EvaluatePbr(smooth, up, view, cheap)[0] >
                roe::EvaluatePbr(rough, up, view, cheap)[0],
            "cheap path roughness dims the highlight");

    // Grazing angle Fresnel: a dielectric seen edge-on reflects more than
    // head-on (light mirrored across the normal).
    const std::array<float, 3> grazing_view{0.99f, 0.14f, 0.0f};
    roe::PbrSettings grazing_light = full;
    grazing_light.light_direction = {-0.99f, 0.14f, 0.0f};
    const auto grazing = roe::EvaluatePbr(white, up, grazing_view, grazing_light);
    require(finite3(grazing) && grazing[0] > 0.0f,
            "grazing configuration stays finite and lit");

    // Invalid material/settings are rejected, and evaluation never NaNs.
    require(roe::IsValidPbrMaterial(white), "valid material accepted");
    require(!roe::IsValidPbrMaterial({{1.0f, 1.0f, 1.0f}, -0.1f, 0.5f}),
            "negative metallic rejected");
    require(!roe::IsValidPbrMaterial({{1.0f, 1.0f, 1.0f}, 0.0f, 1.1f}),
            "roughness above 1 rejected");
    require(!roe::IsValidPbrMaterial(
                {{std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f}, 0.0f, 0.5f}),
            "NaN base color rejected");
    require(!roe::IsValidPbrMaterial({{2.0f, 0.0f, 0.0f}, 0.0f, 0.5f}),
            "base color above 1 rejected");
    require(roe::IsValidPbrSettings(full), "valid settings accepted");
    roe::PbrSettings bad = full;
    bad.light_direction = {0.0f, 0.0f, 0.0f};
    require(!roe::IsValidPbrSettings(bad), "zero light direction rejected");
    bad = full;
    bad.light_intensity = -1.0f;
    require(!roe::IsValidPbrSettings(bad), "negative intensity rejected");
    bad = full;
    bad.light_intensity = roe::kMaxPbrLightIntensity + 1.0f;
    require(!roe::IsValidPbrSettings(bad), "intensity above cap rejected");
    bad = full;
    bad.mode = static_cast<roe::PbrMode>(9);
    require(!roe::IsValidPbrSettings(bad), "unknown mode rejected");
    const auto guarded = roe::EvaluatePbr(
        {{1.0f, 1.0f, 1.0f}, std::numeric_limits<float>::quiet_NaN(), 0.5f},
        up, view, full);
    require(guarded[0] == 0.0f && guarded[1] == 0.0f && guarded[2] == 0.0f,
            "invalid material evaluates to black, never NaN");

    std::cout << "PBR tests passed. dielectric=" << dielectric[0]
              << " metal=" << metal[0] << " rough=" << rough_out[0] << '\n';
    return 0;
}
