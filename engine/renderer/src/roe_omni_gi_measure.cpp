#include "roe_omni_gi_measure.h"

#include <algorithm>
#include <cmath>

namespace roe {
namespace {

constexpr float kGoldenAngle = 2.39996322972865332f; // pi * (3 - sqrt(5))

float Clamp01(float v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    return std::clamp(v, 0.0f, 1.0f);
}

// Stable per-probe phase so neighbouring probes do not share blind
// spots, while one probe keeps the same directions every update (no
// measurement flicker from resampling).
float ProbePhase(std::size_t probe_index) noexcept {
    std::uint32_t hash = static_cast<std::uint32_t>(probe_index + 1) *
                         2654435761u; // Knuth multiplicative hash
    return static_cast<float>(hash % 6283u) / 1000.0f; // [0, 2pi)
}

} // namespace

std::vector<OmniGiVec3> OmniGiMeasureDirections(std::size_t count,
                                                float phase_radians) {
    std::vector<OmniGiVec3> directions;
    if (count == 0) return directions;
    directions.reserve(count);
    const float cos_phase = std::cos(phase_radians);
    const float sin_phase = std::sin(phase_radians);
    for (std::size_t i = 0; i < count; ++i) {
        // Fibonacci sphere: equal-area bands, golden-angle twist.
        const float y = 1.0f - (static_cast<float>(i) + 0.5f) * 2.0f /
                                   static_cast<float>(count);
        const float radius = std::sqrt(std::max(0.0f, 1.0f - y * y));
        const float theta = kGoldenAngle * static_cast<float>(i);
        const float x = std::cos(theta) * radius;
        const float z = std::sin(theta) * radius;
        directions.push_back({x * cos_phase + z * sin_phase, y,
                              -x * sin_phase + z * cos_phase});
    }
    return directions;
}

OmniGiMeasurement MeasureOmniGiProbe(const OmniGiProbe& probe,
                                     const OmniGiSceneQuery& query,
                                     const OmniGiMeasureSettings& measure,
                                     std::size_t probe_index) {
    OmniGiMeasurement result{};
    if (!query || measure.rays_per_update == 0) return result;
    const float max_distance = std::clamp(measure.max_distance, 0.1f, 1000.0f);
    const auto directions =
        OmniGiMeasureDirections(measure.rays_per_update, ProbePhase(probe_index));

    std::array<double, 3> radiance_sum{0.0, 0.0, 0.0};
    float nearest = max_distance;
    OmniGiVec3 nearest_normal{0.0f, 1.0f, 0.0f};
    for (const OmniGiVec3& direction : directions) {
        const OmniGiRayHit hit = query(probe.position, direction, max_distance);
        ++result.rays_cast;
        if (hit.hit && std::isfinite(hit.distance) && hit.distance > 0.0f &&
            hit.distance <= max_distance) {
            ++result.hits;
            for (int c = 0; c < 3; ++c) {
                radiance_sum[c] += std::max(0.0f, hit.radiance[c]);
            }
            if (hit.distance < nearest) {
                nearest = hit.distance;
                nearest_normal = hit.normal;
            }
        } else {
            for (int c = 0; c < 3; ++c) {
                radiance_sum[c] += std::max(0.0f, measure.environment[c]);
            }
        }
    }

    const double inv_rays = 1.0 / static_cast<double>(result.rays_cast);
    for (int c = 0; c < 3; ++c) {
        result.color[c] = static_cast<float>(radiance_sum[c] * inv_rays);
    }
    result.wall_distance = nearest;
    result.wall_normal = nearest_normal;
    const float hit_fraction =
        static_cast<float>(result.hits) / static_cast<float>(result.rays_cast);
    const float ray_factor =
        1.0f - std::exp(-static_cast<float>(result.rays_cast) / 16.0f);
    result.confidence = Clamp01(ray_factor * (0.5f + 0.5f * hit_fraction));
    result.valid = true;
    return result;
}

void AccumulateOmniGiMeasurement(OmniGiProbe& probe,
                                 const OmniGiMeasurement& measurement,
                                 const OmniGiSettings& settings) noexcept {
    if (!measurement.valid) return;
    const float blend = std::clamp(settings.temporal_blend, 0.01f, 1.0f);
    if (probe.confidence <= 0.0f) {
        probe.color = measurement.color; // first measurement lands fully
        probe.wall_distance = measurement.wall_distance;
        probe.wall_normal = measurement.wall_normal;
        probe.confidence = measurement.confidence;
    } else {
        for (int c = 0; c < 3; ++c) {
            probe.color[c] += (measurement.color[c] - probe.color[c]) * blend;
        }
        if (measurement.wall_distance < probe.wall_distance) {
            // Wall came closer: adopt now, leaking is worse than a pop.
            probe.wall_distance = measurement.wall_distance;
            probe.wall_normal = measurement.wall_normal;
        } else {
            probe.wall_distance +=
                (measurement.wall_distance - probe.wall_distance) * blend;
        }
        probe.confidence +=
            (measurement.confidence - probe.confidence) * blend;
        probe.confidence = Clamp01(probe.confidence);
    }
    probe.age_frames = 0;
}

OmniGiFrameStats MeasureOmniGiFrame(std::vector<OmniGiProbe>& probes,
                                    const OmniGiSceneQuery& query,
                                    const OmniGiSettings& settings,
                                    const OmniGiMeasureSettings& measure,
                                    OmniGiUpdateScheduler& scheduler) {
    OmniGiFrameStats stats{};
    if (settings.quality == OmniGiQuality::Off) return stats;
    const std::vector<std::size_t> selected = scheduler.SelectForFrame(probes);
    for (std::size_t index : selected) {
        const OmniGiMeasurement measurement =
            MeasureOmniGiProbe(probes[index], query, measure, index);
        AccumulateOmniGiMeasurement(probes[index], measurement, settings);
        stats.rays_cast += measurement.rays_cast;
        ++stats.probes_updated;
    }
    return stats;
}

} // namespace roe
