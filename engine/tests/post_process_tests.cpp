#include "roe_post_process.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

void require(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::abort(); }
}

bool near(float a, float b, float epsilon = 1e-4f) {
    return std::fabs(a - b) <= epsilon;
}

roe::ImageData MakeImage(std::uint32_t width, std::uint32_t height) {
    roe::ImageData image;
    image.width = width;
    image.height = height;
    image.pixels.assign(static_cast<std::size_t>(width) * height * 4, 20);
    for (std::size_t i = 3; i < image.pixels.size(); i += 4) image.pixels[i] = 255;
    return image;
}

void QualityProfileDefaults() {
    const roe::PostProcessSettings fast =
        roe::DefaultPostProcessSettings(roe::RuntimeProfile::FastTest);
    require(!fast.bloom.enabled, "Fast Test defaults bloom off");
    require(!fast.height_fog.enabled, "Fast Test defaults height fog off");
    require(!fast.volumetric_fog.enabled, "Fast Test defaults volumetric fog off");
    require(!fast.gtao.enabled, "Fast Test defaults GTAO off");
    require(!fast.contact_shadow.enabled, "Fast Test defaults contact shadows off");
    const roe::PostProcessSettings recommended =
        roe::DefaultPostProcessSettings(roe::RuntimeProfile::Recommended);
    require(recommended.bloom.enabled, "Recommended defaults bloom on");
    require(!recommended.height_fog.enabled,
            "Recommended defaults height fog off (volumetric replaces it)");
    require(recommended.volumetric_fog.enabled,
            "Recommended defaults volumetric fog on");
    require(recommended.volumetric_fog.shadow_strength > 0.0f,
            "Recommended defaults volumetric fog shadow occlusion on");
    require(roe::VolumetricFogSettings{}.shadow_strength == 0.0f,
            "volumetric fog shadow occlusion defaults off (legacy look)");
    require(recommended.gtao.enabled, "Recommended defaults GTAO on");
    require(recommended.contact_shadow.enabled,
            "Recommended defaults contact shadows on");
    std::string error;
    require(roe::ValidatePostProcessSettings(fast, &error) && error.empty(),
            "Fast Test defaults are valid");
    require(roe::ValidatePostProcessSettings(recommended, &error) && error.empty(),
            "Recommended defaults are valid");
}

void QualityResolution() {
    roe::PostProcessSettings requested =
        roe::DefaultPostProcessSettings(roe::RuntimeProfile::Recommended);
    requested.bloom.enabled = true;
    requested.height_fog.enabled = true;
    requested.gtao.enabled = true;
    requested.contact_shadow.enabled = true;
    roe::PostProcessSettings resolved{};
    std::string error;
    require(roe::ResolvePostProcessSettings(requested, roe::RuntimeProfile::FastTest,
                                            resolved, &error),
            "Fast Test settings resolve");
    require(!resolved.bloom.enabled, "Fast Test forcibly disables bloom");
    require(!resolved.gtao.enabled, "Fast Test forcibly disables GTAO");
    require(!resolved.contact_shadow.enabled,
            "Fast Test forcibly disables contact shadows");
    require(!resolved.volumetric_fog.enabled,
            "Fast Test forcibly disables volumetric fog");
    require(resolved.height_fog.enabled && resolved.height_fog.density ==
                requested.height_fog.density,
            "Fast Test keeps height fog settings when requested");
    require(roe::ResolvePostProcessSettings(requested, roe::RuntimeProfile::Recommended,
                                            resolved, &error),
            "Recommended settings resolve");
    require(resolved.bloom.enabled && resolved.height_fog.enabled &&
                resolved.gtao.enabled && resolved.contact_shadow.enabled,
            "Recommended keeps bloom, fog, GTAO and contact shadows enabled");

    // Corrupt input is rejected and the output stays untouched.
    roe::PostProcessSettings broken = requested;
    broken.height_fog.density = 5.0f;
    const roe::PostProcessSettings sentinel = resolved;
    error.clear();
    require(!roe::ResolvePostProcessSettings(broken, roe::RuntimeProfile::Recommended,
                                             resolved, &error) && !error.empty(),
            "out-of-range settings rejected during resolution");
    require(resolved.bloom.enabled == sentinel.bloom.enabled &&
                resolved.height_fog.density == sentinel.height_fog.density &&
                resolved.gtao.enabled == sentinel.gtao.enabled,
            "rejected resolution leaves output unchanged");
    broken = requested;
    broken.gtao.samples = 0;
    require(!roe::ResolvePostProcessSettings(broken, roe::RuntimeProfile::FastTest,
                                             resolved, &error) && !error.empty(),
            "invalid GTAO samples rejected during resolution");
    broken = requested;
    broken.contact_shadow.direction = {0.0f, 0.0f, 0.0f};
    require(!roe::ResolvePostProcessSettings(broken, roe::RuntimeProfile::FastTest,
                                             resolved, &error) && !error.empty(),
            "zero contact shadow direction rejected during resolution");
}

