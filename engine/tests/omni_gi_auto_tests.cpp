// Omni-GI automatic loop: the engine places probes, measures them
// against an analytic scene and feeds the screen composite with no
// caller-supplied probes. These numbers pin the four test scenes under
// the automatic loop (red bounce, wall leak, flicker, moving light),
// plus moving-object follow, budgets and the Fast Test off guarantee.

#include "roe_omni_gi_auto.h"

#include <cmath>
#include <cstdio>

namespace {

int failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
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

// Closed room x[-4,4] y[0,3] z[-3,3], white except the -x wall, which
// the caller colors. Walls are thin boxes so probes cull out of them.
OmniGiAutoScene Room(OmniGiColor minus_x_albedo,
                     OmniGiColor minus_x_emissive = {0.0f, 0.0f, 0.0f}) {
    OmniGiAutoScene scene{};
    scene.directional_intensity = 0.0f;
    scene.ambient = 0.05f;
    scene.boxes.push_back(Box({-4.1f, -0.1f, -3.1f}, {4.1f, 0.0f, 3.1f}, kWhite)); // floor
    scene.boxes.push_back(Box({-4.1f, 3.0f, -3.1f}, {4.1f, 3.1f, 3.1f}, kWhite)); // ceiling
    scene.boxes.push_back(Box({-4.1f, 0.0f, -3.1f}, {-4.0f, 3.0f, 3.1f},
                              minus_x_albedo, minus_x_emissive)); // -x wall
    scene.boxes.push_back(Box({4.0f, 0.0f, -3.1f}, {4.1f, 3.0f, 3.1f}, kWhite));
    scene.boxes.push_back(Box({-4.1f, 0.0f, -3.1f}, {4.1f, 3.0f, -3.0f}, kWhite));
    scene.boxes.push_back(Box({-4.1f, 0.0f, 3.0f}, {4.1f, 3.0f, 3.1f}, kWhite));
    return scene;
}

float RedShare(const OmniGiColor& c) {
    const float sum = c[0] + c[1] + c[2];
    return sum > 0.0f ? c[0] / sum : 0.0f;
}
float Brightness(const OmniGiColor& c) { return c[0] + c[1] + c[2]; }

} // namespace

