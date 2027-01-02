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
    // Direction-weighted radiance sum for the gradient estimate:
    // gradient[axis] = 2 * mean(radiance * direction[axis]) is the
    // first-order spherical-harmonic fit of the incoming light, so a
    // surface facing the bright side receives more than one facing
    // away, and a uniform environment gives exactly zero gradient.
    std::array<std::array<double, 3>, 3> directional_sum{};
    float nearest = max_distance;
    OmniGiVec3 nearest_normal{0.0f, 1.0f, 0.0f};
    result.wall_distances.fill(max_distance);
    struct HitRecord {
        OmniGiVec3 direction;
        OmniGiVec3 point; // relative to the probe
        OmniGiVec3 normal;
        float distance;
    };
    std::vector<HitRecord> hit_records;
    hit_records.reserve(directions.size());
    for (const OmniGiVec3& direction : directions) {
        const OmniGiRayHit hit = query(probe.position, direction, max_distance);
        ++result.rays_cast;
        OmniGiColor radiance = measure.environment;
        if (hit.hit && std::isfinite(hit.distance) && hit.distance > 0.0f &&
            hit.distance <= max_distance) {
            ++result.hits;
            radiance = hit.radiance;
            if (hit.distance < nearest) {
                nearest = hit.distance;
                nearest_normal = hit.normal;
            }
            hit_records.push_back(
                {direction,
                 {direction[0] * hit.distance,
                  direction[1] * hit.distance,
                  direction[2] * hit.distance},
                 hit.normal, hit.distance});
        }
        for (int c = 0; c < 3; ++c) {
            const float value = std::max(0.0f, radiance[c]);
            radiance_sum[c] += value;
            for (int axis = 0; axis < 3; ++axis)
                directional_sum[axis][c] += value * direction[axis];
        }
    }

    // Per-axis wall planes: a hit counts toward the wall in direction
    // s*axis only when its surface faces back along that axis (normal
    // mostly -s*axis), so the floor below never masquerades as a side
    // wall. The plane offset is the hit distance projected onto the
    // axis. A plane is accepted as a wall only when its supporting
    // hits spread laterally by a fraction of the plane distance
    // (clamped to [0.22, 1.0] world units): a small object's face
    // (a lamp, a crate) seen from a metre away spreads too little
    // for its distance and must not become an infinite wall plane,
    // while the wall of a narrow closet, close to the probe, spreads
    // enough relative to its small distance and is recognized.
    // The angular gates are loose (along > 0.1, facing > 0.35) so a
    // far wall, hit only by oblique rays from the sparse direction
    // set, still registers; the lateral-spread test is what keeps
    // small faces out, not the angle.
    for (int axis = 0; axis < 3; ++axis) {
        for (int sign = 0; sign < 2; ++sign) {
            const float s = sign == 0 ? 1.0f : -1.0f;
            float plane_offset = max_distance;
            for (const HitRecord& record : hit_records) {
                const float along = record.direction[axis] * s;
                if (along <= 0.1f) continue;
                if (record.normal[axis] * s > -0.35f) continue;
                plane_offset =
                    std::min(plane_offset, record.distance * along);
            }
            if (plane_offset >= max_distance) continue;
            const float plane_tolerance =
                std::max(0.5f, plane_offset * 0.3f);
            float lateral_min[3] = {1e30f, 1e30f, 1e30f};
            float lateral_max[3] = {-1e30f, -1e30f, -1e30f};
            std::size_t supporting = 0;
            for (const HitRecord& record : hit_records) {
                const float along = record.direction[axis] * s;
                if (along <= 0.1f) continue;
                if (record.normal[axis] * s > -0.35f) continue;
                if (record.distance * along >
                    plane_offset + plane_tolerance)
                    continue;
                ++supporting;
                for (int other = 0; other < 3; ++other) {
                    if (other == axis) continue;
                    lateral_min[other] =
                        std::min(lateral_min[other], record.point[other]);
                    lateral_max[other] =
                        std::max(lateral_max[other], record.point[other]);
                }
            }
            float spread = 0.0f;
            for (int other = 0; other < 3; ++other) {
                if (other == axis) continue;
                if (lateral_max[other] >= lateral_min[other])
                    spread = std::max(
                        spread, lateral_max[other] - lateral_min[other]);
            }
            const float required_spread =
                std::clamp(plane_offset * 0.55f, 0.22f, 1.0f);
            if (supporting >= 2 && spread >= required_spread)
                result.wall_distances[axis * 2 + sign] = plane_offset;
        }
    }

    const double inv_rays = 1.0 / static_cast<double>(result.rays_cast);
    for (int c = 0; c < 3; ++c) {
        result.color[c] = static_cast<float>(radiance_sum[c] * inv_rays);
        for (int axis = 0; axis < 3; ++axis)
            result.gradient[axis][c] =
                static_cast<float>(2.0 * directional_sum[axis][c] * inv_rays);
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
        probe.gradient = measurement.gradient;
        probe.wall_distance = measurement.wall_distance;
        probe.wall_normal = measurement.wall_normal;
        probe.wall_distances = measurement.wall_distances;
        probe.confidence = measurement.confidence;
    } else {
        // Adaptive blend: a large measured change (a light or emissive
        // object just moved) is adopted faster, up to 0.65, while a
        // steady scene keeps the base blend and stays flicker-free.
        float change = 0.0f;
        float scale = 0.0f;
        for (int c = 0; c < 3; ++c) {
            change += std::abs(measurement.color[c] - probe.color[c]);
            scale += measurement.color[c] + probe.color[c];
        }
        const float relative =
            scale > 1e-6f ? Clamp01(change / scale * 1.5f) : 0.0f;
        const float effective =
            std::min(0.65f, blend + (1.0f - blend) * relative * 0.5f);
        for (int c = 0; c < 3; ++c) {
            probe.color[c] +=
                (measurement.color[c] - probe.color[c]) * effective;
            for (int axis = 0; axis < 3; ++axis)
                probe.gradient[axis][c] +=
                    (measurement.gradient[axis][c] -
                     probe.gradient[axis][c]) * effective;
        }
        if (measurement.wall_distance < probe.wall_distance) {
            // Wall came closer: adopt now, leaking is worse than a pop.
            probe.wall_distance = measurement.wall_distance;
            probe.wall_normal = measurement.wall_normal;
        } else {
            probe.wall_distance +=
                (measurement.wall_distance - probe.wall_distance) * blend;
        }
        for (std::size_t i = 0; i < kOmniGiWallDirections; ++i) {
            const float measured = measurement.wall_distances[i];
            float& slot = probe.wall_distances[i];
            if (slot < 0.0f || measured < slot) {
                slot = measured; // closer wall: adopt now (leak safety)
            } else {
                slot += (measured - slot) * blend; // opening: follow slowly
            }
        }
        probe.confidence +=
            (measurement.confidence - probe.confidence) * blend;
        probe.confidence = Clamp01(probe.confidence);
    }
    probe.age_frames = 0;
}