void SettingsRoundTrip() {
    roe::PostProcessSettings settings{};
    settings.bloom.enabled = true;
    settings.bloom.intensity = 1.25f;
    settings.bloom.threshold = 0.6f;
    settings.bloom.radius = 8.0f;
    settings.height_fog.enabled = true;
    settings.height_fog.color = {0.25f, 0.5f, 0.75f};
    settings.height_fog.density = 0.04f;
    settings.height_fog.height_falloff = 0.8f;
    settings.height_fog.base_height = -2.5f;
    settings.height_fog.start_distance = 12.0f;
    settings.height_fog.max_opacity = 0.65f;
    settings.volumetric_fog.enabled = true;
    settings.volumetric_fog.color = {0.3f, 0.45f, 0.6f};
    settings.volumetric_fog.density = 0.05f;
    settings.volumetric_fog.height_falloff = 0.7f;
    settings.volumetric_fog.base_height = -1.5f;
    settings.volumetric_fog.anisotropy = 0.65f;
    settings.volumetric_fog.intensity = 0.9f;
    settings.volumetric_fog.start_distance = 3.0f;
    settings.volumetric_fog.max_distance = 120.0f;
    settings.volumetric_fog.max_opacity = 0.7f;
    settings.volumetric_fog.steps = 24;
    settings.volumetric_fog.light_direction = {0.2f, 0.9f, 0.1f};
    settings.volumetric_fog.shadow_strength = 0.85f;
    settings.volumetric_fog.shadow_length = 18.0f;
    settings.volumetric_fog.shadow_steps = 8;
    settings.volumetric_fog.shadow_bias = 0.4f;
    settings.gtao.enabled = true;
    settings.gtao.radius = 0.75f;
    settings.gtao.intensity = 1.5f;
    settings.gtao.bias = 0.05f;
    settings.gtao.samples = 12;
    settings.contact_shadow.enabled = true;
    settings.contact_shadow.strength = 0.45f;
    settings.contact_shadow.length = 0.6f;
    settings.contact_shadow.thickness = 0.12f;
    settings.contact_shadow.bias = 0.03f;
    settings.contact_shadow.direction = {-0.5f, 0.7f, 0.2f};
    std::string text, error;
    require(roe::SerializePostProcessSettings(settings, text, &error) && error.empty(),
            "settings serialize");
    roe::PostProcessSettings parsed{};
    require(roe::ParsePostProcessSettings(text, parsed, &error) && error.empty(),
            "serialized settings parse");
    require(parsed.bloom.enabled == settings.bloom.enabled &&
                near(parsed.bloom.intensity, settings.bloom.intensity) &&
                near(parsed.bloom.threshold, settings.bloom.threshold) &&
                near(parsed.bloom.radius, settings.bloom.radius),
            "bloom settings round-trip");
    require(parsed.height_fog.enabled == settings.height_fog.enabled &&
                near(parsed.height_fog.color[0], settings.height_fog.color[0]) &&
                near(parsed.height_fog.color[1], settings.height_fog.color[1]) &&
                near(parsed.height_fog.color[2], settings.height_fog.color[2]) &&
                near(parsed.height_fog.density, settings.height_fog.density) &&
                near(parsed.height_fog.height_falloff, settings.height_fog.height_falloff) &&
                near(parsed.height_fog.base_height, settings.height_fog.base_height) &&
                near(parsed.height_fog.start_distance, settings.height_fog.start_distance) &&
                near(parsed.height_fog.max_opacity, settings.height_fog.max_opacity),
            "height fog settings round-trip");
    require(parsed.volumetric_fog.enabled == settings.volumetric_fog.enabled &&
                near(parsed.volumetric_fog.color[0], settings.volumetric_fog.color[0]) &&
                near(parsed.volumetric_fog.density, settings.volumetric_fog.density) &&
                near(parsed.volumetric_fog.anisotropy,
                     settings.volumetric_fog.anisotropy) &&
                near(parsed.volumetric_fog.intensity,
                     settings.volumetric_fog.intensity) &&
                near(parsed.volumetric_fog.max_distance,
                     settings.volumetric_fog.max_distance) &&
                parsed.volumetric_fog.steps == settings.volumetric_fog.steps &&
                near(parsed.volumetric_fog.light_direction[1],
                     settings.volumetric_fog.light_direction[1]) &&
                near(parsed.volumetric_fog.shadow_strength,
                     settings.volumetric_fog.shadow_strength) &&
                near(parsed.volumetric_fog.shadow_length,
                     settings.volumetric_fog.shadow_length) &&
                parsed.volumetric_fog.shadow_steps ==
                    settings.volumetric_fog.shadow_steps &&
                near(parsed.volumetric_fog.shadow_bias,
                     settings.volumetric_fog.shadow_bias),
            "volumetric fog settings round-trip");
    require(parsed.gtao.enabled == settings.gtao.enabled &&
                near(parsed.gtao.radius, settings.gtao.radius) &&
                near(parsed.gtao.intensity, settings.gtao.intensity) &&
                near(parsed.gtao.bias, settings.gtao.bias) &&
                parsed.gtao.samples == settings.gtao.samples,
            "GTAO settings round-trip");
    require(parsed.contact_shadow.enabled == settings.contact_shadow.enabled &&
                near(parsed.contact_shadow.strength, settings.contact_shadow.strength) &&
                near(parsed.contact_shadow.length, settings.contact_shadow.length) &&
                near(parsed.contact_shadow.thickness, settings.contact_shadow.thickness) &&
                near(parsed.contact_shadow.bias, settings.contact_shadow.bias) &&
                near(parsed.contact_shadow.direction[0], settings.contact_shadow.direction[0]) &&
                near(parsed.contact_shadow.direction[1], settings.contact_shadow.direction[1]) &&
                near(parsed.contact_shadow.direction[2], settings.contact_shadow.direction[2]),
            "contact shadow settings round-trip");

    // Disabled flags also round-trip.
    roe::PostProcessSettings disabled{};
    disabled.bloom.enabled = false;
    disabled.height_fog.enabled = false;
    disabled.gtao.enabled = false;
    disabled.contact_shadow.enabled = false;
    require(roe::SerializePostProcessSettings(disabled, text, &error) &&
                roe::ParsePostProcessSettings(text, parsed, &error),
            "disabled settings round-trip");
    require(!parsed.bloom.enabled && !parsed.height_fog.enabled &&
                !parsed.gtao.enabled && !parsed.contact_shadow.enabled,
            "disabled flags stay disabled after round-trip");

    // Partial JSON keeps defaults for absent fields.
    require(roe::ParsePostProcessSettings(
                R"({"bloom": {"enabled": true}})", parsed, &error),
            "partial bloom settings parse");
    require(parsed.bloom.enabled && near(parsed.height_fog.density, 0.015f) &&
                !parsed.gtao.enabled && !parsed.contact_shadow.enabled,
            "absent fields keep defaults");

    // File save/load uses the same format.
    namespace fs = std::filesystem;
    const fs::path temp = fs::temp_directory_path() / "roe-post-process-tests";
    fs::remove_all(temp);
    fs::create_directories(temp);
    const fs::path path = temp / "post-process.json";
    require(roe::SavePostProcessSettingsFile(path.string(), settings, &error),
            "settings file saves");
    roe::PostProcessSettings loaded{};
    require(roe::LoadPostProcessSettingsFile(path.string(), loaded, &error) &&
                near(loaded.bloom.intensity, settings.bloom.intensity) &&
                near(loaded.height_fog.density, settings.height_fog.density),
            "settings file loads");
    error.clear();
    require(!roe::LoadPostProcessSettingsFile((temp / "missing.json").string(), loaded, &error) &&
                !error.empty(),
            "missing settings file rejected");
    fs::remove_all(temp);
}

