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

OmniGiColor EvaluateOmniGiProbe(const OmniGiProbe& probe,
                                const OmniGiVec3& normal) noexcept {
    OmniGiColor result = probe.color;
    const float length_sq = normal[0] * normal[0] + normal[1] * normal[1] +
                            normal[2] * normal[2];
    if (!Finite(length_sq) || length_sq <= 1e-8f) return result;
    const float inv_length = 1.0f / std::sqrt(length_sq);
    // Window the gradient: the raw first-order fit overshoots opposite
    // a bright source (clamping to black backsides); 0.75 keeps the
    // directionality while leaving the multi-bounce fill the linear
    // fit cannot represent. PackOmniGiProbesForScreen applies the same
    // scale so the shader matches.
    constexpr float kGradientWindow = 0.75f;
    for (int c = 0; c < 3; ++c) {
        float value = probe.color[c];
        for (int axis = 0; axis < 3; ++axis) {
            const float gradient = probe.gradient[axis][c];
            if (Finite(gradient))
                value += normal[axis] * inv_length * gradient *
                         kGradientWindow;
        }
        // The linear estimate can overshoot below zero opposite a
        // bright source; indirect light never goes negative.
        result[c] = std::max(0.0f, value);
    }
    return result;
}

OmniGiColor EvaluateOmniGiProbeAt(const OmniGiProbe& probe,
                                  const OmniGiVec3& point,
                                  const OmniGiVec3& normal,
                                  float probe_spacing) noexcept {
    OmniGiColor result = EvaluateOmniGiProbe(probe, normal);
    const float spacing =
        Finite(probe_spacing) && probe_spacing > 0.05f ? probe_spacing
                                                        : 1.0f;
    OmniGiVec3 offset{};
    float offset_sq = 0.0f;
    for (int axis = 0; axis < 3; ++axis) {
        if (!Finite(point[axis]) || !Finite(probe.position[axis]))
            return result;
        offset[axis] = point[axis] - probe.position[axis];
        offset_sq += offset[axis] * offset[axis];
    }
    const float offset_length = std::sqrt(offset_sq);
    if (offset_length > spacing) {
        const float scale = spacing / offset_length;
        for (int axis = 0; axis < 3; ++axis) offset[axis] *= scale;
    }
    // Spatial growth rate: the directional gradient is color per
    // unit direction; over one spacing toward the source the field
    // grows by a fraction of it. 0.45 was tuned on the color room:
    // back-wall near/far contrast and box-front left/right both
    // rise while the mean stays put (the term is antisymmetric
    // around each probe, so it redistributes, not adds).
    constexpr float kSpatialGradientRate = 0.45f;
    for (int c = 0; c < 3; ++c) {
        float growth = 0.0f;
        for (int axis = 0; axis < 3; ++axis) {
            const float gradient = probe.gradient[axis][c];
            if (Finite(gradient))
                growth += gradient * offset[axis] / spacing;
        }
        const float cap = 0.6f * result[c] + 0.05f;
        result[c] = std::max(
            0.0f, result[c] + std::clamp(kSpatialGradientRate * growth,
                                         -cap, cap));
    }
    return result;
}

float OmniGiLeakFactor(const OmniGiProbe& probe, const OmniGiVec3& point,
                       float leak_softness) noexcept {
    const float softness = std::max(0.01f, leak_softness);
    for (int axis = 0; axis < 3; ++axis)
        if (!Finite(point[axis]) || !Finite(probe.position[axis]))
            return 0.0f;

    // Multi-direction walls: one plane per axis direction. The factor
    // is the minimum over the six planes, so the floor below a probe
    // only blocks points under the floor, while the wall beside it
    // still blocks points across the wall. (With only the single
    // nearest surface, a probe near the floor remembered the floor and
    // leaked sideways through the wall.)
    bool measured = false;
    float factor = 1.0f;
    for (int axis = 0; axis < 3; ++axis) {
        const float delta = point[axis] - probe.position[axis];
        const float plus = probe.wall_distances[axis * 2];
        const float minus = probe.wall_distances[axis * 2 + 1];
        if (Finite(plus) && plus >= 0.0f) {
            measured = true;
            factor = std::min(
                factor, SmoothStep(-softness, softness, plus - delta));
        }
        if (Finite(minus) && minus >= 0.0f) {
            measured = true;
            factor = std::min(
                factor, SmoothStep(-softness, softness, minus + delta));
        }
    }
    if (measured) return factor;

    // Fallback for probes without measured axis distances: the single
    // nearest-wall plane. Signed distance from the point to that
    // plane, positive on the probe's open side; behind the wall it
    // goes negative and the contribution fades across the softness.
    if (!Finite(probe.wall_distance)) return 0.0f;
    float signed_distance = probe.wall_distance;
    for (int axis = 0; axis < 3; ++axis) {
        if (!Finite(probe.wall_normal[axis])) return 0.0f;
        signed_distance += (point[axis] - probe.position[axis]) *
                           probe.wall_normal[axis];
    }
    return SmoothStep(-softness, softness, signed_distance);
}


