#pragma once

// Omni-GI probe measurement (v0.8, second slice): how a probe measures
// the scene around it. CPU reference; the GPU implementation later fills
// the same query shape (origin + direction + max distance in, nearest
// surface out) with ray queries against the scene acceleration structure.
//
// Method, in one paragraph: each probe update casts a small set of rays
// in unbiased directions (Fibonacci sphere, rotated per probe so
// neighbours do not share the same blind spots). The average outgoing
// radiance of the surfaces hit is the probe's indirect color estimate.
// The nearest hit gives the wall distance and wall direction used for
// leak prevention. Results are blended over time, so a moving light is
// followed within a few updates of that probe while single-frame noise
// stays smooth. Per-frame cost is hard-bounded:
// updates_per_frame * rays_per_update ray queries, no matter the scene.
//
// GPU integration, real-screen appearance and weak-PC frame cost are
// NOT implemented or measured yet.

#include "roe_omni_gi.h"

#include <cstddef>
#include <functional>
#include <vector>

namespace roe {

struct OmniGiMeasureSettings {
    std::size_t rays_per_update = 16; // directions measured per probe update
    float max_distance = 30.0f;       // rays stop here, world units
    OmniGiColor environment{0.0f, 0.0f, 0.0f}; // radiance when a ray
                                                // hits nothing (sky)
};

// Ray budget follows quality: Off measures nothing, Recommended casts
// 64 probes * 16 rays = 1024 queries/frame, High 256 * 32 = 8192.
inline constexpr OmniGiMeasureSettings
DefaultOmniGiMeasureSettings(const OmniGiSettings& settings) noexcept {
    OmniGiMeasureSettings measure{};
    switch (settings.quality) {
        case OmniGiQuality::Off:
            measure.rays_per_update = 0;
            break;
        case OmniGiQuality::Recommended:
            measure.rays_per_update = 16;
            break;
        case OmniGiQuality::High:
            measure.rays_per_update = 32;
            break;
    }
    return measure;
}

// Hard per-frame ray-query cap implied by the two budgets.
inline constexpr std::size_t
OmniGiRayBudgetPerFrame(const OmniGiSettings& settings,
                        const OmniGiMeasureSettings& measure) noexcept {
    return settings.updates_per_frame * measure.rays_per_update;
}

// ---- Scene query shape -------------------------------------------------
// The one question measurement asks the scene. The CPU reference answers
// it with analytic geometry in tests; the GPU path will answer the same
// shape with hardware ray queries. radiance is the surface's outgoing
// light (albedo * incoming light, linear RGB), normal points into the
// open side the ray came from.
struct OmniGiRayHit {
    bool hit = false;
    float distance = 0.0f;              // world units, valid when hit
    OmniGiColor radiance{0.0f, 0.0f, 0.0f};
    OmniGiVec3 normal{0.0f, 1.0f, 0.0f};
};

using OmniGiSceneQuery =
    std::function<OmniGiRayHit(const OmniGiVec3& origin,
                               const OmniGiVec3& direction,
                               float max_distance)>;

// Unbiased direction set: Fibonacci sphere, deterministic, mean vector
// ~0 and every direction unit length, so no side of the probe is
// systematically over- or under-measured. phase rotates the set around
// Y; giving each probe its own phase decorrelates neighbours.
std::vector<OmniGiVec3> OmniGiMeasureDirections(std::size_t count,
                                                float phase_radians);

// ---- Measurement -------------------------------------------------------
struct OmniGiMeasurement {
    OmniGiColor color{0.0f, 0.0f, 0.0f}; // mean indirect color estimate
    // Directional gradient (first-order spherical harmonic, see
    // OmniGiProbe): gradient[axis] is how the received light changes
    // for surfaces facing that axis. Zero for a uniform environment.
    std::array<OmniGiColor, 3> gradient{};
    float wall_distance = 0.0f;           // nearest surface distance
    OmniGiVec3 wall_normal{0.0f, 1.0f, 0.0f}; // into the probe's open side
    // Nearest wall plane offset per axis direction (+x, -x, +y, -y,
    // +z, -z), estimated from hits whose surface faces back along
    // that axis; max_distance when no such wall was seen (open side).
    std::array<float, kOmniGiWallDirections> wall_distances{};
    float confidence = 0.0f;              // [0, 1], see MeasureOmniGiProbe
    std::size_t rays_cast = 0;
    std::size_t hits = 0;
    bool valid = false;
};

// Measure one probe. Color is the plain average of hit radiance (a
// uniform environment of radiance L measures exactly L, near or far).
// Wall distance/normal come from the nearest hit. Confidence grows
// with ray count and hit fraction: a probe in open sky honestly reports
// less certainty about bounce than one surrounded by surfaces.
OmniGiMeasurement MeasureOmniGiProbe(const OmniGiProbe& probe,
                                     const OmniGiSceneQuery& query,
                                     const OmniGiMeasureSettings& measure,
                                     std::size_t probe_index);

// Accumulate a measurement into a probe: color blends by
// settings.temporal_blend (first measurement lands fully), a wall that
// moved closer is adopted immediately (leak safety), a wall that moved
// away is followed gradually, confidence moves toward the measured
// confidence. Age resets to zero.
void AccumulateOmniGiMeasurement(OmniGiProbe& probe,
                                 const OmniGiMeasurement& measurement,
                                 const OmniGiSettings& settings) noexcept;

struct OmniGiFrameStats {
    std::size_t probes_updated = 0;
    std::size_t rays_cast = 0; // <= OmniGiRayBudgetPerFrame, always
    std::size_t max_rays_per_probe = 0; // finest measurement this frame
    std::size_t min_rays_per_probe = 0; // coarsest (unseen probes)
};

// Direction count for one probe given its view priority (fourth
// quality pass): visible/near probes measure finely (up to twice the
// base count), unseen/far probes coarsely (down to half), quantized
// to coarse steps so a slowly moving camera does not resample the
// direction set every frame (flicker guard). The frame allocator
// keeps the total under the same ray budget, so density moves to
// where the eye is instead of growing the cost.
std::size_t OmniGiRaysForPriority(float priority,
                                  std::size_t base_rays) noexcept;

// One frame of measurement: the scheduler picks probes under the
// update budget (oldest first, or age * view priority when a focus
// is given: visible probes refresh often, unseen ones coarsely).
// With a focus, direction counts also follow priority (fine in
// view, coarse behind) under the same total ray budget. This is the
// whole per-frame cost of the probe layer, bounded either way.
OmniGiFrameStats MeasureOmniGiFrame(std::vector<OmniGiProbe>& probes,
                                    const OmniGiSceneQuery& query,
                                    const OmniGiSettings& settings,
                                    const OmniGiMeasureSettings& measure,
                                    OmniGiUpdateScheduler& scheduler,
                                    const OmniGiViewFocus& focus = {});

} // namespace roe