void CorruptedSettingsRejected() {
    roe::PostProcessSettings parsed{};
    std::string error;
    const char* bad_documents[] = {
        "not json",
        "[]",
        R"({"bloom": []})",
        R"({"bloom": {"enabled": "yes"}})",
        R"({"bloom": {"intensity": "bright"}})",
        R"({"bloom": {"intensity": -0.5}})",
        R"({"bloom": {"intensity": 1e300}})",
        R"({"bloom": {"threshold": 1.5}})",
        R"({"bloom": {"radius": 20}})",
        R"({"heightFog": 3})",
        R"({"heightFog": {"enabled": 1}})",
        R"({"heightFog": {"density": -0.2}})",
        R"({"heightFog": {"heightFalloff": -1}})",
        R"({"heightFog": {"baseHeight": 1e300}})",
        R"({"heightFog": {"startDistance": -4}})",
        R"({"heightFog": {"maxOpacity": 2}})",
        R"({"heightFog": {"color": [0.1, 0.2]}})",
        R"({"volumetricFog": 3})",
        R"({"volumetricFog": {"density": -0.2}})",
        R"({"volumetricFog": {"anisotropy": 2}})",
        R"({"volumetricFog": {"steps": 100}})",
        R"({"volumetricFog": {"lightDirection": [0, 0, 0]}})",
        R"({"volumetricFog": {"color": [0.1, 0.2]}})",
        R"({"heightFog": {"color": [0.1, 0.2, 2.0]}})",
        R"({"heightFog": {"color": [0.1, "blue", 0.2]}})",
        R"({"gtao": []})",
        R"({"gtao": {"enabled": "yes"}})",
        R"({"gtao": {"radius": 0.0}})",
        R"({"gtao": {"radius": 20}})",
        R"({"gtao": {"intensity": -0.5}})",
        R"({"gtao": {"bias": 1.0}})",
        R"({"gtao": {"samples": 0}})",
        R"({"gtao": {"samples": 64}})",
        R"({"gtao": {"samples": 2.5}})",
        R"({"gtao": {"samples": "many"}})",
        R"({"contactShadows": 3})",
        R"({"contactShadows": {"enabled": 1}})",
        R"({"contactShadows": {"strength": 1.5}})",
        R"({"contactShadows": {"length": -1}})",
        R"({"contactShadows": {"thickness": 2}})",
        R"({"contactShadows": {"bias": -0.1}})",
        R"({"contactShadows": {"direction": [0.1, 0.2]}})",
        R"({"contactShadows": {"direction": [0.0, 0.0, 0.0]}})",
        R"({"contactShadows": {"direction": [0.1, 2.0, 0.2]}})",
        R"({"contactShadows": {"direction": [0.1, "up", 0.2]}})",
        R"({"bloom": {"enabled": true}} trailing)",
    };
    for (const char* document : bad_documents) {
        error.clear();
        require(!roe::ParsePostProcessSettings(document, parsed, &error) && !error.empty(),
                "corrupted post-process settings are rejected");
    }
    // Direct validation rejects non-finite values even when not from JSON.
    roe::PostProcessSettings broken =
        roe::DefaultPostProcessSettings(roe::RuntimeProfile::Recommended);
    broken.bloom.intensity = NAN;
    require(!roe::ValidatePostProcessSettings(broken, &error),
            "NaN bloom intensity rejected");
    broken = roe::DefaultPostProcessSettings(roe::RuntimeProfile::Recommended);
    broken.height_fog.density = INFINITY;
    require(!roe::ValidatePostProcessSettings(broken, &error),
            "infinite fog density rejected");
    broken = roe::DefaultPostProcessSettings(roe::RuntimeProfile::Recommended);
    broken.height_fog.color[1] = -0.1f;
    require(!roe::ValidatePostProcessSettings(broken, &error),
            "out-of-range fog color rejected");
    broken = roe::DefaultPostProcessSettings(roe::RuntimeProfile::Recommended);
    broken.gtao.radius = NAN;
    require(!roe::ValidatePostProcessSettings(broken, &error),
            "NaN GTAO radius rejected");
    broken = roe::DefaultPostProcessSettings(roe::RuntimeProfile::Recommended);
    broken.gtao.samples = 0;
    require(!roe::ValidatePostProcessSettings(broken, &error),
            "out-of-range GTAO samples rejected");
    broken = roe::DefaultPostProcessSettings(roe::RuntimeProfile::Recommended);
    broken.contact_shadow.direction = {0.0f, 0.0f, 0.0f};
    require(!roe::ValidatePostProcessSettings(broken, &error),
            "zero contact shadow direction rejected");
    broken = roe::DefaultPostProcessSettings(roe::RuntimeProfile::Recommended);
    broken.contact_shadow.strength = INFINITY;
    require(!roe::ValidatePostProcessSettings(broken, &error),
            "infinite contact shadow strength rejected");
    std::string text;
    broken = roe::DefaultPostProcessSettings(roe::RuntimeProfile::Recommended);
    broken.bloom.threshold = 2.0f;
    require(!roe::SerializePostProcessSettings(broken, text, &error) && !error.empty(),
            "invalid settings are not serialized");
}