float OmniGiDirectionalOcclusion(const OmniGiProbe& probe,
                                 const OmniGiVec3& point,
                                 const OmniGiVec3& normal) noexcept {
    const float normal_length_sq = normal[0] * normal[0] +
                                   normal[1] * normal[1] +
                                   normal[2] * normal[2];
    if (!Finite(normal_length_sq) || normal_length_sq <= 1e-8f)
        return 1.0f;
    const float inv_normal_length = 1.0f / std::sqrt(normal_length_sq);
    float factor = 1.0f;
    for (int axis = 0; axis < 3; ++axis) {
        if (!Finite(point[axis]) || !Finite(probe.position[axis]))
            return 1.0f;
        const float delta = point[axis] - probe.position[axis];
        // plus wall: plane at probe+distance, inward normal -axis.
        // minus wall: plane at probe-distance, inward normal +axis.
        // plane_distance is the point's distance to the plane on the
        // open side; behind the plane the leak factor already cuts
        // the contribution, so occlusion only shapes the open side.
        const std::array<float, 2> plane_distance{
            probe.wall_distances[axis * 2] - delta,
            probe.wall_distances[axis * 2 + 1] + delta};
        const std::array<float, 2> inward_normal{-1.0f, 1.0f};
        for (int side = 0; side < 2; ++side) {
            // Unmeasured directions (-1) have no opinion; without
            // this, -1 - delta can look like a nearby wall.
            if (!(probe.wall_distances[axis * 2 + side] >= 0.0f))
                continue;
            const float distance = plane_distance[side];
            if (!Finite(distance) || distance < 0.0f) continue;
            // Alignment of the wall's inward normal with the surface
            // normal: +1 floor under a floor point (no occlusion),
            // 0 side wall, -1 ceiling above a floor (most).
            const float alignment =
                inward_normal[side] * normal[axis] * inv_normal_length;
            const float hemisphere = 0.5f * (1.0f - alignment);
            // Proximity: full at the wall, easing over ~1 world unit
            // (the scale at which a foot/corner reads as grounded).
            const float proximity = 1.0f / (1.0f + distance * distance);
            factor *= 1.0f - 0.45f * hemisphere * proximity;
        }
    }
    return std::clamp(factor, 0.25f, 1.0f);
}

OmniGiProbeGrid BuildOmniGiProbeGrid(const std::vector<OmniGiProbe>& probes,
                                     float cell_size) {
    OmniGiProbeGrid grid{};
    if (probes.empty()) return grid;
    float size = Finite(cell_size) && cell_size > 0.01f ? cell_size : 1.0f;
    OmniGiVec3 lo = probes.front().position;
    OmniGiVec3 hi = probes.front().position;
    for (const OmniGiProbe& probe : probes)
        for (int axis = 0; axis < 3; ++axis) {
            if (!Finite(probe.position[axis])) continue;
            lo[axis] = std::min(lo[axis], probe.position[axis]);
            hi[axis] = std::max(hi[axis], probe.position[axis]);
        }
    // Grow the cell until the grid fits the dim cap.
    for (int guard = 0; guard < 32; ++guard) {
        bool fits = true;
        for (int axis = 0; axis < 3; ++axis)
            if ((hi[axis] - lo[axis]) / size + 1.0f >
                static_cast<float>(kOmniGiGridMaxDim))
                fits = false;
        if (fits) break;
        size *= 1.5f;
    }
    grid.origin = lo;
    grid.cell_size = size;
    std::size_t cell_count = 1;
    for (int axis = 0; axis < 3; ++axis) {
        const auto dim = static_cast<std::uint32_t>(
            std::clamp((hi[axis] - lo[axis]) / size + 1.0f, 1.0f,
                       static_cast<float>(kOmniGiGridMaxDim)));
        grid.dims[axis] = dim;
        cell_count *= dim;
    }
    grid.cells.assign(cell_count, {0, 0});
    auto cell_index = [&](const OmniGiVec3& point) {
        std::size_t index = 0;
        std::size_t stride = 1;
        for (int axis = 0; axis < 3; ++axis) {
            const float rel = Finite(point[axis])
                ? (point[axis] - grid.origin[axis]) / grid.cell_size
                : 0.0f;
            const auto coord = static_cast<std::uint32_t>(std::clamp(
                rel, 0.0f, static_cast<float>(grid.dims[axis] - 1)));
            index += coord * stride;
            stride *= grid.dims[axis];
        }
        return index;
    };
    for (const OmniGiProbe& probe : probes)
        ++grid.cells[cell_index(probe.position)][1];
    std::uint32_t running = 0;
    for (auto& cell : grid.cells) {
        const std::uint32_t count = cell[1];
        cell[0] = running;
        running += count;
    }
    grid.order.assign(probes.size(), 0);
    std::vector<std::uint32_t> cursor(cell_count);
    for (std::size_t i = 0; i < cell_count; ++i) cursor[i] = grid.cells[i][0];
    for (std::size_t i = 0; i < probes.size(); ++i)
        grid.order[cursor[cell_index(probes[i].position)]++] =
            static_cast<std::uint32_t>(i);
    return grid;
}

