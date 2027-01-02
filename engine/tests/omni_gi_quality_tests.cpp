// Omni-GI quality slice: directional bounce (first-order spherical
// harmonic), six axis wall distances with a lateral-spread wall test,
// and multi-bounce feedback. These numbers pin what got better: a
// surface facing the bounce source receives more than one facing
// away, a probe near the floor still respects the wall beside it, a
// small object's face does not become a wall, and light keeps
// bouncing past the first bounce under the same budgets. Third pass
// adds visible-bounce strength on a dark floor and view-focus update
// priority (unseen probes coarse, not stopped). Fourth pass adds
// per-probe direction counts by view priority and a black-material
// albedo estimate (Unity-parity look: smooth bounce, honest color,
// grounded dark materials). Fifth pass adds true material albedo
// to the GPU composite and a smoother probe interpolation kernel.
// Sixth pass adds directional occlusion grounding. Seventh pass
// adds spatial-gradient extrapolation, locality and coverage /
// strength retuning so walls and box fronts keep a natural
// near-to-far gradient instead of washing to flat pink.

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

    // ---- Visible bounce on a dark floor (third quality pass) ----------
    // The bounce passed every numeric test yet was barely visible in
    // the comparison image: the composite scaled by coverage (low
    // across most of a room) and by the dark base color itself
    // (double-darkening). Pin the visible result: a shadowed floor
    // at base 0.12 must gain clearly visible red, High must be
    // richer than Recommended, the far floor must still receive
    // spread bounce, and a surface facing away must stay calmer.
    const OmniGiColor dark_base{0.12f, 0.12f, 0.12f};
    const OmniGiVec3 floor_point{-1.0f, 0.0f, 0.0f};
    const OmniGiVec3 up{0.0f, 1.0f, 0.0f};
    const float dark_gain_rec =
        ApplyOmniGiToPixel(dark_base, floor_point, up, system.probes(),
                           recommended)[0] -
        dark_base[0];
    const float dark_gain_high =
        ApplyOmniGiToPixel(dark_base, floor_point, up, system.probes(),
                           high)[0] -
        dark_base[0];
    const float far_gain_rec =
        ApplyOmniGiToPixel(dark_base, OmniGiVec3{2.5f, 0.0f, 0.0f}, up,
                           system.probes(), recommended)[0] -
        dark_base[0];
    const float away_gain_rec =
        ApplyOmniGiToPixel(dark_base, point, OmniGiVec3{1.0f, 0.0f, 0.0f},
                           system.probes(), recommended)[0] -
        dark_base[0];
    const float facing_gain_rec =
        ApplyOmniGiToPixel(dark_base, point, OmniGiVec3{-1.0f, 0.0f, 0.0f},
                           system.probes(), recommended)[0] -
        dark_base[0];
    std::printf("dark floor red gain: Recommended %.3f, High %.3f, "
                "far floor %.3f, facing %.3f, away %.3f\n",
                dark_gain_rec, dark_gain_high, far_gain_rec,
                facing_gain_rec, away_gain_rec);
    Check(dark_gain_rec > 0.10f,
          "red bounce is visible on a dark floor (Recommended)");
    Check(dark_gain_high > dark_gain_rec * 1.2f,
          "High is visibly richer than Recommended on a dark floor");
    Check(far_gain_rec > 0.03f,
          "bounce spreads to the far side of the room");
    Check(away_gain_rec < facing_gain_rec * 0.6f,
          "back side stays calmer than the facing side");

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


    // ---- Narrow closet: sub-unit walls are recognized -----------------
    {
        OmniGiAutoScene closet{};
        closet.directional_intensity = 0.0f;
        closet.ambient = 0.2f;
        closet.boxes.push_back(Box({-0.5f, -0.1f, -0.5f}, {0.5f, 0.0f, 0.5f}, kWhite));
        closet.boxes.push_back(Box({-0.5f, 1.2f, -0.5f}, {0.5f, 1.3f, 0.5f}, kWhite));
        closet.boxes.push_back(Box({0.4f, 0.0f, -0.5f}, {0.5f, 1.2f, 0.5f}, kWhite));
        closet.boxes.push_back(Box({-0.5f, 0.0f, -0.5f}, {-0.4f, 1.2f, 0.5f}, kWhite));
        closet.boxes.push_back(Box({-0.5f, 0.0f, 0.4f}, {0.5f, 1.2f, 0.5f}, kWhite));
        closet.boxes.push_back(Box({-0.5f, 0.0f, -0.5f}, {0.5f, 1.2f, -0.4f}, kWhite));
        const OmniGiSceneQuery query =
            [&closet](const OmniGiVec3& origin, const OmniGiVec3& direction,
                      float max_distance) {
                return QueryOmniGiAutoScene(closet, origin, direction,
                                            max_distance);
            };
        OmniGiProbe probe{};
        probe.position = {0.0f, 0.6f, 0.0f};
        const OmniGiMeasurement m = MeasureOmniGiProbe(
            probe, query, DefaultOmniGiMeasureSettings(recommended), 1);
        std::printf("closet walls: +x %.2f -x %.2f +z %.2f (expect ~0.4)\n",
                    m.wall_distances[0], m.wall_distances[1],
                    m.wall_distances[4]);
        Check(m.wall_distances[0] > 0.15f && m.wall_distances[0] < 0.75f,
              "narrow closet +x wall recognized (was: leaked)");
        Check(m.wall_distances[1] > 0.15f && m.wall_distances[1] < 0.75f,
              "narrow closet -x wall recognized");
        probe.wall_distances = m.wall_distances;
        probe.confidence = 1.0f;
        const float across = OmniGiLeakFactor(
            probe, {0.9f, 0.6f, 0.0f}, recommended.leak_softness);
        std::printf("closet leak across wall %.3f\n", across);
        Check(across < 0.1f, "closet wall blocks leak to the next room");
    }

    // ---- Exact triangles: notch and rotated face ----------------------
    {
        OmniGiAutoScene scene{};
        scene.directional_intensity = 0.0f;
        scene.ambient = 0.1f;
        // Half wall at x=2 covering z[0,2] only: a bounding box of
        // this mesh would also cover z[-2,0] and block/light there.
        OmniGiAutoTriangle wall{};
        wall.vertices = {OmniGiVec3{2.0f, -2.0f, 0.0f},
                         OmniGiVec3{2.0f, 2.0f, 0.0f},
                         OmniGiVec3{2.0f, 2.0f, 2.0f}};
        wall.albedo = {1.0f, 0.1f, 0.1f};
        wall.emissive = {3.0f, 0.1f, 0.1f};
        scene.triangles.push_back(wall);
        wall.vertices = {OmniGiVec3{2.0f, -2.0f, 0.0f},
                         OmniGiVec3{2.0f, 2.0f, 2.0f},
                         OmniGiVec3{2.0f, -2.0f, 2.0f}};
        scene.triangles.push_back(wall);
        const OmniGiRayHit through_wall = QueryOmniGiAutoScene(
            scene, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}, 30.0f);
        const OmniGiRayHit through_notch = QueryOmniGiAutoScene(
            scene, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f, 0.0f}, 30.0f);
        std::printf("triangle wall: hit %d dist %.2f red %.2f; notch hit %d\n",
                    through_wall.hit ? 1 : 0, through_wall.distance,
                    through_wall.radiance[0], through_notch.hit ? 1 : 0);
        Check(through_wall.hit && std::abs(through_wall.distance - 2.0f) < 0.01f &&
                  through_wall.radiance[0] > 2.0f,
              "exact triangle hit with its own color");
        Check(!through_notch.hit,
              "ray through the notch misses (box approx would hit)");

        // Rotated face: normal must follow the real surface.
        OmniGiAutoScene rotated{};
        rotated.directional_intensity = 0.0f;
        rotated.ambient = 0.1f;
        OmniGiAutoTriangle ramp{};
        ramp.vertices = {OmniGiVec3{0.0f, 0.0f, -2.0f},
                         OmniGiVec3{2.0f, 2.0f, -2.0f},
                         OmniGiVec3{2.0f, 2.0f, 2.0f}};
        ramp.albedo = kWhite;
        rotated.triangles.push_back(ramp);
        ramp.vertices = {OmniGiVec3{0.0f, 0.0f, -2.0f},
                         OmniGiVec3{2.0f, 2.0f, 2.0f},
                         OmniGiVec3{0.0f, 0.0f, 2.0f}};
        rotated.triangles.push_back(ramp);
        const OmniGiRayHit ramp_hit = QueryOmniGiAutoScene(
            rotated, {1.0f, 3.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 30.0f);
        std::printf("rotated ramp: hit %d dist %.2f normal %.2f %.2f %.2f\n",
                    ramp_hit.hit ? 1 : 0, ramp_hit.distance,
                    ramp_hit.normal[0], ramp_hit.normal[1],
                    ramp_hit.normal[2]);
        Check(ramp_hit.hit && std::abs(ramp_hit.distance - 2.0f) < 0.05f &&
                  ramp_hit.normal[0] < -0.5f && ramp_hit.normal[1] > 0.5f,
              "rotated triangle: exact distance and tilted normal");

        // BVH scale: 4096 triangles, query still exact.
        OmniGiAutoScene many{};
        many.directional_intensity = 0.0f;
        many.ambient = 0.1f;
        for (int i = 0; i < 4096; ++i) {
            const float x = static_cast<float>(i % 64) * 0.25f;
            const float y = static_cast<float>(i / 64) * 0.25f;
            OmniGiAutoTriangle tri{};
            tri.vertices = {OmniGiVec3{x, y, 5.0f},
                            OmniGiVec3{x + 0.25f, y, 5.0f},
                            OmniGiVec3{x, y + 0.25f, 5.0f}};
            tri.albedo = kWhite;
            tri.emissive = {0.0f, 2.0f, 0.0f};
            many.triangles.push_back(tri);
        }
        const OmniGiRayHit far_hit = QueryOmniGiAutoScene(
            many, {8.0f, 8.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 30.0f);
        std::printf("bvh 4096 triangles: hit %d dist %.2f green %.2f\n",
                    far_hit.hit ? 1 : 0, far_hit.distance,
                    far_hit.radiance[1]);
        Check(far_hit.hit && std::abs(far_hit.distance - 5.0f) < 0.01f,
              "BVH query over 4096 triangles is exact");
    }

    // ---- Grid: candidates are local, result matches full scan ---------
    {
        std::vector<OmniGiProbe> field;
        for (int iz = 0; iz < 10; ++iz)
            for (int iy = 0; iy < 10; ++iy)
                for (int ix = 0; ix < 10; ++ix) {
                    OmniGiProbe probe{};
                    probe.position = {ix * 4.0f, iy * 4.0f, iz * 4.0f};
                    probe.color = {0.5f, 0.25f, 0.125f};
                    probe.confidence = 1.0f;
                    probe.wall_distances.fill(30.0f);
                    field.push_back(probe);
                }
        const OmniGiProbeGrid grid = BuildOmniGiProbeGrid(field, 3.0f);
        std::vector<std::uint32_t> candidates;
        const std::size_t added =
            OmniGiGridCandidates(grid, {16.0f, 16.0f, 16.0f}, candidates);
        const IndirectLightSample full = SampleOmniGiProbes(
            field, {16.0f, 16.0f, 16.0f}, OmniGiVec3{0.0f, 1.0f, 0.0f},
            recommended);
        const IndirectLightSample via_grid = SampleOmniGiProbes(
            field, grid, {16.0f, 16.0f, 16.0f},
            OmniGiVec3{0.0f, 1.0f, 0.0f}, recommended);
        std::printf("grid: %zu candidates of %zu probes; full %.3f grid %.3f\n",
                    added, field.size(), full.color[0], via_grid.color[0]);
        Check(added > 0 && added <= 64,
              "grid candidates are a small local fraction of the field");
        Check(std::abs(full.color[0] - via_grid.color[0]) < 0.01f,
              "grid sample matches full scan");
        const OmniGiPackedProbes packed_grid =
            PackOmniGiProbesWithGrid(field, 128, 3.0f);
        std::size_t cell_total = 0;
        for (const auto& cell : packed_grid.cells) cell_total += cell[1];
        std::printf("packed grid: %zu probes, %zu cells (%ux%ux%u)\n",
                    packed_grid.probes.size(), packed_grid.cells.size(),
                    packed_grid.dims[0], packed_grid.dims[1],
                    packed_grid.dims[2]);
        Check(packed_grid.probes.size() == 128 && cell_total == 128,
              "packed grid cell table covers every packed probe");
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
        Check(rec.max_probes == 128 && rec.measure_rays_per_frame == 1024 &&
                  rec.composite_scans_per_pixel == 128 &&
                  rec.composite_grid_cells_per_pixel == 27,
              "Recommended: 128 probes via grid, ray budget unchanged");
        Check(rec.probe_buffer_bytes == 128 * 128 &&
                  hi.probe_buffer_bytes == 256 * 128,
              "probe buffer is 128B per probe (16KB / 32KB)");
        Check(rec.feedback_probe_evals_per_frame_max == 1024 * 128 &&
                  hi.feedback_probe_evals_per_frame_max == 8192 * 256,
              "feedback evaluations are bounded by rays x probes");
        Check(rec.max_triangles == 8192,
              "exact-triangle scene cap is 8192 (BVH)");
    }

    // ---- View-focus update priority (third quality pass) --------------
    // Unseen places go coarse, not silent: with a camera focus, the
    // update budget concentrates on visible probes while behind /
    // far probes still refresh at a floored rate, so a camera turn
    // finds a live field and off-screen bounce keeps arriving.
    {
        std::vector<OmniGiProbe> field;
        for (int i = 0; i < 32; ++i) {
            OmniGiProbe front{}; // in view, near
            front.position = {static_cast<float>(i % 8) - 3.5f, 1.0f,
                              -4.0f - static_cast<float>(i / 8)};
            front.confidence = 1.0f;
            field.push_back(front);
            OmniGiProbe back{}; // behind the camera
            back.position = {static_cast<float>(i % 8) - 3.5f, 1.0f,
                             4.0f + static_cast<float>(i / 8)};
            back.confidence = 1.0f;
            field.push_back(back);
        }
        OmniGiViewFocus focus{};
        focus.position = {0.0f, 1.5f, 0.0f};
        focus.forward = {0.0f, 0.0f, -1.0f};
        focus.valid = true;
        const float front_priority = OmniGiProbePriority(field[0], focus);
        const float back_priority = OmniGiProbePriority(field[1], focus);
        OmniGiUpdateScheduler scheduler(8);
        std::size_t front_updates = 0, back_updates = 0;
        for (int frame = 0; frame < 60; ++frame) {
            for (std::size_t index : scheduler.SelectForFrame(field, focus)) {
                if (index % 2 == 0) ++front_updates; else ++back_updates;
                field[index].age_frames = 0;
            }
        }
        std::printf("view focus: priority front %.2f back %.2f; updates "
                    "in 60 frames front %zu back %zu\n",
                    front_priority, back_priority, front_updates,
                    back_updates);
        Check(front_priority > back_priority * 2.0f,
              "visible probes outrank unseen ones");
        Check(back_priority >= 0.15f,
              "unseen priority is floored, never zero");
        Check(front_updates > back_updates * 2,
              "budget concentrates on the visible field");
        Check(back_updates > 0,
              "unseen probes still refresh (coarse, not stopped)");
        Check(front_updates + back_updates == 60 * 8,
              "per-frame update budget unchanged by focus");
    }


    // ---- Direction counts by view priority (fourth quality pass) -----
    // Visible probes measure with more directions, unseen with
    // fewer, same total ray budget: density moves to the eye.
    {
        std::vector<OmniGiProbe> field;
        for (int i = 0; i < 32; ++i) {
            OmniGiProbe front{};
            front.position = {static_cast<float>(i % 8) - 3.5f, 1.0f,
                              -4.0f - static_cast<float>(i / 8)};
            front.confidence = 1.0f;
            field.push_back(front);
            OmniGiProbe back{};
            back.position = {static_cast<float>(i % 8) - 3.5f, 1.0f,
                             4.0f + static_cast<float>(i / 8)};
            back.confidence = 1.0f;
            field.push_back(back);
        }
        OmniGiViewFocus focus{};
        focus.position = {0.0f, 1.5f, 0.0f};
        focus.forward = {0.0f, 0.0f, -1.0f};
        focus.valid = true;
        std::size_t front_rays = 0, back_rays = 0;
        const OmniGiSceneQuery counting =
            [&](const OmniGiVec3& origin, const OmniGiVec3&, float) {
                if (origin[2] < 0.0f) ++front_rays; else ++back_rays;
                OmniGiRayHit hit{};
                hit.hit = true;
                hit.distance = 2.0f;
                hit.radiance = {0.3f, 0.2f, 0.1f};
                hit.normal = {0.0f, 1.0f, 0.0f};
                return hit;
            };
        OmniGiSettings frame_settings = recommended;
        frame_settings.updates_per_frame = 64;
        OmniGiUpdateScheduler scheduler(64);
        const OmniGiMeasureSettings measure =
            DefaultOmniGiMeasureSettings(recommended);
        const OmniGiFrameStats stats = MeasureOmniGiFrame(
            field, counting, frame_settings, measure, scheduler, focus);
        std::printf("direction counts: front rays %zu back rays %zu "
                    "total %zu (budget 1024) per-probe %zu..%zu\n",
                    front_rays, back_rays, stats.rays_cast,
                    stats.min_rays_per_probe, stats.max_rays_per_probe);
        Check(stats.rays_cast <= 1024,
              "direction redistribution keeps the 1024 ray budget");
        Check(front_rays > back_rays * 3 / 2,
              "visible probes measure with more directions");
        Check(stats.max_rays_per_probe > 16 &&
                  stats.min_rays_per_probe < 16,
              "finest probe exceeds base 16, coarsest below it");
        Check(OmniGiRaysForPriority(1.0f, 16) == 32 &&
                  OmniGiRaysForPriority(0.15f, 16) == 12 &&
                  OmniGiRaysForPriority(0.64f, 16) ==
                      OmniGiRaysForPriority(0.66f, 16),
              "ray counts quantized (no per-frame resampling jitter)");
        // Static camera: repeated frames give identical counts, so
        // direction sets do not churn (flicker guard).
        front_rays = back_rays = 0;
        OmniGiUpdateScheduler scheduler2(64);
        const OmniGiFrameStats stats2 = MeasureOmniGiFrame(
            field, counting, frame_settings, measure, scheduler2, focus);
        Check(stats2.rays_cast == stats.rays_cast &&
                  stats2.max_rays_per_probe == stats.max_rays_per_probe,
              "static camera keeps identical direction allocation");
    }

    // ---- Black material vs shadowed white floor (fourth pass) --------
    {
        const float est_black = OmniGiAlbedoEstimate(0.01f);
        const float est_white_shadow = OmniGiAlbedoEstimate(0.12f);
        const float est_pure_black = OmniGiAlbedoEstimate(0.0f);
        std::printf("albedo estimate: black(0.01) %.3f white-shadow"
                    "(0.12) %.3f pure-black %.3f (old floor 0.357/0.428)"
                    "\n", est_black, est_white_shadow, est_pure_black);
        Check(est_black < 0.18f,
              "near-black material no longer receives a third of bounce");
        Check(est_white_shadow > 0.40f,
              "shadowed white floor keeps visible bounce");
        Check(est_pure_black <= 0.05f, "pure black stays grounded");
        // Screen result in the color room, same point: black base
        // gains far less red than the shadowed white floor.
        const OmniGiColor black_base{0.01f, 0.01f, 0.01f};
        const float black_gain =
            ApplyOmniGiToPixel(black_base, floor_point, up,
                               system.probes(), recommended)[0] -
            black_base[0];
        std::printf("screen red gain: black %.3f white-shadow %.3f\n",
                    black_gain, dark_gain_rec);
        Check(black_gain < dark_gain_rec * 0.45f,
              "black surface gains much less bounce than white floor");
        Check(dark_gain_rec > 0.10f,
              "white shadowed floor bounce still visible");
        // True albedo path is exact both ways.
        const float true_black_gain =
            ApplyOmniGiToPixel(black_base, floor_point, up,
                               OmniGiColor{0.02f, 0.02f, 0.02f},
                               system.probes(), recommended)[0] -
            black_base[0];
        const float true_white_gain =
            ApplyOmniGiToPixel(dark_base, floor_point, up,
                               OmniGiColor{0.9f, 0.9f, 0.9f},
                               system.probes(), recommended)[0] -
            dark_base[0];
        std::printf("true albedo red gain: black %.3f white %.3f\n",
                    true_black_gain, true_white_gain);
        Check(true_black_gain < true_white_gain * 0.1f,
              "true albedo: black stays black, white receives bounce");
        Check(true_white_gain > dark_gain_rec,
              "true white albedo receives more than the estimate");
    }

    // ---- True albedo + smooth interpolation (fifth quality pass) -----
    {
        // Dark material in BRIGHT light: lit base is high, so the
        // estimate path would give it a large bounce; true albedo
        // keeps it grounded. White shadowed floor keeps its bounce.
        const OmniGiColor bright_base{0.8f, 0.8f, 0.8f};
        const float estimate_gain =
            ApplyOmniGiToPixel(bright_base, floor_point, up,
                               system.probes(), recommended)[0] -
            bright_base[0];
        const float true_dark_gain =
            ApplyOmniGiToPixel(bright_base, floor_point, up,
                               OmniGiColor{0.02f, 0.02f, 0.02f},
                               system.probes(), recommended)[0] -
            bright_base[0];
        const float true_white_gain =
            ApplyOmniGiToPixel(dark_base, floor_point, up,
                               OmniGiColor{0.9f, 0.9f, 0.9f},
                               system.probes(), recommended)[0] -
            dark_base[0];
        std::printf("fifth pass albedo: bright dark-material gain "
                    "estimate %.3f true %.3f, white shadow floor %.3f\n",
                    estimate_gain, true_dark_gain, true_white_gain);
        Check(true_dark_gain < estimate_gain * 0.1f,
              "true albedo grounds dark material in bright light");
        Check(true_white_gain > 0.10f,
              "true albedo keeps white shadowed floor bounce visible");

        // Smoothness: two probes (red / blue) 4 units apart, sample
        // the blend along the line between them. The old kernel
        // peaked at each probe; pin the largest adjacent step and
        // the kernel peak/mid-field values.
        std::vector<OmniGiProbe> pair(2);
        pair[0].position = {-2.0f, 1.0f, 0.0f};
        pair[0].color = {1.0f, 0.0f, 0.0f};
        pair[0].confidence = 1.0f;
        pair[0].wall_distance = 10.0f;
        pair[1].position = {2.0f, 1.0f, 0.0f};
        pair[1].color = {0.0f, 0.0f, 1.0f};
        pair[1].confidence = 1.0f;
        pair[1].wall_distance = 10.0f;
        float previous = -1.0f, max_step = 0.0f, total = 0.0f;
        for (int i = 0; i <= 80; ++i) {
            const float x = -2.0f + 4.0f * static_cast<float>(i) / 80.0f;
            const float red = SampleOmniGiProbes(
                                  pair, {x, 1.0f, 0.0f}, up, recommended)
                                  .color[0];
            if (previous >= 0.0f) {
                const float step = std::fabs(red - previous);
                if (step > max_step) max_step = step;
                total += step;
            }
            previous = red;
        }
        std::printf("smooth blend: max adjacent step %.4f over total "
                    "variation %.3f, kernel peak %.3f mid %.3f\n",
                    max_step, total, OmniGiProbeWeight(1.0f, 0.0f),
                    OmniGiProbeWeight(1.0f - 1.0f / 9.0f, 1.0f));
        Check(max_step < 0.05f,
              "probe blend has no visible step between neighbours");
        Check(total > 0.8f, "blend still crosses from red to blue");
        // Seventh pass locality raised the peak back to ~2.86
        // (still below the old blob kernel's 4) so nearest probes
        // lead and the field keeps its gradient; the max-step
        // check above pins that blending stays smooth.
        Check(OmniGiProbeWeight(1.0f, 0.0f) <= 2.9f,
              "kernel peak below old blob kernel (locality, no step)");
        Check(OmniGiProbeWeight(1.0f - 1.0f / 9.0f, 1.0f) > 0.55f,
              "kernel mid-field weight preserved (bounce not faded)");
    }

    // ---- Directional occlusion / grounding (sixth quality pass) -----
    {
        // One probe in a corner-ish spot: walls at x=-1 (minus side
        // distance 1) and z=-1, floor below, open elsewhere.
        OmniGiProbe probe{};
        probe.position = {0.0f, 1.0f, 0.0f};
        probe.color = {0.6f, 0.6f, 0.6f};
        probe.confidence = 1.0f;
        probe.wall_distance = 1.0f;
        // +x open, -x wall 1, +y open, -y floor 1, +z open, -z wall 1
        probe.wall_distances = {10.0f, 1.0f, 10.0f, 1.0f, 10.0f, 1.0f};
        const float corner_occ = OmniGiDirectionalOcclusion(
            probe, {-0.9f, 0.0f, -0.9f}, up);
        const float center_occ =
            OmniGiDirectionalOcclusion(probe, {0.0f, 0.0f, 0.0f}, up);
        const float open_occ =
            OmniGiDirectionalOcclusion(probe, {2.0f, 0.0f, 2.0f}, up);
        std::printf("grounding occlusion: corner %.3f center %.3f "
                    "open %.3f\n",
                    corner_occ, center_occ, open_occ);
        Check(corner_occ < center_occ * 0.85f,
              "corner receives less bounce than room center");
        Check(center_occ < open_occ,
              "nearby walls occlude more than open floor");
        Check(open_occ > 0.9f, "open floor keeps nearly full bounce");

        // In the measured color room, the floor gain at the corner
        // by the far wall must sit below the open-center gain, so
        // the room does not read as uniformly washed.
        const OmniGiColor base{0.12f, 0.12f, 0.12f};
        const float center_gain =
            Brightness(ApplyOmniGiToPixel(base, {0.0f, 0.0f, 0.0f}, up,
                                          kWhite, system.probes(),
                                          recommended)) -
            Brightness(base);
        const float corner_gain =
            Brightness(ApplyOmniGiToPixel(base, {3.2f, 0.0f, 2.2f}, up,
                                          kWhite, system.probes(),
                                          recommended)) -
            Brightness(base);
        std::printf("room floor gain: center %.3f corner %.3f "
                    "ratio %.3f\n",
                    center_gain, corner_gain,
                    center_gain > 0.0f ? corner_gain / center_gain
                                        : 0.0f);
        Check(center_gain > 0.05f, "center floor bounce stays visible");
        Check(corner_gain < center_gain,
              "corner floor gain below center (grounded, not washed)");
    }

    // ---- Gradient, not flat pink (seventh quality pass) --------------
    // The round-6 image washed the back wall and the box front to
    // one uniform pink: normalized blending averaged the same
    // probes everywhere and coverage saturated. Spatial gradient
    // extrapolation + locality + coverage 0.95 + eased tier
    // strength must keep a natural near-to-far falloff: back wall
    // strong near the red wall, calm at the far corner, box front
    // brighter on the red side, mean still clearly visible.
    {
        const OmniGiColor base{0.12f, 0.12f, 0.12f};
        auto red_gain = [&](OmniGiVec3 point, OmniGiVec3 normal) {
            return ApplyOmniGiToPixel(base, point, normal, kWhite,
                                      system.probes(), recommended)[0] -
                   base[0];
        };
        float wall[13];
        double mean = 0.0;
        for (int i = 0; i < 13; ++i) {
            wall[i] = red_gain({-3.0f + 0.5f * i, 1.5f, -3.0f},
                               {0.0f, 0.0f, 1.0f});
            mean += wall[i];
        }
        mean /= 13.0;
        double var = 0.0;
        for (float v : wall) var += (v - mean) * (v - mean);
        const double wall_cv = std::sqrt(var / 13.0) / mean;
        // Box front measured in a scene that actually has the box
        // (probes inside it are removed, as in the comparison
        // image), white box left-of-center, black box right.
        OmniGiAutoScene box_scene = ColorRoom();
        box_scene.boxes.push_back(
            Box({-0.8f, 0.0f, -1.6f}, {0.8f, 1.1f, -0.6f}, kWhite));
        box_scene.boxes.push_back(Box({1.6f, 0.0f, -1.4f},
                                      {2.4f, 0.8f, -0.6f},
                                      {0.02f, 0.02f, 0.02f}));
        OmniGiAutoSystem box_system(recommended);
        for (int frame = 0; frame < 41; ++frame)
            box_system.Frame(box_scene);
        float front[10];
        double front_mean = 0.0;
        for (int i = 0; i < 10; ++i) {
            front[i] =
                ApplyOmniGiToPixel(base, {-0.72f + 0.16f * i, 0.55f, -0.6f},
                                   {0.0f, 0.0f, 1.0f}, kWhite,
                                   box_system.probes(), recommended)[0] -
                base[0];
            front_mean += front[i];
        }
        front_mean /= 10.0;
        double front_var = 0.0;
        for (float v : front)
            front_var += (v - front_mean) * (v - front_mean);
        const double front_cv =
            std::sqrt(front_var / 10.0) / front_mean;
        std::printf("gradient: back wall mean %.3f cv %.3f near %.3f "
                    "far %.3f ratio %.2f; box front mean %.3f cv %.3f "
                    "left %.3f right %.3f ratio %.2f\n",
                    mean, wall_cv, wall[0], wall[12],
                    wall[12] > 0.0f ? wall[0] / wall[12] : 0.0f,
                    front_mean, front_cv, front[0], front[9],
                    front[9] > 0.0f ? front[0] / front[9] : 0.0f);
        Check(mean > 0.10f, "back wall bounce still clearly visible");
        Check(wall_cv > 0.35f,
              "back wall has a gradient, not uniform pink");
        Check(wall[0] > wall[12] * 3.0f,
              "back wall falls off near-to-far from the red wall");
        Check(front_mean > 0.10f, "box front bounce visible");
        Check(front_cv > 0.08f,
              "box front has a gradient, not flat pink");
        Check(front[0] > front[9] * 1.3f,
              "box front brighter on the red-wall side");
        // Spatial extrapolation unit check: same probe, point
        // toward the source vs away from it.
        OmniGiProbe probe{};
        probe.position = {0.0f, 1.0f, 0.0f};
        probe.color = {0.5f, 0.2f, 0.2f};
        probe.gradient[0] = {-0.6f, 0.0f, 0.0f}; // red grows toward -x
        probe.confidence = 1.0f;
        const float toward = EvaluateOmniGiProbeAt(
            probe, {-1.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 2.0f)[0];
        const float away = EvaluateOmniGiProbeAt(
            probe, {1.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 2.0f)[0];
        std::printf("spatial gradient: toward source %.3f away %.3f\n",
                    toward, away);
        Check(toward > 0.5f && away < 0.5f && toward > away * 1.3f,
              "offset toward the source receives more bounce");
    }

    if (failures == 0)
        std::printf("omni_gi_quality_tests: all passed\n");
    return failures == 0 ? 0 : 1;
}