void DisabledDoesNothing() {
    roe::ImageData image = MakeImage(5, 5);
    // One bright center pixel (255, 255, 255).
    const std::size_t center = (2 * 5 + 2) * 4;
    image.pixels[center] = image.pixels[center + 1] = image.pixels[center + 2] = 255;
    const std::vector<std::uint8_t> original = image.pixels;

    roe::PostProcessSettings disabled{};
    disabled.bloom.enabled = false;
    disabled.height_fog.enabled = false;
    std::string error;
    require(roe::ApplyPostProcessToImage(image, disabled),
            "disabled post-process succeeds");
    require(image.pixels == original,
            "disabled bloom/fog leaves image bytes unchanged");
    require(roe::EvaluateHeightFogFactor(0.0f, 100.0f, disabled.height_fog) == 0.0f,
            "disabled height fog contributes zero");
    require(roe::ApplyBloomToImage(image, disabled.bloom) && image.pixels == original,
            "disabled bloom helper leaves image unchanged");
    require(roe::ApplyGtaoToImage(image, disabled.gtao) && image.pixels == original,
            "disabled GTAO helper leaves image unchanged");
    require(roe::ApplyContactShadowsToImage(image, disabled.contact_shadow) &&
                image.pixels == original,
            "disabled contact shadow helper leaves image unchanged");

    // Enabled but zero strength is also a no-op for bloom.
    roe::PostProcessSettings zero{};
    zero.bloom.enabled = true;
    zero.bloom.intensity = 0.0f;
    require(roe::ApplyPostProcessToImage(image, zero) && image.pixels == original,
            "zero-intensity bloom leaves image unchanged");

    // Zero-strength GTAO/contact shadow is also a no-op.
    roe::PostProcessSettings zero_occlusion{};
    zero_occlusion.gtao.enabled = true;
    zero_occlusion.gtao.intensity = 0.0f;
    zero_occlusion.contact_shadow.enabled = true;
    zero_occlusion.contact_shadow.strength = 0.0f;
    require(roe::ApplyPostProcessToImage(image, zero_occlusion) &&
                image.pixels == original,
            "zero-strength GTAO and contact shadows leave image unchanged");

    // Invalid settings are rejected without touching the image.
    roe::PostProcessSettings broken{};
    broken.bloom.enabled = true;
    broken.bloom.radius = NAN;
    require(!roe::ApplyPostProcessToImage(image, broken) && image.pixels == original,
            "invalid settings are rejected without modifying the image");
    broken = {};
    broken.gtao.enabled = true;
    broken.gtao.samples = 0;
    require(!roe::ApplyPostProcessToImage(image, broken) && image.pixels == original,
            "invalid GTAO settings are rejected without modifying the image");
    broken = {};
    broken.contact_shadow.enabled = true;
    broken.contact_shadow.direction = {0.0f, 0.0f, 0.0f};
    require(!roe::ApplyPostProcessToImage(image, broken) && image.pixels == original,
            "invalid contact shadow settings are rejected without modifying the image");
}

