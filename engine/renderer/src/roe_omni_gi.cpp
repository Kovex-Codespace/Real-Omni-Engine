#include "roe_omni_gi.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace roe {
namespace {

bool Finite(float v) noexcept { return std::isfinite(v); }

float Clamp01(float v) noexcept {
    if (!Finite(v)) return 0.0f;
    return std::clamp(v, 0.0f, 1.0f);
}

float Distance(const OmniGiVec3& a, const OmniGiVec3& b) noexcept {
    const float dx = a[0] - b[0];
    const float dy = a[1] - b[1];
    const float dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

float SmoothStep(float edge0, float edge1, float x) noexcept {
    if (edge1 <= edge0) return x >= edge1 ? 1.0f : 0.0f;
    const float t = Clamp01((x - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

IndirectLightSample CompositeIndirectLight(const IndirectLightSample& probe_layer,
                                           const IndirectLightSample& screen_layer,
                                           float strength) noexcept {
    IndirectLightSample result{};
    const float wp = probe_layer.valid ? Clamp01(probe_layer.confidence) : 0.0f;
    const float ws = screen_layer.valid ? Clamp01(screen_layer.confidence) : 0.0f;
    const float total = wp + ws;
    if (total <= 0.0f || !Finite(strength)) return result;

    // Weighted average, not a sum: agreement between layers must not
    // double the light.
    for (int c = 0; c < 3; ++c) {
        const float mixed =
            (probe_layer.color[c] * wp + screen_layer.color[c] * ws) / total;
        result.color[c] = std::max(0.0f, mixed) * std::clamp(strength, 0.0f, 4.0f);
    }
    result.confidence = Clamp01(total * 0.5f + std::max(wp, ws) * 0.5f);
    result.wall_distance = wp >= ws ? probe_layer.wall_distance
                                    : screen_layer.wall_distance;
    result.valid = true;
    return result;
}

std::vector<OmniGiProbe> PlaceOmniGiProbes(const OmniGiVec3& bounds_min,
                                           const OmniGiVec3& bounds_max,
                                           const OmniGiSettings& settings) {
    std::vector<OmniGiProbe> probes;
    if (settings.quality == OmniGiQuality::Off || settings.max_probes == 0) {
        return probes;
    }
    float spacing = std::clamp(settings.probe_spacing, 0.05f, 100.0f);

    auto axis_count = [&](int axis, float step) -> std::size_t {
        const float extent = std::max(0.0f, bounds_max[axis] - bounds_min[axis]);
        return static_cast<std::size_t>(extent / step) + 1;
    };
    // Grow spacing until the grid fits the hard cap.
    for (int guard = 0; guard < 64; ++guard) {
        const std::size_t nx = axis_count(0, spacing);
        const std::size_t ny = axis_count(1, spacing);
        const std::size_t nz = axis_count(2, spacing);
        if (nx * ny * nz <= settings.max_probes) break;
        spacing *= 1.25f;
    }

    const std::size_t nx = axis_count(0, spacing);
    const std::size_t ny = axis_count(1, spacing);
    const std::size_t nz = axis_count(2, spacing);
    probes.reserve(std::min(nx * ny * nz, settings.max_probes));
    for (std::size_t iz = 0; iz < nz; ++iz) {
        for (std::size_t iy = 0; iy < ny; ++iy) {
            for (std::size_t ix = 0; ix < nx; ++ix) {
                if (probes.size() >= settings.max_probes) return probes;
                OmniGiProbe probe{};
                probe.position = {bounds_min[0] + static_cast<float>(ix) * spacing,
                                  bounds_min[1] + static_cast<float>(iy) * spacing,
                                  bounds_min[2] + static_cast<float>(iz) * spacing};
                probes.push_back(probe);
            }
        }
    }
    return probes;
}

float OmniGiLeakFactor(const OmniGiProbe& probe, const OmniGiVec3& point,
                       float leak_softness) noexcept {
    if (!Finite(probe.wall_distance)) return 0.0f;
    const float softness = std::max(0.01f, leak_softness);
    // Signed distance from the point to the probe's nearest-wall plane,
    // positive on the probe's open side. Behind the wall it goes
    // negative and the contribution fades out across the softness band.
    float signed_distance = probe.wall_distance;
    for (int axis = 0; axis < 3; ++axis) {
        if (!Finite(probe.wall_normal[axis]) || !Finite(point[axis])) return 0.0f;
        signed_distance += (point[axis] - probe.position[axis]) *
                           probe.wall_normal[axis];
    }
    return SmoothStep(-softness, softness, signed_distance);
}

IndirectLightSample SampleOmniGiProbes(const std::vector<OmniGiProbe>& probes,
                                       const OmniGiVec3& point,
                                       const OmniGiSettings& settings) noexcept {
    IndirectLightSample result{};
    if (settings.quality == OmniGiQuality::Off || probes.empty()) return result;

    double weight_sum = 0.0;
    std::array<double, 3> color_sum{0.0, 0.0, 0.0};
    double confidence_sum = 0.0;
    float nearest_wall = 0.0f;
    float best_weight = 0.0f;

    for (const OmniGiProbe& probe : probes) {
        if (probe.confidence <= 0.0f) continue;
        const float dist = Distance(probe.position, point);
        const float leak = OmniGiLeakFactor(probe, point, settings.leak_softness);
        if (leak <= 0.0f) continue;
        const float falloff = 1.0f / (0.25f + dist * dist);
        const float weight = falloff * leak * Clamp01(probe.confidence);
        if (weight <= 0.0f) continue;
        weight_sum += weight;
        for (int c = 0; c < 3; ++c) color_sum[c] += probe.color[c] * weight;
        confidence_sum += Clamp01(probe.confidence) * weight;
        if (weight > best_weight) {
            best_weight = weight;
            nearest_wall = probe.wall_distance;
        }
    }
    if (weight_sum <= 0.0) return result;

    for (int c = 0; c < 3; ++c) {
        result.color[c] = static_cast<float>(color_sum[c] / weight_sum);
    }
    result.confidence = Clamp01(static_cast<float>(confidence_sum / weight_sum));
    result.wall_distance = nearest_wall;
    result.valid = true;
    return result;
}

void UpdateOmniGiProbe(OmniGiProbe& probe, const OmniGiColor& measured_color,
                       float measured_wall_distance,
                       const OmniGiVec3& measured_wall_normal,
                       const OmniGiSettings& settings) noexcept {
    const float blend = std::clamp(settings.temporal_blend, 0.01f, 1.0f);
    if (probe.confidence <= 0.0f) {
        probe.color = measured_color; // first measurement lands fully
    } else {
        for (int c = 0; c < 3; ++c) {
            probe.color[c] += (measured_color[c] - probe.color[c]) * blend;
        }
    }
    if (Finite(measured_wall_distance)) {
        probe.wall_distance = std::max(0.0f, measured_wall_distance);
        probe.wall_normal = measured_wall_normal;
    }
    probe.confidence = Clamp01(probe.confidence + (1.0f - probe.confidence) * 0.5f);
    probe.age_frames = 0;
}

std::vector<std::size_t> OmniGiUpdateScheduler::SelectForFrame(
    std::vector<OmniGiProbe>& probes) {
    for (OmniGiProbe& probe : probes) ++probe.age_frames;
    std::vector<std::size_t> order(probes.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    const std::size_t take = std::min(budget_, probes.size());
    std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(take),
                      order.end(), [&](std::size_t a, std::size_t b) {
                          return probes[a].age_frames > probes[b].age_frames;
                      });
    order.resize(take);
    return order;
}

} // namespace roe
