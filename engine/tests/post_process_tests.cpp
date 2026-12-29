#include "roe_post_process.h"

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
    const roe::PostProcessSettings recommended =
        roe::DefaultPostProcessSettings(roe::RuntimeProfile::Recommended);
    require(recommended.bloom.enabled, "Recommended defaults bloom on");
    require(recommended.height_fog.enabled, "Recommended defaults height fog on");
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
    roe::PostProcessSettings resolved{};
    std::string error;
    require(roe::ResolvePostProcessSettings(requested, roe::RuntimeProfile::FastTest,
                                            resolved, &error),
            "Fast Test settings resolve");
    require(!resolved.bloom.enabled, "Fast Test forcibly disables bloom");
    require(resolved.height_fog.enabled && resolved.height_fog.density ==
                requested.height_fog.density,
            "Fast Test keeps height fog settings when requested");
    require(roe::ResolvePostProcessSettings(requested, roe::RuntimeProfile::Recommended,
                                            resolved, &error),
            "Recommended settings resolve");
    require(resolved.bloom.enabled && resolved.height_fog.enabled,
            "Recommended keeps bloom and height fog enabled");

    // Corrupt input is rejected and the output stays untouched.
    roe::PostProcessSettings broken = requested;
    broken.height_fog.density = 5.0f;
    const roe::PostProcessSettings sentinel = resolved;
    error.clear();
    require(!roe::ResolvePostProcessSettings(broken, roe::RuntimeProfile::Recommended,
                                             resolved, &error) && !error.empty(),
            "out-of-range settings rejected during resolution");
    require(resolved.bloom.enabled == sentinel.bloom.enabled &&
                resolved.height_fog.density == sentinel.height_fog.density,
            "rejected resolution leaves output unchanged");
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

    // Disabled flags also round-trip.
    roe::PostProcessSettings disabled{};
    disabled.bloom.enabled = false;
    disabled.height_fog.enabled = false;
    require(roe::SerializePostProcessSettings(disabled, text, &error) &&
                roe::ParsePostProcessSettings(text, parsed, &error),
            "disabled settings round-trip");
    require(!parsed.bloom.enabled && !parsed.height_fog.enabled,
            "disabled flags stay disabled after round-trip");

    // Partial JSON keeps defaults for absent fields.
    require(roe::ParsePostProcessSettings(
                R"({"bloom": {"enabled": true}})", parsed, &error),
            "partial bloom settings parse");
    require(parsed.bloom.enabled && near(parsed.height_fog.density, 0.015f),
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
        R"({"heightFog": {"color": [0.1, 0.2, 2.0]}})",
        R"({"heightFog": {"color": [0.1, "blue", 0.2]}})",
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

    // Enabled but zero strength is also a no-op for bloom.
    roe::PostProcessSettings zero{};
    zero.bloom.enabled = true;
    zero.bloom.intensity = 0.0f;
    require(roe::ApplyPostProcessToImage(image, zero) && image.pixels == original,
            "zero-intensity bloom leaves image unchanged");

    // Invalid settings are rejected without touching the image.
    roe::PostProcessSettings broken{};
    broken.bloom.enabled = true;
    broken.bloom.radius = NAN;
    require(!roe::ApplyPostProcessToImage(image, broken) && image.pixels == original,
            "invalid settings are rejected without modifying the image");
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

int main() {
    QualityProfileDefaults();
    QualityResolution();
    SettingsRoundTrip();
    CorruptedSettingsRejected();
    DisabledDoesNothing();
    BloomAndHeightFogBehavior();
    std::cout << "All ROE post-process (bloom + height fog) tests passed.\n";
}