void BloomAndHeightFogBehavior() {
    roe::ImageData image = MakeImage(7, 7);
    const std::size_t center = (3 * 7 + 3) * 4;
    image.pixels[center] = image.pixels[center + 1] = image.pixels[center + 2] = 255;
    const std::size_t neighbor = (3 * 7 + 4) * 4;
    const std::vector<std::uint8_t> original = image.pixels;

    roe::PostProcessSettings bloom{};
    bloom.bloom.enabled = true;
    bloom.bloom.intensity = 1.0f;
    bloom.bloom.threshold = 0.5f;
    bloom.bloom.radius = 2.0f;
    require(roe::ApplyPostProcessToImage(image, bloom),
            "enabled bloom applies");
    require(image.pixels[neighbor] > original[neighbor],
            "bloom bleeds bright pixel color into a dark neighbor");
    require(image.pixels[center] >= original[center] &&
                image.pixels[center + 1] >= original[center + 1],
            "bloom keeps bright center at least as bright");
    require(image.pixels[0] >= original[0],
            "bloom adds light rather than darkening");

    // A uniformly dark image below the threshold is unchanged.
    roe::ImageData dark = MakeImage(5, 5);
    const std::vector<std::uint8_t> dark_original = dark.pixels;
    require(roe::ApplyPostProcessToImage(dark, bloom) && dark.pixels == dark_original,
            "pixels below the bloom threshold are unchanged");

    roe::HeightFogSettings fog{};
    fog.enabled = true;
    fog.density = 0.05f;
    fog.height_falloff = 0.5f;
    fog.base_height = 0.0f;
    fog.start_distance = 1.0f;
    fog.max_opacity = 0.8f;
    require(roe::EvaluateHeightFogFactor(0.0f, 10.0f, fog) >
                roe::EvaluateHeightFogFactor(0.0f, 5.0f, fog),
            "height fog increases with distance");
    require(roe::EvaluateHeightFogFactor(0.0f, 50.0f, fog) >
                roe::EvaluateHeightFogFactor(5.0f, 50.0f, fog),
            "height fog is denser near the base height");
    require(roe::EvaluateHeightFogFactor(0.0f, 0.5f, fog) == 0.0f,
            "height fog starts at the configured distance");
    require(roe::EvaluateHeightFogFactor(0.0f, 1e6f, fog) <= fog.max_opacity + 1e-6f,
            "height fog is clamped to max opacity");
    require(roe::EvaluateHeightFogFactor(NAN, 10.0f, fog) == 0.0f,
            "non-finite height contributes no fog");
}

