// Omni-GI quality slice: directional bounce (first-order spherical
// harmonic), six axis wall distances with a lateral-spread wall test,
// and multi-bounce feedback. These numbers pin what got better: a
// surface facing the bounce source receives more than one facing
// away, a probe near the floor still respects the wall beside it, a
// small object's face does not become a wall, and light keeps
// bouncing past the first bounce under the same budgets.

#include "roe_omni_gi_auto.h"

#include <cmath>
#include <cstdio>

namespace {

int failures = 0;

void Check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}

using namespace roe;

OmniGiAutoBox Box(OmniGiVec3 lo, OmniGiVec3 hi, OmniGiColor albedo,
                  OmniGiColor emissive = {0.0f, 0.0f, 0.0f}) {
    OmniGiAutoBox box{};
    box.min = lo;
    box.max = hi;
    box.albedo = albedo;
    box.emissive = emissive;
    return box;
}

const OmniGiColor kWhite{1.0f, 1.0f, 1.0f};

// Closed room x[-4,4] y[0,3] z[-3,3], white except the emissive red
// -x wall (same room as the automatic-loop tests).
OmniGiAutoScene ColorRoom() {
    OmniGiAutoScene scene{};
    scene.directional_intensity = 0.0f;
    scene.ambient = 0.05f;
    scene.boxes.push_back(Box({-4.1f, -0.1f, -3.1f}, {4.1f, 0.0f, 3.1f}, kWhite));
    scene.boxes.push_back(Box({-4.1f, 3.0f, -3.1f}, {4.1f, 3.1f, 3.1f}, kWhite));
    scene.boxes.push_back(Box({-4.1f, 0.0f, -3.1f}, {-4.0f, 3.0f, 3.1f},
                              {1.0f, 0.1f, 0.1f}, {2.5f, 0.15f, 0.15f}));
    scene.boxes.push_back(Box({4.0f, 0.0f, -3.1f}, {4.1f, 3.0f, 3.1f}, kWhite));
    scene.boxes.push_back(Box({-4.1f, 0.0f, -3.1f}, {4.1f, 3.0f, -3.0f}, kWhite));
    scene.boxes.push_back(Box({-4.1f, 0.0f, 3.0f}, {4.1f, 3.0f, 3.1f}, kWhite));
    scene.point_lights.push_back({{0.0f, 2.5f, 0.0f}, kWhite, 6.0f});
    return scene;
}

float Brightness(const OmniGiColor& c) { return c[0] + c[1] + c[2]; }

} // namespace

