#include "roe_tonemap.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

void require(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::abort(); }
}

bool near(float a, float b, float eps = 0.001f) { return std::fabs(a - b) <= eps; }

int main() {
    // Curve values (Narkowicz ACES fit, same constants as triangle.frag).
    require(roe::AcesFilm(0.0f) == 0.0f, "black stays black");
    require(near(roe::AcesFilm(0.18f), 0.267f), "middle gray maps to ~0.267");
    require(near(roe::AcesFilm(1.0f), 0.804f), "white maps to ~0.804, not clipped");
    require(near(roe::AcesFilm(4.0f), 0.973f), "bright HDR rolls off toward 1");
    require(roe::AcesFilm(1000.0f) <= 1.0f && roe::AcesFilm(1000.0f) > 0.99f,
            "extreme HDR stays in [0, 1]");
    require(roe::AcesFilm(-1.0f) == 0.0f, "negative input becomes black");
    require(roe::AcesFilm(std::numeric_limits<float>::quiet_NaN()) == 0.0f,
            "NaN input becomes black");
    float previous = -1.0f;
    for (float x : {0.0f, 0.01f, 0.1f, 0.5f, 1.0f, 2.0f, 8.0f, 64.0f}) {
        const float y = roe::AcesFilm(x);
        require(y >= previous && y >= 0.0f && y <= 1.0f, "curve is monotonic in [0, 1]");
        previous = y;
    }

    // Off is an exact passthrough, including HDR values and any exposure.
    const roe::TonemapSettings off{roe::TonemapMode::Off, 4.0f};
    const auto passthrough = roe::ApplyTonemap({0.2f, 1.5f, 0.0f}, off);
    require(passthrough[0] == 0.2f && passthrough[1] == 1.5f && passthrough[2] == 0.0f,
            "off passes colors through unchanged");

    // Exposure multiplies the linear color before the curve.
    const roe::TonemapSettings aces{roe::TonemapMode::Aces, 1.0f};
    const roe::TonemapSettings aces2x{roe::TonemapMode::Aces, 2.0f};
    const auto neutral = roe::ApplyTonemap({0.5f, 0.5f, 0.5f}, aces);
    const auto doubled = roe::ApplyTonemap({0.25f, 0.25f, 0.25f}, aces2x);
    require(near(neutral[0], roe::AcesFilm(0.5f)), "ACES applies per channel");
    require(near(doubled[0], neutral[0]), "exposure 2 on 0.25 equals exposure 1 on 0.5");
    require(roe::ApplyTonemap({0.0f, 0.0f, 0.0f}, aces2x)[0] == 0.0f,
            "exposure cannot lift black");

    // Quality defaults: Fast Test off (cheapest, exact authored colors),
    // other profiles ACES at neutral exposure.
    require(roe::DefaultTonemapSettings(true).mode == roe::TonemapMode::Off,
            "Fast Test defaults to tonemapping off");
    const auto recommended = roe::DefaultTonemapSettings(false);
    require(recommended.mode == roe::TonemapMode::Aces && recommended.exposure == 1.0f,
            "non-Fast-Test defaults to ACES at exposure 1");

    // Invalid settings are rejected.
    require(roe::IsValidTonemapSettings(aces), "valid ACES settings accepted");
    require(roe::IsValidTonemapSettings({roe::TonemapMode::Off, 1.0f}),
            "valid off settings accepted");
    require(!roe::IsValidTonemapSettings({roe::TonemapMode::Aces, 0.0f}),
            "zero exposure rejected");
    require(!roe::IsValidTonemapSettings({roe::TonemapMode::Aces, -1.0f}),
            "negative exposure rejected");
    require(!roe::IsValidTonemapSettings(
                {roe::TonemapMode::Aces, std::numeric_limits<float>::quiet_NaN()}),
            "NaN exposure rejected");
    require(!roe::IsValidTonemapSettings(
                {roe::TonemapMode::Aces, std::numeric_limits<float>::infinity()}),
            "infinite exposure rejected");
    require(!roe::IsValidTonemapSettings(
                {roe::TonemapMode::Aces, roe::kMaxTonemapExposure + 1.0f}),
            "exposure above the cap rejected");
    require(!roe::IsValidTonemapSettings(
                {static_cast<roe::TonemapMode>(7), 1.0f}),
            "unknown tonemap mode rejected");

    std::cout << "Tonemap tests passed. ACES(0.18)=" << roe::AcesFilm(0.18f)
              << " ACES(1)=" << roe::AcesFilm(1.0f)
              << " ACES(4)=" << roe::AcesFilm(4.0f) << '\n';
    return 0;
}