void GtaoAndContactShadowBehavior() {
    // GTAO darkens pixels next to a nearer (brighter) surface.
    roe::ImageData image = MakeImage(7, 7);
    for (std::uint32_t y = 0; y < 7; ++y)
        for (std::uint32_t x = 4; x < 7; ++x) {
            const std::size_t px = (y * 7 + x) * 4;
            image.pixels[px] = image.pixels[px + 1] = image.pixels[px + 2] = 220;
        }
    const std::size_t near_edge = (3 * 7 + 3) * 4;
    const std::vector<std::uint8_t> original = image.pixels;
    roe::GtaoSettings gtao{};
    gtao.enabled = true;
    gtao.radius = 0.5f;
    gtao.intensity = 1.0f;
    gtao.bias = 0.01f;
    gtao.samples = 8;
    require(roe::ApplyGtaoToImage(image, gtao), "enabled GTAO applies");
    require(image.pixels[near_edge] < original[near_edge],
            "GTAO darkens a surface pixel next to a nearer neighbor");
    roe::ImageData uniform = MakeImage(5, 5);
    const std::vector<std::uint8_t> uniform_original = uniform.pixels;
    require(roe::ApplyGtaoToImage(uniform, gtao) && uniform.pixels == uniform_original,
            "GTAO leaves a uniform image unchanged");

    // Contact shadow darkens a receiver near a nearer surface along the light ray.
    roe::ImageData contact_image = MakeImage(7, 7);
    for (std::uint32_t y = 0; y < 7; ++y)
        for (std::uint32_t x = 5; x < 7; ++x) {
            const std::size_t px = (y * 7 + x) * 4;
            contact_image.pixels[px] = contact_image.pixels[px + 1] =
                contact_image.pixels[px + 2] = 220;
        }
    const std::size_t receiver = (3 * 7 + 3) * 4;
    const std::vector<std::uint8_t> contact_original = contact_image.pixels;
    roe::ContactShadowSettings contact{};
    contact.enabled = true;
    contact.strength = 0.8f;
    contact.length = 0.5f;
    contact.thickness = 0.1f;
    contact.bias = 0.01f;
    contact.direction = {1.0f, 0.0f, 0.0f};
    require(roe::ApplyContactShadowsToImage(contact_image, contact),
            "enabled contact shadows apply");
    require(contact_image.pixels[receiver] < contact_original[receiver],
            "contact shadow darkens a receiver toward the nearer surface");
    roe::ImageData uniform_contact = MakeImage(5, 5);
    require(roe::ApplyContactShadowsToImage(uniform_contact, contact) &&
                uniform_contact.pixels == uniform_original,
            "contact shadows leave a uniform image unchanged");
}