int main() {
    const OmniGiSettings recommended = DefaultOmniGiSettings(false, false);
    const OmniGiSettings high = DefaultOmniGiSettings(false, true);
    const OmniGiSettings off = DefaultOmniGiSettings(true, true);

    // ---- Directional bounce in the color room -------------------------
    OmniGiAutoSystem system(recommended);
    const OmniGiAutoScene room = ColorRoom();
    system.Frame(room);
    // Far side of the room: direct bounce from the red wall is weak
    // here, so growth over frames is the multi-bounce feedback.
    const float first_bounce = Brightness(
        SampleOmniGiProbes(system.probes(), {2.5f, 0.0f, 0.0f},
                           OmniGiVec3{0.0f, 1.0f, 0.0f}, recommended)
            .color);
    for (int frame = 0; frame < 40; ++frame) system.Frame(room);

    const OmniGiVec3 point{-1.0f, 1.0f, 0.0f};
    const IndirectLightSample facing_red = SampleOmniGiProbes(
        system.probes(), point, OmniGiVec3{-1.0f, 0.0f, 0.0f}, recommended);
    const IndirectLightSample floor_like = SampleOmniGiProbes(
        system.probes(), point, OmniGiVec3{0.0f, 1.0f, 0.0f}, recommended);
    const IndirectLightSample facing_away = SampleOmniGiProbes(
        system.probes(), point, OmniGiVec3{1.0f, 0.0f, 0.0f}, recommended);
    std::printf("directional red: facing red wall %.3f, floor %.3f, "
                "facing away %.3f (ratio %.2f)\n",
                facing_red.color[0], floor_like.color[0],
                facing_away.color[0],
                facing_away.color[0] > 0.0f
                    ? facing_red.color[0] / facing_away.color[0]
                    : 0.0f);
    Check(facing_red.color[0] > floor_like.color[0] &&
              floor_like.color[0] > facing_away.color[0],
          "bounce depends on surface direction (not a round blob)");
    Check(facing_red.color[0] > facing_away.color[0] * 1.5f,
          "facing the source receives at least 1.5x the red bounce");

    // Screen composite with normals shows the same directionality.
    const OmniGiColor base{0.2f, 0.2f, 0.2f};
    const OmniGiColor lit_facing = ApplyOmniGiToPixel(
        base, point, OmniGiVec3{-1.0f, 0.0f, 0.0f}, system.probes(),
        recommended);
    const OmniGiColor lit_away = ApplyOmniGiToPixel(
        base, point, OmniGiVec3{1.0f, 0.0f, 0.0f}, system.probes(),
        recommended);
    std::printf("screen red gain: facing %.3f, away %.3f\n",
                lit_facing[0] - base[0], lit_away[0] - base[0]);
    Check(lit_facing[0] > lit_away[0] + 0.02f,
          "screen composite is directional too");
    Check(ApplyOmniGiToPixel(base, point, OmniGiVec3{-1.0f, 0.0f, 0.0f},
                             system.probes(), off) == base,
          "Off with normal returns base unchanged (Fast Test)");

    // ---- Multi-bounce feedback ----------------------------------------
    const float converged = Brightness(
        SampleOmniGiProbes(system.probes(), {2.5f, 0.0f, 0.0f},
                           OmniGiVec3{0.0f, 1.0f, 0.0f}, recommended)
            .color);
    std::printf("multi-bounce: floor brightness first frame %.3f -> "
                "converged %.3f (x%.2f)\n",
                first_bounce, converged,
                first_bounce > 0.0f ? converged / first_bounce : 0.0f);
    Check(converged > first_bounce * 1.15f,
          "light keeps bouncing past the first bounce");

    // ---- Uniform environment has no direction --------------------------
    {
        OmniGiProbe probe{};
        probe.position = {0.0f, 0.0f, 0.0f};
        OmniGiMeasureSettings measure =
            DefaultOmniGiMeasureSettings(recommended);
        measure.environment = {0.4f, 0.4f, 0.4f};
        const OmniGiSceneQuery sky =
            [](const OmniGiVec3&, const OmniGiVec3&, float) {
                return OmniGiRayHit{};
            };
        const OmniGiMeasurement m =
            MeasureOmniGiProbe(probe, sky, measure, 0);
        probe.color = m.color;
        probe.gradient = m.gradient;
        const OmniGiColor up =
            EvaluateOmniGiProbe(probe, {0.0f, 1.0f, 0.0f});
        const OmniGiColor side =
            EvaluateOmniGiProbe(probe, {1.0f, 0.0f, 0.0f});
        std::printf("uniform env: up %.3f side %.3f gradient %.4f\n",
                    up[0], side[0], m.gradient[0][0]);
        Check(std::abs(up[0] - 0.4f) < 0.01f &&
                  std::abs(side[0] - 0.4f) < 0.01f,
              "uniform environment measures the same from every side");
    }

    // ---- Six wall directions: floor-close probe still respects wall ---
    {
        OmniGiProbe probe{};
        probe.position = {0.0f, 0.3f, 0.0f}; // hovering just above floor
        probe.color = {1.0f, 0.2f, 0.2f};
        probe.confidence = 1.0f;
        probe.wall_distance = 0.3f; // nearest surface is the floor
        probe.wall_normal = {0.0f, 1.0f, 0.0f};
        probe.wall_distances = {1.0f, 30.0f, 30.0f, 0.3f, 30.0f, 30.0f};
        const float across = OmniGiLeakFactor(
            probe, {2.0f, 0.3f, 0.0f}, recommended.leak_softness);
        const float same_side = OmniGiLeakFactor(
            probe, {0.5f, 0.0f, 0.0f}, recommended.leak_softness);
        OmniGiProbe legacy = probe;
        legacy.wall_distances.fill(-1.0f); // old single-plane behaviour
        const float legacy_across = OmniGiLeakFactor(
            legacy, {2.0f, 0.3f, 0.0f}, recommended.leak_softness);
        std::printf("wall directions: across wall %.3f (legacy %.3f), "
                    "same side %.3f\n",
                    across, legacy_across, same_side);
        Check(across < 0.05f,
              "wall beside a floor-close probe blocks leak sideways");
        Check(legacy_across > 0.5f,
              "single nearest plane leaked here (the old weakness)");
        Check(same_side > 0.4f,
              "same-side floor point still receives the bounce");
    }

    // ---- Measurement: divider is a wall, small lamp face is not -------
    {
        OmniGiAutoScene scene = ColorRoom();
        scene.boxes.push_back(
            Box({-0.1f, 0.0f, -3.0f}, {0.1f, 3.0f, 3.0f}, kWhite));
        const OmniGiSceneQuery query =
            [&scene](const OmniGiVec3& origin, const OmniGiVec3& direction,
                     float max_distance) {
                return QueryOmniGiAutoScene(scene, origin, direction,
                                            max_distance);
            };
        OmniGiProbe probe{};
        probe.position = {-1.1f, 0.9f, 0.0f};
        const OmniGiMeasurement m = MeasureOmniGiProbe(
            probe, query, DefaultOmniGiMeasureSettings(recommended), 3);
        std::printf("divider wall +x distance %.2f (expect ~1.0), "
                    "floor -y %.2f (expect ~0.9)\n",
                    m.wall_distances[0], m.wall_distances[3]);
        Check(std::abs(m.wall_distances[0] - 1.0f) < 0.35f,
              "divider registers as the +x wall");
        Check(std::abs(m.wall_distances[3] - 0.9f) < 0.35f,
              "floor registers as the -y wall at the same time");

        OmniGiAutoScene lamp_scene = ColorRoom();
        lamp_scene.boxes.push_back(Box({2.1f, 0.6f, -0.4f},
                                       {2.9f, 1.4f, 0.4f}, kWhite,
                                       {6.0f, 0.4f, 0.4f}));
        const OmniGiSceneQuery lamp_query =
            [&lamp_scene](const OmniGiVec3& origin,
                          const OmniGiVec3& direction, float max_distance) {
                return QueryOmniGiAutoScene(lamp_scene, origin, direction,
                                            max_distance);
            };
        OmniGiProbe lamp_probe{};
        lamp_probe.position = {0.9f, 0.9f, 0.0f};
        const OmniGiMeasurement lm = MeasureOmniGiProbe(
            lamp_probe, lamp_query,
            DefaultOmniGiMeasureSettings(recommended), 3);
        std::printf("lamp face +x wall distance %.2f (open = 30), "
                    "red gradient x %.3f\n",
                    lm.wall_distances[0], lm.gradient[0][0]);
        Check(lm.wall_distances[0] > 3.0f,
              "small lamp face does not become an infinite wall plane");
        Check(lm.gradient[0][0] > 0.1f,
              "gradient points toward the red lamp");
    }

    // ---- Packed layout and cost bounds ---------------------------------
    {
        const std::vector<OmniGiGpuProbe> packed =
            PackOmniGiProbesForScreen(system.probes(), 64);
        Check(!packed.empty() && packed.front().wall_distances_b[2] == 1.0f,
              "packed probes carry measured axis wall distances");
        const OmniGiAutoCostEstimate rec =
            EstimateOmniGiAutoCost(recommended);
        const OmniGiAutoCostEstimate hi = EstimateOmniGiAutoCost(high);
        std::printf("cost: Recommended buffer %zuB feedback evals <=%zu; "
                    "High buffer %zuB feedback evals <=%zu\n",
                    rec.probe_buffer_bytes,
                    rec.feedback_probe_evals_per_frame_max,
                    hi.probe_buffer_bytes,
                    hi.feedback_probe_evals_per_frame_max);
        Check(rec.max_probes == 64 && rec.measure_rays_per_frame == 1024 &&
                  rec.composite_scans_per_pixel == 64,
              "Recommended caps unchanged by the quality slice");
        Check(rec.probe_buffer_bytes == 64 * 128 &&
                  hi.probe_buffer_bytes == 256 * 128,
              "probe buffer is 128B per probe (8KB / 32KB)");
        Check(rec.feedback_probe_evals_per_frame_max == 1024 * 64 &&
                  hi.feedback_probe_evals_per_frame_max == 8192 * 256,
              "feedback evaluations are bounded by rays x probes");
    }

    if (failures == 0)
        std::printf("omni_gi_quality_tests: all passed\n");
    return failures == 0 ? 0 : 1;
}