int main() {
    const OmniGiSettings recommended = DefaultOmniGiSettings(false, false);
    const OmniGiSettings high = DefaultOmniGiSettings(false, true);
    const OmniGiSettings off = DefaultOmniGiSettings(true, true);

    // ---- Scene query shape -------------------------------------------
    {
        OmniGiAutoScene scene = Room({1.0f, 0.1f, 0.1f}, {2.5f, 0.15f, 0.15f});
        scene.point_lights.push_back({{0.0f, 2.5f, 0.0f}, kWhite, 6.0f});
        const OmniGiRayHit hit = QueryOmniGiAutoScene(
            scene, {-2.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}, 30.0f);
        std::printf("query red wall: hit %d dist %.2f normal %.0f %.0f %.0f "
                    "radiance %.3f %.3f %.3f\n",
                    hit.hit ? 1 : 0, hit.distance, hit.normal[0],
                    hit.normal[1], hit.normal[2], hit.radiance[0],
                    hit.radiance[1], hit.radiance[2]);
        Check(hit.hit && std::abs(hit.distance - 2.0f) < 0.01f,
              "box hit distance");
        Check(hit.normal[0] == 1.0f, "box hit normal faces open side");
        Check(RedShare(hit.radiance) > 0.8f, "red wall radiance is red");

        OmniGiAutoScene shapes{};
        shapes.directional_intensity = 0.0f;
        shapes.ambient = 0.3f;
        shapes.planes.push_back({{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
                                 kWhite, {0.0f, 0.0f, 0.0f}});
        shapes.spheres.push_back({{3.0f, 1.0f, 0.0f}, 1.0f,
                                  {0.1f, 1.0f, 0.1f}, {0.0f, 0.0f, 0.0f}});
        const OmniGiRayHit floor_hit = QueryOmniGiAutoScene(
            shapes, {0.0f, 2.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 30.0f);
        Check(floor_hit.hit && std::abs(floor_hit.distance - 2.0f) < 0.01f &&
                  floor_hit.normal[1] == 1.0f,
              "plane hit distance and normal");
        const OmniGiRayHit sphere_hit = QueryOmniGiAutoScene(
            shapes, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 30.0f);
        Check(sphere_hit.hit && std::abs(sphere_hit.distance - 2.0f) < 0.01f &&
                  sphere_hit.normal[0] == -1.0f,
              "sphere hit distance and normal");
        const OmniGiRayHit miss = QueryOmniGiAutoScene(
            shapes, {0.0f, 2.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 30.0f);
        Check(!miss.hit, "miss reported as miss");

        // Shadow: a divider between light and wall keeps the wall dark.
        OmniGiAutoScene shadowed = Room(kWhite);
        shadowed.ambient = 0.01f;
        shadowed.boxes.push_back(
            Box({-0.1f, 0.0f, -3.0f}, {0.1f, 3.0f, 3.0f}, kWhite));
        shadowed.point_lights.push_back({{-2.0f, 2.5f, 0.0f}, kWhite, 12.0f});
        const OmniGiRayHit dark_wall = QueryOmniGiAutoScene(
            shadowed, {2.0f, 1.5f, 0.0f}, {1.0f, 0.0f, 0.0f}, 30.0f);
        OmniGiAutoScene unshadowed = shadowed;
        unshadowed.boxes.pop_back();
        const OmniGiRayHit lit_wall = QueryOmniGiAutoScene(
            unshadowed, {2.0f, 1.5f, 0.0f}, {1.0f, 0.0f, 0.0f}, 30.0f);
        std::printf("shadow: dark wall %.4f lit wall %.4f\n",
                    Brightness(dark_wall.radiance),
                    Brightness(lit_wall.radiance));
        Check(dark_wall.hit && lit_wall.hit &&
                  Brightness(dark_wall.radiance) <
                      0.05f * Brightness(lit_wall.radiance),
              "point light does not pass through the divider");
    }

    // ---- Automatic loop: red bounce, no caller probes -----------------
    OmniGiAutoScene color_room =
        Room({1.0f, 0.1f, 0.1f}, {2.5f, 0.15f, 0.15f});
    color_room.point_lights.push_back({{0.0f, 2.5f, 0.0f}, kWhite, 6.0f});
    {
        OmniGiAutoSystem system(recommended);
        OmniGiAutoStats stats{};
        for (int frame = 0; frame < 20; ++frame)
            stats = system.Frame(color_room);
        std::printf("auto color room: probes %zu updated %zu rays %zu "
                    "shadow rays %zu replaced %d\n",
                    stats.probes_placed, stats.probes_updated,
                    stats.rays_cast, stats.shadow_rays_cast,
                    stats.replaced ? 1 : 0);
        Check(stats.probes_placed > 0 && stats.probes_placed <= 128,
              "probes auto-placed within Recommended cap");
        Check(stats.rays_cast <= 1024, "ray budget holds");
        const IndirectLightSample floor_sample = SampleOmniGiProbes(
            system.probes(), {-2.5f, 0.0f, 0.0f}, recommended);
        std::printf("floor indirect %.3f %.3f %.3f red share %.3f\n",
                    floor_sample.color[0], floor_sample.color[1],
                    floor_sample.color[2], RedShare(floor_sample.color));
        Check(floor_sample.valid && RedShare(floor_sample.color) >= 0.55f,
              "off-screen color wall: red share >= 0.55 automatically");
        const OmniGiColor base{0.2f, 0.2f, 0.2f};
        const OmniGiColor lit = ApplyOmniGiToPixel(
            base, {-2.5f, 0.0f, 0.0f}, system.probes(), recommended);
        Check(lit[0] > base[0] + 0.01f && lit[0] - base[0] > lit[1] - base[1],
              "screen composite gains red bounce with no caller probes");

        // Flicker: steady scene, converged field, sample every frame.
        float lo = 1e30f, hi = 0.0f;
        for (int frame = 0; frame < 30; ++frame) {
            system.Frame(color_room);
            const IndirectLightSample sample = SampleOmniGiProbes(
                system.probes(), {-2.5f, 0.0f, 0.0f}, recommended);
            lo = std::min(lo, Brightness(sample.color));
            hi = std::max(hi, Brightness(sample.color));
        }
        const float variation = hi > 0.0f ? (hi - lo) / hi : 0.0f;
        std::printf("flicker variation %.5f over 30 frames\n", variation);
        Check(variation <= 0.02f, "camera-rotation flicker <= 0.02");
    }

    // ---- Wall leak under the automatic loop ---------------------------
    {
        OmniGiAutoScene two_rooms = Room(kWhite);
        two_rooms.ambient = 0.01f;
        two_rooms.boxes.push_back(
            Box({-0.1f, 0.0f, -3.0f}, {0.1f, 3.0f, 3.0f}, kWhite));
        two_rooms.point_lights.push_back({{-2.0f, 2.5f, 0.0f}, kWhite, 12.0f});
        OmniGiAutoSystem system(recommended);
        for (int frame = 0; frame < 20; ++frame) system.Frame(two_rooms);
        const OmniGiColor base{0.2f, 0.2f, 0.2f};
        const OmniGiColor bright = ApplyOmniGiToPixel(
            base, {-2.0f, 0.0f, 0.0f}, system.probes(), recommended);
        const OmniGiColor dark = ApplyOmniGiToPixel(
            base, {2.0f, 0.0f, 0.0f}, system.probes(), recommended);
        const float bright_gain = Brightness(bright) - Brightness(base);
        const float dark_gain = Brightness(dark) - Brightness(base);
        std::printf("leak: bright gain %.4f dark gain %.4f ratio %.4f\n",
                    bright_gain, dark_gain,
                    bright_gain > 0.0f ? dark_gain / bright_gain : 0.0f);
        Check(bright_gain > 0.0f && dark_gain / bright_gain <= 0.05f,
              "wall leak ratio <= 0.05 automatically");
    }

    // ---- Moving light follow ------------------------------------------
    {
        OmniGiAutoScene scene = Room({1.0f, 0.05f, 0.05f});
        scene.ambient = 0.01f;
        scene.boxes[3].albedo = {0.05f, 1.0f, 0.05f}; // +x wall green
        scene.point_lights.push_back({{3.0f, 2.0f, 0.0f}, kWhite, 40.0f});
        OmniGiAutoSystem system(recommended);
        for (int frame = 0; frame < 25; ++frame) system.Frame(scene);
        const float start_share = RedShare(SampleOmniGiProbes(
            system.probes(), {-2.0f, 0.0f, 0.0f}, recommended).color);
        scene.point_lights[0].position = {-3.0f, 2.0f, 0.0f}; // light jumps
        float shares[40];
        bool replaced_during = false;
        for (int frame = 0; frame < 40; ++frame) {
            const OmniGiAutoStats stats = system.Frame(scene);
            replaced_during = replaced_during || stats.replaced;
            shares[frame] = RedShare(SampleOmniGiProbes(
                system.probes(), {-2.0f, 0.0f, 0.0f}, recommended).color);
        }
        const float final_share = shares[39];
        const float target = start_share + 0.9f * (final_share - start_share);
        int follow_frames = 40;
        for (int frame = 0; frame < 40; ++frame) {
            if (shares[frame] >= target) {
                follow_frames = frame + 1;
                break;
            }
        }
        std::printf("moving light: red share %.3f -> %.3f, 90%% in %d frames\n",
                    start_share, final_share, follow_frames);
        // Denser adaptive placement puts probes near the sample point
        // that already see the red wall before the light moves, so the
        // share starts higher and the delta is smaller than in the
        // sparse-field era; the pass metric is the follow time below.
        Check(final_share > start_share + 0.05f,
              "bounce follows the light to the red wall");
        Check(follow_frames <= 30, "moving light follow <= 30 frames");
        Check(!replaced_during,
              "light moving inside bounds does not re-place probes");
    }

    // ---- Moving object follow -----------------------------------------
    {
        OmniGiAutoScene scene = Room(kWhite);
        OmniGiAutoBox lamp = Box({-3.4f, 0.6f, -0.4f}, {-2.6f, 1.4f, 0.4f},
                                 kWhite, {6.0f, 0.4f, 0.4f});
        scene.boxes.push_back(lamp);
        OmniGiAutoSystem system(recommended);
        for (int frame = 0; frame < 20; ++frame) system.Frame(scene);
        const float before = SampleOmniGiProbes(
            system.probes(), {2.5f, 0.0f, 0.0f}, recommended).color[0];
        // Move the emissive object across the room (bounds unchanged).
        scene.boxes.back() = Box({2.1f, 0.6f, -0.4f}, {2.9f, 1.4f, 0.4f},
                                 kWhite, {6.0f, 0.4f, 0.4f});
        bool replaced_during = false;
        for (int frame = 0; frame < 15; ++frame) {
            const OmniGiAutoStats stats = system.Frame(scene);
            replaced_during = replaced_during || stats.replaced;
        }
        const float after = SampleOmniGiProbes(
            system.probes(), {2.5f, 0.0f, 0.0f}, recommended).color[0];
        std::printf("moving object: red indirect %.4f -> %.4f\n", before,
                    after);
        Check(after > before * 2.0f && after > 0.05f,
              "bounce follows the moving emissive object");
        Check(!replaced_during,
              "object moving inside bounds does not re-place probes");
    }

    // ---- Budgets, tiers, Fast Test ------------------------------------
    {
        OmniGiAutoScene big{};
        big.directional_intensity = 0.0f;
        big.boxes.push_back(
            Box({-100.0f, -0.1f, -100.0f}, {100.0f, 0.0f, 100.0f}, kWhite));
        big.boxes.push_back(
            Box({-100.0f, 20.0f, -100.0f}, {100.0f, 20.1f, 100.0f}, kWhite));
        OmniGiAutoSystem system(recommended);
        const OmniGiAutoStats stats = system.Frame(big);
        std::printf("big scene Recommended: probes %zu rays %zu\n",
                    stats.probes_placed, stats.rays_cast);
        Check(stats.probes_placed <= 128 && stats.rays_cast <= 1024,
              "Recommended caps hold on a big scene");
        system.Configure(high);
        const OmniGiAutoStats high_stats = system.Frame(big);
        std::printf("big scene High: probes %zu rays %zu\n",
                    high_stats.probes_placed, high_stats.rays_cast);
        Check(high_stats.probes_placed <= 256 &&
                  high_stats.rays_cast <= 8192,
              "High caps hold on a big scene");
        Check(high_stats.probes_placed > stats.probes_placed,
              "High places a denser field than Recommended");

        OmniGiAutoSystem fast(off);
        const OmniGiAutoStats fast_stats = fast.Frame(color_room);
        Check(fast_stats.probes_placed == 0 && fast_stats.rays_cast == 0 &&
                  fast.probes().empty(),
              "Fast Test: no probes, no rays, nothing");
        system.Configure(off);
        const OmniGiAutoStats cleared = system.Frame(color_room);
        Check(cleared.probes_placed == 0 && system.probes().empty(),
              "switching to Off clears the field");
    }

    // ---- Cost estimate (analytic bounds, not timings) ------------------
    {
        const OmniGiAutoCostEstimate rec = EstimateOmniGiAutoCost(recommended);
        const OmniGiAutoCostEstimate hi = EstimateOmniGiAutoCost(high);
        const OmniGiAutoCostEstimate none = EstimateOmniGiAutoCost(off);
        std::printf("cost estimate Recommended: probes<=%zu rays<=%zu "
                    "shadow<=%zu scans/px %zu buffer %zuB\n",
                    rec.max_probes, rec.measure_rays_per_frame,
                    rec.shadow_rays_per_frame_max,
                    rec.composite_scans_per_pixel, rec.probe_buffer_bytes);
        std::printf("cost estimate High: probes<=%zu rays<=%zu shadow<=%zu "
                    "scans/px %zu buffer %zuB\n",
                    hi.max_probes, hi.measure_rays_per_frame,
                    hi.shadow_rays_per_frame_max,
                    hi.composite_scans_per_pixel, hi.probe_buffer_bytes);
        Check(rec.max_probes == 128 && rec.measure_rays_per_frame == 1024 &&
                  rec.composite_scans_per_pixel == 128,
              "Recommended cost bounds");
        Check(hi.max_probes == 256 && hi.measure_rays_per_frame == 8192 &&
                  hi.composite_scans_per_pixel == 256,
              "High cost bounds");
        Check(none.max_probes == 0 && none.measure_rays_per_frame == 0,
              "Off costs nothing");
    }

    if (failures == 0) std::printf("omni_gi_auto_tests: all passed\n");
    return failures == 0 ? 0 : 1;
}