void VolumetricFogBehavior() {
    roe::VolumetricFogSettings fog{};
    fog.enabled = true;
    fog.density = 0.04f;
    fog.height_falloff = 0.35f;
    fog.base_height = 0.0f;
    fog.anisotropy = 0.6f;
    fog.intensity = 0.35f;
    fog.start_distance = 2.0f;
    fog.max_distance = 80.0f;
    fog.max_opacity = 0.75f;
    fog.steps = 16;
    fog.light_direction = {0.0f, 0.0f, -1.0f};
    const std::array<float, 3> camera{0.0f, 1.0f, 0.0f};

    roe::VolumetricFogSettings disabled = fog;
    disabled.enabled = false;
    const auto off = roe::EvaluateVolumetricFog(camera, {0, 0, -1}, 40.0f, disabled);
    require(off.transmittance == 1.0f && off.inscatter[0] == 0.0f,
            "disabled volumetric fog is identity");

    // Looking toward the light scatters much more than looking away: shafts.
    const auto toward = roe::EvaluateVolumetricFog(camera, {0, 0, -1}, 40.0f, fog);
    const auto away = roe::EvaluateVolumetricFog(camera, {0, 0, 1}, 40.0f, fog);
    require(toward.inscatter[2] > away.inscatter[2] * 2.0f,
            "volumetric fog forward-scatters toward the light");
    require(toward.transmittance < 1.0f && toward.transmittance >= 0.25f,
            "volumetric fog transmittance respects max opacity");
    // Inscatter is capped: even staring at the light through dense fog the
    // added light stays bounded instead of washing the frame white.
    roe::VolumetricFogSettings dense = fog;
    dense.density = 0.5f;
    const auto dense_sample =
        roe::EvaluateVolumetricFog(camera, {0, 0, -1}, 80.0f, dense);
    require(dense_sample.transmittance >= 0.25f - 1e-6f,
            "dense volumetric fog keeps contrast (opacity cap)");
    require(dense_sample.inscatter[2] < 1.0f,
            "dense volumetric fog inscatter is soft-capped");

    // Higher camera / ray above the fog layer sees thinner air.
    const auto high = roe::EvaluateVolumetricFog({0, 30, 0}, {0, 0, -1}, 40.0f, fog);
    require(high.transmittance > toward.transmittance,
            "volumetric fog thins with height");
    // Longer paths accumulate more fog; before start distance there is none.
    const auto near_sample =
        roe::EvaluateVolumetricFog(camera, {0, 0, -1}, 5.0f, fog);
    require(near_sample.transmittance > toward.transmittance,
            "volumetric fog accumulates with distance");
    const auto before_start =
        roe::EvaluateVolumetricFog(camera, {0, 0, -1}, 1.0f, fog);
    require(before_start.transmittance == 1.0f,
            "volumetric fog starts at the configured distance");
    const auto invalid =
        roe::EvaluateVolumetricFog(camera, {0, 0, 0}, 40.0f, fog);
    require(invalid.transmittance == 1.0f && invalid.inscatter[0] == 0.0f,
            "zero ray direction contributes no volumetric fog");

    // Shadow occlusion: light straight up, a sphere above the fog layer
    // blocks the direct inscatter of samples under it. Extinction
    // (transmittance) must not change.
    roe::VolumetricFogSettings shadowed = fog;
    shadowed.light_direction = {0.0f, 1.0f, 0.0f};
    shadowed.anisotropy = 0.0f;
    shadowed.shadow_strength = 1.0f;
    shadowed.shadow_length = 12.0f;
    shadowed.shadow_steps = 6;
    shadowed.shadow_bias = 0.25f;
    const roe::VolumetricFogOccluder blocker{{0.0f, 6.0f, -20.0f}, 5.0f};
    const auto unoccluded =
        roe::EvaluateVolumetricFog(camera, {0, 0, -1}, 40.0f, shadowed);
    const auto occluded = roe::EvaluateVolumetricFog(
        camera, {0, 0, -1}, 40.0f, shadowed, &blocker, 1);
    require(occluded.inscatter[2] < unoccluded.inscatter[2] * 0.85f,
            "shadow occlusion darkens inscatter behind an occluder");
    require(occluded.inscatter[2] > 0.0f,
            "shadow occlusion keeps some inscatter outside the shadow");
    require(near(occluded.transmittance, unoccluded.transmittance, 1e-6f),
            "shadow occlusion leaves transmittance unchanged");
    // Strength 0 and an occluder away from the light path are legacy.
    roe::VolumetricFogSettings no_shadow = shadowed;
    no_shadow.shadow_strength = 0.0f;
    const auto legacy = roe::EvaluateVolumetricFog(
        camera, {0, 0, -1}, 40.0f, no_shadow, &blocker, 1);
    require(near(legacy.inscatter[2], unoccluded.inscatter[2], 1e-6f),
            "shadow strength 0 reproduces unoccluded fog");
    const roe::VolumetricFogOccluder below{{0.0f, -8.0f, -20.0f}, 5.0f};
    const auto clear = roe::EvaluateVolumetricFog(
        camera, {0, 0, -1}, 40.0f, shadowed, &below, 1);
    require(near(clear.inscatter[2], unoccluded.inscatter[2], 1e-6f),
            "occluder away from the light path does not darken fog");
    // Half strength darkens less than full strength.
    roe::VolumetricFogSettings half = shadowed;
    half.shadow_strength = 0.5f;
    const auto half_occluded = roe::EvaluateVolumetricFog(
        camera, {0, 0, -1}, 40.0f, half, &blocker, 1);
    require(half_occluded.inscatter[2] > occluded.inscatter[2] &&
                half_occluded.inscatter[2] < unoccluded.inscatter[2],
            "shadow strength scales the occlusion");
    // Invalid shadow settings are rejected.
    roe::PostProcessSettings broken{};
    broken.volumetric_fog.shadow_strength = 1.5f;
    std::string error;
    require(!roe::ValidatePostProcessSettings(broken, &error) && !error.empty(),
            "out-of-range shadow strength rejected");
    broken = roe::PostProcessSettings{};
    broken.volumetric_fog.shadow_steps = 0;
    require(!roe::ValidatePostProcessSettings(broken, &error),
            "out-of-range shadow steps rejected");
}

int main() {
    QualityProfileDefaults();
    QualityResolution();
    SettingsRoundTrip();
    CorruptedSettingsRejected();
    DisabledDoesNothing();
    BloomAndHeightFogBehavior();
    GtaoAndContactShadowBehavior();
    VolumetricFogBehavior();
    std::cout << "All ROE post-process (bloom + height fog + volumetric fog + GTAO + contact shadows) tests passed.\n";
}