std::size_t OmniGiRaysForPriority(float priority,
                                  std::size_t base_rays) noexcept {
    if (base_rays == 0) return 0;
    const float p = Clamp01(priority);
    // Priority 1 -> 2x base, priority 0.15 (floor) -> ~0.72x base,
    // no focus (priority 1 everywhere) is handled by the caller
    // keeping the base count, not by this curve.
    const float desired =
        static_cast<float>(base_rays) * (0.5f + 1.5f * p);
    // Quantize to steps of base/4 so small priority changes keep the
    // same direction set (measurement flicker guard).
    const float step = std::max(1.0f, static_cast<float>(base_rays) / 4.0f);
    const float quantized = std::round(desired / step) * step;
    const std::size_t lo = std::max<std::size_t>(4, base_rays / 2);
    const std::size_t hi = base_rays * 2;
    return std::clamp(static_cast<std::size_t>(std::round(quantized)),
                      lo, hi);
}

OmniGiFrameStats MeasureOmniGiFrame(std::vector<OmniGiProbe>& probes,
                                    const OmniGiSceneQuery& query,
                                    const OmniGiSettings& settings,
                                    const OmniGiMeasureSettings& measure,
                                    OmniGiUpdateScheduler& scheduler,
                                    const OmniGiViewFocus& focus) {
    OmniGiFrameStats stats{};
    if (settings.quality == OmniGiQuality::Off) return stats;
    const std::vector<std::size_t> selected =
        scheduler.SelectForFrame(probes, focus);
    // Direction-count allocation (fourth quality pass): with a view
    // focus, visible probes get up to twice the directions and
    // unseen ones down to half, redistributing the SAME total ray
    // budget (updates * base) toward what the eye sees. Without a
    // focus every probe keeps the base count, exactly as before.
    const std::size_t base_rays = measure.rays_per_update;
    std::vector<std::size_t> rays_for(selected.size(), base_rays);
    if (focus.valid && base_rays > 0 && !selected.empty()) {
        const std::size_t budget =
            settings.updates_per_frame * base_rays;
        std::vector<float> priority(selected.size());
        std::size_t total = 0;
        for (std::size_t i = 0; i < selected.size(); ++i) {
            priority[i] = OmniGiProbePriority(probes[selected[i]], focus);
            rays_for[i] = OmniGiRaysForPriority(priority[i], base_rays);
            total += rays_for[i];
        }
        // Order by priority, finest first, for trim/top-up passes.
        std::vector<std::size_t> order(selected.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(),
                  [&](std::size_t a, std::size_t b) {
                      return priority[a] > priority[b];
                  });
        const std::size_t lo = std::max<std::size_t>(4, base_rays / 2);
        const std::size_t hi = base_rays * 2;
        // Trim from the coarsest end until the budget holds.
        for (std::size_t k = order.size(); k-- > 0 && total > budget;) {
            const std::size_t i = order[k];
            const std::size_t cut =
                std::min(total - budget, rays_for[i] - lo);
            rays_for[i] -= cut;
            total -= cut;
        }
        // Spend leftover budget on the finest end first: visible
        // measurement density rises, total cost does not.
        bool progressed = true;
        while (total < budget && progressed) {
            progressed = false;
            for (std::size_t i : order) {
                if (total >= budget) break;
                if (rays_for[i] < hi) {
                    ++rays_for[i];
                    ++total;
                    progressed = true;
                }
            }
        }
    }
    for (std::size_t i = 0; i < selected.size(); ++i) {
        OmniGiMeasureSettings per_probe = measure;
        per_probe.rays_per_update = rays_for[i];
        const OmniGiMeasurement measurement = MeasureOmniGiProbe(
            probes[selected[i]], query, per_probe, selected[i]);
        AccumulateOmniGiMeasurement(probes[selected[i]], measurement,
                                    settings);
        stats.rays_cast += measurement.rays_cast;
        ++stats.probes_updated;
        stats.max_rays_per_probe =
            std::max(stats.max_rays_per_probe, measurement.rays_cast);
        stats.min_rays_per_probe =
            stats.min_rays_per_probe == 0
                ? measurement.rays_cast
                : std::min(stats.min_rays_per_probe,
                           measurement.rays_cast);
    }
    return stats;
}

} // namespace roe