std::size_t OmniGiGridCandidates(const OmniGiProbeGrid& grid,
                                 const OmniGiVec3& point,
                                 std::vector<std::uint32_t>& out) {
    if (grid.empty()) return 0;
    std::array<int, 3> center{};
    for (int axis = 0; axis < 3; ++axis) {
        if (!Finite(point[axis])) return 0;
        center[axis] = static_cast<int>(
            (point[axis] - grid.origin[axis]) / grid.cell_size);
    }
    std::size_t added = 0;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const std::array<int, 3> coord{center[0] + dx,
                                               center[1] + dy,
                                               center[2] + dz};
                bool inside = true;
                std::size_t index = 0;
                std::size_t stride = 1;
                for (int axis = 0; axis < 3; ++axis) {
                    if (coord[axis] < 0 ||
                        coord[axis] >= static_cast<int>(grid.dims[axis]))
                        inside = false;
                    else
                        index += static_cast<std::size_t>(coord[axis]) * stride;
                    stride *= grid.dims[axis];
                }
                if (!inside) continue;
                const auto& cell = grid.cells[index];
                for (std::uint32_t i = 0; i < cell[1]; ++i) {
                    out.push_back(grid.order[cell[0] + i]);
                    ++added;
                }
            }
    return added;
}

IndirectLightSample SampleOmniGiProbes(const std::vector<OmniGiProbe>& probes,
                                       const OmniGiVec3& point,
                                       const OmniGiSettings& settings) noexcept {
    return SampleOmniGiProbes(probes, point, OmniGiVec3{0.0f, 0.0f, 0.0f},
                              settings);
}

