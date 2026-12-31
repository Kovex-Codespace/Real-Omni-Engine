// Omni-GI probe measurement tests (CPU reference). The scene query is
// answered by analytic planes here; the GPU path will answer the same
// shape with ray queries. Numbers are printed, pass/fail is a threshold.
#include "roe_omni_gi_measure.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

int failures = 0;

void Check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}

float Brightness(const roe::OmniGiColor& c) { return (c[0] + c[1] + c[2]) / 3.0f; }

// Double-sided plane: normal . x = d, outgoing radiance constant.
struct Plane {
    roe::OmniGiVec3 normal;
    float d;
    roe::OmniGiColor radiance;
};

roe::OmniGiSceneQuery PlaneScene(std::vector<Plane> planes) {
    return [planes](const roe::OmniGiVec3& origin,
                    const roe::OmniGiVec3& direction, float max_distance) {
        roe::OmniGiRayHit best{};
        best.distance = max_distance;
        for (const Plane& plane : planes) {
            const float denom = plane.normal[0] * direction[0] +
                                plane.normal[1] * direction[1] +
                                plane.normal[2] * direction[2];
            if (std::fabs(denom) < 1e-6f) continue;
            const float numer = plane.d - (plane.normal[0] * origin[0] +
                                           plane.normal[1] * origin[1] +
                                           plane.normal[2] * origin[2]);
            const float t = numer / denom;
            if (t <= 1e-4f || t >= best.distance) continue;
            best.hit = true;
            best.distance = t;
            best.radiance = plane.radiance;
            const float sign = denom < 0.0f ? 1.0f : -1.0f;
            best.normal = {plane.normal[0] * sign, plane.normal[1] * sign,
                           plane.normal[2] * sign};
        }
        return best;
    };
}

// A closed dim room; caller overrides the interesting walls.
std::vector<Plane> Room(roe::OmniGiColor base) {
    return {
        {{1.0f, 0.0f, 0.0f}, -3.0f, base},  // x = -3
        {{1.0f, 0.0f, 0.0f}, 6.0f, base},   // x = 6
        {{0.0f, 1.0f, 0.0f}, 0.0f, base},   // floor
        {{0.0f, 1.0f, 0.0f}, 4.0f, base},   // ceiling
        {{0.0f, 0.0f, 1.0f}, -6.0f, base},  // z = -6
        {{0.0f, 0.0f, 1.0f}, 6.0f, base},   // z = 6
    };
}

roe::OmniGiProbe ProbeAt(float x, float y, float z) {
    roe::OmniGiProbe probe{};
    probe.position = {x, y, z};
    return probe;
}

} // namespace

