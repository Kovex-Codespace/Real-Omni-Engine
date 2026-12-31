#include "roe_omni_gi_screen.h"

#include <algorithm>
#include <cmath>

namespace roe {
namespace {

bool Finite(float v) noexcept { return std::isfinite(v); }

float Clamp01(float v) noexcept {
    return Finite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
}

} // namespace

std::vector<OmniGiGpuProbe> PackOmniGiProbesForScreen(
    const std::vector<OmniGiProbe>& probes, std::size_t cap) {
    std::vector<OmniGiGpuProbe> packed;
    if (cap == 0 || probes.empty()) return packed;
    const std::size_t count = std::min(probes.size(), cap);
    packed.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        // Stride-sample so the cap covers the whole field, not one corner.
        const std::size_t index = probes.size() <= cap
            ? i
            : (i * probes.size()) / count;
        const OmniGiProbe& probe = probes[index];
        OmniGiGpuProbe gpu{};
        const bool usable = probe.confidence > 0.0f &&
                            Finite(probe.position[0]) &&
                            Finite(probe.position[1]) &&
                            Finite(probe.position[2]);
        gpu.position_confidence = {probe.position[0], probe.position[1],
                                   probe.position[2],
                                   Clamp01(probe.confidence)};
        gpu.color_wall = {std::max(0.0f, probe.color[0]),
                          std::max(0.0f, probe.color[1]),
                          std::max(0.0f, probe.color[2]),
                          std::max(0.0f, probe.wall_distance)};
        gpu.wall_normal_valid = {probe.wall_normal[0], probe.wall_normal[1],
                                 probe.wall_normal[2],
                                 usable ? 1.0f : 0.0f};
        packed.push_back(gpu);
    }
    return packed;
}

OmniGiColor ApplyOmniGiToPixel(const OmniGiColor& base,
                               const OmniGiVec3& world_position,
                               const std::vector<OmniGiProbe>& probes,
                               const OmniGiSettings& settings) noexcept {
    const float tier = OmniGiTierStrengthScale(settings.quality);
    if (tier <= 0.0f || probes.empty()) return base;
    if (!Finite(world_position[0]) || !Finite(world_position[1]) ||
        !Finite(world_position[2]))
        return base;

    // Screen sampling adds a distance window on top of the probe field:
    // a probe farther than 1.5 spacings contributes nothing, so a bright
    // room's far probes cannot light the dark room through normalization
    // (their wall plane is the red wall, not the divider). The shader
    // mirrors this loop over the packed probes.
    // Influence radius is world-fixed (at least 3 units): denser High
    // probes improve quality inside the same radius instead of
    // shrinking it, which would cancel the tier strength gain.
    const float radius = std::max(3.0f, settings.probe_spacing * 1.5f);
    double weight_sum = 0.0;
    std::array<double, 3> color_sum{0.0, 0.0, 0.0};
    double confidence_sum = 0.0;
    for (const OmniGiProbe& probe : probes) {
        if (probe.confidence <= 0.0f) continue;
        const float dx = world_position[0] - probe.position[0];
        const float dy = world_position[1] - probe.position[1];
        const float dz = world_position[2] - probe.position[2];
        const float dist_sq = dx * dx + dy * dy + dz * dz;
        if (dist_sq >= radius * radius) continue;
        const float leak =
            OmniGiLeakFactor(probe, world_position, settings.leak_softness);
        if (leak <= 0.0f) continue;
        const float window = 1.0f - dist_sq / (radius * radius);
        const float weight = window * window * leak *
                             Clamp01(probe.confidence) /
                             (0.25f + dist_sq);
        if (weight <= 0.0f) continue;
        weight_sum += weight;
        for (int c = 0; c < 3; ++c) color_sum[c] += probe.color[c] * weight;
        confidence_sum += Clamp01(probe.confidence) * weight;
    }
    if (weight_sum <= 0.0) return base;
    IndirectLightSample sample{};
    for (int c = 0; c < 3; ++c)
        sample.color[c] = static_cast<float>(color_sum[c] / weight_sum);
    // Coverage: sparse/far probes trust less, a surrounded point trusts
    // fully. This is what fades indirect light out with distance.
    const float coverage =
        Clamp01(static_cast<float>(weight_sum) / 1.5f);
    sample.confidence =
        Clamp01(static_cast<float>(confidence_sum / weight_sum)) * coverage;
    sample.valid = sample.confidence > 0.0f;
    if (!sample.valid) return base;

    // Composite through the shared contract: screen-space layer is empty
    // in this slice, so the probe layer wins by its own confidence and
    // nothing is double-added when syonantetsu's layer joins later.
    const IndirectLightSample mixed = CompositeIndirectLight(
        sample, IndirectLightSample{},
        settings.strength * tier);
    if (!mixed.valid) return base;

    OmniGiColor result = base;
    for (int c = 0; c < 3; ++c) {
        // Surface brightness estimate: a white floor takes the full
        // bounce, a dark surface takes little. The shader mirrors this.
        const float albedo_estimate = Clamp01(base[c]);
        result[c] = base[c] +
                    mixed.color[c] * mixed.confidence * albedo_estimate;
    }
    return result;
}

bool ApplyOmniGiToImage(ImageData& image,
                        const std::vector<OmniGiVec3>& world_positions,
                        const std::vector<OmniGiProbe>& probes,
                        const OmniGiSettings& settings) noexcept {
    if (!image.IsValid()) return false;
    const std::size_t pixel_count =
        static_cast<std::size_t>(image.width) * image.height;
    if (world_positions.size() != pixel_count) return false;
    if (settings.quality == OmniGiQuality::Off || probes.empty())
        return true; // Fast Test guarantee: bit-identical image

    for (std::size_t i = 0; i < pixel_count; ++i) {
        std::uint8_t* pixel = &image.pixels[i * 4];
        const OmniGiColor base{pixel[0] / 255.0f, pixel[1] / 255.0f,
                               pixel[2] / 255.0f};
        const OmniGiColor lit =
            ApplyOmniGiToPixel(base, world_positions[i], probes, settings);
        for (int c = 0; c < 3; ++c) {
            pixel[c] = static_cast<std::uint8_t>(std::lround(
                Clamp01(lit[c]) * 255.0f));
        }
    }
    return true;
}

} // namespace roe