namespace {
// Shared sampling core. candidates == nullptr scans the whole field;
// otherwise only the listed probe indices are considered (grid path,
// same math, far probes never touched).
IndirectLightSample SampleCore(const std::vector<OmniGiProbe>& probes,
                               const std::vector<std::uint32_t>* candidates,
                               const OmniGiVec3& point,
                               const OmniGiVec3& normal,
                               const OmniGiSettings& settings) noexcept {
    IndirectLightSample result{};
    if (settings.quality == OmniGiQuality::Off || probes.empty()) return result;

    const float normal_length_sq = normal[0] * normal[0] +
                                   normal[1] * normal[1] +
                                   normal[2] * normal[2];
    const bool has_normal = Finite(normal_length_sq) &&
                            normal_length_sq > 1e-8f;
    const float inv_normal_length =
        has_normal ? 1.0f / std::sqrt(normal_length_sq) : 0.0f;

    double weight_sum = 0.0;
    std::array<double, 3> color_sum{0.0, 0.0, 0.0};
    double confidence_sum = 0.0;
    float nearest_wall = 0.0f;
    float best_weight = 0.0f;

    // Gentle influence window: far probes describe a different place
    // and should not spread one object's bounce across the room
    // through normalization. Wider than the screen composite radius
    // so sparse fields still answer.
    const float radius = std::max(4.0f, settings.probe_spacing * 2.0f);
    const std::size_t scan_count =
        candidates ? candidates->size() : probes.size();
    for (std::size_t scan = 0; scan < scan_count; ++scan) {
        const OmniGiProbe& probe =
            candidates ? probes[(*candidates)[scan]] : probes[scan];
        if (probe.confidence <= 0.0f) continue;
        const float dist = Distance(probe.position, point);
        if (dist >= radius) continue;
        const float leak = OmniGiLeakFactor(probe, point, settings.leak_softness);
        if (leak <= 0.0f) continue;
        const float window = 1.0f - (dist * dist) / (radius * radius);
        float facing = 1.0f;
        if (has_normal && dist > 1e-4f) {
            // Probes behind the surface plane mostly describe light
            // that cannot reach the front face; keep a quarter weight
            // instead of cutting them off, so corners do not go black.
            float cosine = 0.0f;
            for (int axis = 0; axis < 3; ++axis)
                cosine += normal[axis] * inv_normal_length *
                          (probe.position[axis] - point[axis]) / dist;
            facing = 0.25f + 0.75f * Clamp01(cosine * 0.5f + 0.5f);
        }
        const float falloff = OmniGiProbeWeight(window, dist * dist);
        const float weight =
            falloff * leak * facing * Clamp01(probe.confidence);
        if (weight <= 0.0f) continue;
        weight_sum += weight;
        const OmniGiColor directional =
            has_normal ? EvaluateOmniGiProbeAt(probe, point, normal,
                                               settings.probe_spacing)
                       : probe.color;
        // Grounding: nearby walls block part of the hemisphere, so
        // corners and object feet receive less bounce than open
        // floor. Applied to the color, not the weight (weight is
        // normalized away and would cancel).
        const float occlusion = has_normal
            ? OmniGiDirectionalOcclusion(probe, point, normal)
            : 1.0f;
        for (int c = 0; c < 3; ++c)
            color_sum[c] += directional[c] * occlusion * weight;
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
} // namespace

IndirectLightSample SampleOmniGiProbes(const std::vector<OmniGiProbe>& probes,
                                       const OmniGiVec3& point,
                                       const OmniGiVec3& normal,
                                       const OmniGiSettings& settings) noexcept {
    return SampleCore(probes, nullptr, point, normal, settings);
}

IndirectLightSample SampleOmniGiProbes(const std::vector<OmniGiProbe>& probes,
                                       const OmniGiProbeGrid& grid,
                                       const OmniGiVec3& point,
                                       const OmniGiVec3& normal,
                                       const OmniGiSettings& settings) noexcept {
    if (grid.empty())
        return SampleCore(probes, nullptr, point, normal, settings);
    std::vector<std::uint32_t> candidates;
    candidates.reserve(64);
    OmniGiGridCandidates(grid, point, candidates);
    return SampleCore(probes, &candidates, point, normal, settings);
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

float OmniGiProbePriority(const OmniGiProbe& probe,
                          const OmniGiViewFocus& focus) noexcept {
    if (!focus.valid) return 1.0f;
    float to_probe[3];
    float dist_sq = 0.0f;
    float forward_sq = 0.0f;
    for (int axis = 0; axis < 3; ++axis) {
        if (!Finite(probe.position[axis]) || !Finite(focus.position[axis]) ||
            !Finite(focus.forward[axis]))
            return 1.0f;
        to_probe[axis] = probe.position[axis] - focus.position[axis];
        dist_sq += to_probe[axis] * to_probe[axis];
        forward_sq += focus.forward[axis] * focus.forward[axis];
    }
    if (forward_sq <= 1e-8f) return 1.0f;
    const float dist = std::sqrt(dist_sq);
    // View factor: 1 straight ahead, 0.25 at the screen edge, 0
    // behind. Distance factor: full within a room, easing off far
    // away. The 0.15 floor keeps unseen probes coarse, not stopped.
    float view = 1.0f;
    if (dist > 1e-4f) {
        float cosine = 0.0f;
        for (int axis = 0; axis < 3; ++axis)
            cosine += to_probe[axis] * focus.forward[axis];
        cosine /= dist * std::sqrt(forward_sq);
        view = Clamp01(cosine * 0.5f + 0.5f);
        view *= view;
    }
    const float distance_factor = 1.0f / (1.0f + dist / 16.0f);
    return std::clamp(0.15f + 0.85f * view * distance_factor, 0.15f, 1.0f);
}

std::vector<std::size_t> OmniGiUpdateScheduler::SelectForFrame(
    std::vector<OmniGiProbe>& probes) {
    return SelectForFrame(probes, OmniGiViewFocus{});
}

std::vector<std::size_t> OmniGiUpdateScheduler::SelectForFrame(
    std::vector<OmniGiProbe>& probes, const OmniGiViewFocus& focus) {
    for (OmniGiProbe& probe : probes) ++probe.age_frames;
    std::vector<std::size_t> order(probes.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    const std::size_t take = std::min(budget_, probes.size());
    // Score age * priority: a visible probe is due after a few
    // frames, an unseen one ages until its score wins anyway, so
    // nothing starves and a camera turn finds a coarse-but-live
    // field instead of a stale one.
    std::vector<float> score(probes.size());
    for (std::size_t i = 0; i < probes.size(); ++i)
        score[i] = static_cast<float>(probes[i].age_frames) *
                   OmniGiProbePriority(probes[i], focus);
    std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(take),
                      order.end(), [&](std::size_t a, std::size_t b) {
                          return score[a] > score[b];
                      });
    order.resize(take);
    return order;
}

} // namespace roe