int main() {
    using namespace roe;
    const OmniGiSettings settings = DefaultOmniGiSettings(false, false);
    const OmniGiMeasureSettings measure = DefaultOmniGiMeasureSettings(settings);

    // Budgets: Recommended 64*16, High 256*32, Fast Test zero.
    std::printf("ray budget/frame recommended = %zu, high = %zu\n",
                OmniGiRayBudgetPerFrame(settings, measure),
                OmniGiRayBudgetPerFrame(
                    DefaultOmniGiSettings(false, true),
                    DefaultOmniGiMeasureSettings(
                        DefaultOmniGiSettings(false, true))));
    Check(OmniGiRayBudgetPerFrame(settings, measure) == 1024,
          "recommended ray budget is 1024/frame");
    Check(DefaultOmniGiMeasureSettings(DefaultOmniGiSettings(true, true))
                  .rays_per_update == 0,
          "fast test measures nothing");

    // Direction set is unbiased: unit length, mean vector near zero.
    {
        const auto dirs = OmniGiMeasureDirections(16, 0.7f);
        OmniGiVec3 mean{0.0f, 0.0f, 0.0f};
        float worst_length_error = 0.0f;
        for (const auto& d : dirs) {
            const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            worst_length_error = std::max(worst_length_error, std::fabs(len - 1.0f));
            for (int a = 0; a < 3; ++a) mean[a] += d[a] / 16.0f;
        }
        const float mean_len =
            std::sqrt(mean[0] * mean[0] + mean[1] * mean[1] + mean[2] * mean[2]);
        std::printf("directions mean length = %.4f, length error = %.6f\n",
                    mean_len, worst_length_error);
        Check(mean_len < 0.05f && worst_length_error < 1e-5f,
              "direction set is unbiased");
    }

    // Color wall: a bright red wall at x=-3 must tint the measurement.
    {
        auto planes = Room({0.25f, 0.25f, 0.25f});
        planes[0].radiance = {2.4f, 0.25f, 0.25f};
        const auto query = PlaneScene(planes);
        OmniGiProbe probe = ProbeAt(-1.0f, 1.5f, 0.0f);
        const OmniGiMeasurement m = MeasureOmniGiProbe(probe, query, measure, 0);
        const float sum = m.color[0] + m.color[1] + m.color[2];
        const float red_share = sum > 0.0f ? m.color[0] / sum : 0.0f;
        std::printf("color wall red share = %.3f (pass >= 0.55), hits %zu/%zu, "
                    "wall distance = %.2f\n",
                    red_share, m.hits, m.rays_cast, m.wall_distance);
        Check(m.valid && red_share >= 0.55f, "red wall bounce is measured");
        Check(std::fabs(m.wall_distance - 1.5f) < 0.6f,
              "nearest wall distance is measured");
    }

    // Wall leak at measurement time: bright room behind an opaque wall
    // must not enter a dark-room probe's measurement at all, because
    // the query returns the first surface hit.
    {
        auto planes = Room({0.03f, 0.03f, 0.03f});
        planes[0] = {{1.0f, 0.0f, 0.0f}, -6.0f, {3.0f, 3.0f, 3.0f}}; // bright far wall
        const OmniGiProbe probe = ProbeAt(1.0f, 2.0f, 0.0f);
        const OmniGiMeasurement no_wall =
            MeasureOmniGiProbe(probe, PlaneScene(planes), measure, 1);
        planes.push_back({{1.0f, 0.0f, 0.0f}, 0.0f, {0.03f, 0.03f, 0.03f}});
        const OmniGiMeasurement with_wall =
            MeasureOmniGiProbe(probe, PlaneScene(planes), measure, 1);
        std::printf("leak brightness with wall = %.4f, without wall = %.4f\n",
                    Brightness(with_wall.color), Brightness(no_wall.color));
        Check(Brightness(with_wall.color) < Brightness(no_wall.color) * 0.2f,
              "measurement does not see through walls");
        Check(std::fabs(with_wall.wall_distance - 1.0f) < 0.35f &&
                  with_wall.wall_normal[0] > 0.9f,
              "wall distance and open-side direction are recorded");
    }

    // Moving light: room radiance jumps 0.1 -> 1.0; repeated measure +
    // accumulate must reach 90% of the new bounce within 30 updates.
    {
        OmniGiProbe probe = ProbeAt(0.0f, 1.5f, 0.0f);
        const auto dim = PlaneScene(Room({0.1f, 0.1f, 0.1f}));
        const auto bright = PlaneScene(Room({1.0f, 1.0f, 1.0f}));
        AccumulateOmniGiMeasurement(
            probe, MeasureOmniGiProbe(probe, dim, measure, 2), settings);
        int frames = 0;
        while (Brightness(probe.color) < 0.1f + 0.9f * 0.9f && frames < 100) {
            AccumulateOmniGiMeasurement(
                probe, MeasureOmniGiProbe(probe, bright, measure, 2), settings);
            ++frames;
        }
        std::printf("moving light frames to 90%% = %d (pass <= 30)\n", frames);
        Check(frames <= 30, "measurement follows a moving light");
    }

    // Per-frame budget over a whole field: rays never exceed the cap.
    {
        std::vector<OmniGiProbe> probes;
        for (int i = 0; i < 1000; ++i) {
            probes.push_back(ProbeAt(static_cast<float>(i % 10),
                                     1.0f + static_cast<float>(i % 3),
                                     static_cast<float>(i % 7)));
        }
        OmniGiUpdateScheduler scheduler(settings.updates_per_frame);
        const auto query = PlaneScene(Room({0.4f, 0.3f, 0.2f}));
        std::size_t max_rays = 0;
        for (int frame = 0; frame < 20; ++frame) {
            const OmniGiFrameStats stats =
                MeasureOmniGiFrame(probes, query, settings, measure, scheduler);
            max_rays = std::max(max_rays, stats.rays_cast);
            Check(stats.probes_updated <= settings.updates_per_frame,
                  "frame updates within budget");
        }
        std::printf("frame rays max = %zu (cap %zu)\n", max_rays,
                    OmniGiRayBudgetPerFrame(settings, measure));
        Check(max_rays <= OmniGiRayBudgetPerFrame(settings, measure),
              "frame ray budget respected");
        std::size_t measured = 0;
        for (const auto& p : probes) {
            if (p.confidence > 0.0f) ++measured;
        }
        std::printf("probes measured after 20 frames = %zu/1000\n", measured);
        Check(measured == 1000, "whole field is measured in rotation");
    }

    std::printf(failures == 0 ? "ALL PASS\n" : "%d FAILURES\n", failures);
    return failures == 0 ? 0 : 1;
}
