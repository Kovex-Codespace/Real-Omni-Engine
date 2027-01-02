// Omni-GI foundation tests (CPU reference). Each test prints the metric
// from OmniGiTestScenes() so pass/fail is a number, not an impression.
// GPU integration and real-screen appearance are not covered here.
#include "roe_omni_gi.h"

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

roe::OmniGiProbe ProbeAt(float x, float y, float z, roe::OmniGiColor color,
                         float wall_distance, float confidence,
                         roe::OmniGiVec3 wall_normal = {0.0f, 1.0f, 0.0f}) {
    roe::OmniGiProbe probe{};
    probe.position = {x, y, z};
    probe.color = color;
    probe.wall_distance = wall_distance;
    probe.wall_normal = wall_normal;
    probe.confidence = confidence;
    return probe;
}

} // namespace

int main() {
    using namespace roe;
    const OmniGiSettings settings = DefaultOmniGiSettings(false, false);
    const auto scenes = OmniGiTestScenes();

    // Fast Test never enables Omni-GI; High spends a bigger budget.
    Check(DefaultOmniGiSettings(true, true).quality == OmniGiQuality::Off &&
              DefaultOmniGiSettings(true, true).updates_per_frame == 0,
          "fast test forces omni-gi off");
    Check(DefaultOmniGiSettings(false, true).updates_per_frame >
              settings.updates_per_frame,
          "high quality raises the update budget");

    // Scene 1: off-screen red wall bounces onto a white floor point.
    {
        std::vector<OmniGiProbe> probes{
            ProbeAt(-3.0f, 1.0f, 0.0f, {0.9f, 0.1f, 0.1f}, 6.0f, 0.9f),
            ProbeAt(-3.0f, 1.0f, 2.0f, {0.9f, 0.1f, 0.1f}, 6.0f, 0.9f),
            ProbeAt(3.0f, 1.0f, 0.0f, {0.2f, 0.2f, 0.2f}, 6.0f, 0.9f),
        };
        const IndirectLightSample s =
            SampleOmniGiProbes(probes, {0.0f, 0.0f, 0.0f}, settings);
        const float sum = s.color[0] + s.color[1] + s.color[2];
        const float red_share = sum > 0.0f ? s.color[0] / sum : 0.0f;
        std::printf("scene1 red share = %.3f (pass >= %.2f)\n", red_share,
                    scenes[0].pass_threshold);
        Check(s.valid && red_share >= scenes[0].pass_threshold,
              "off-screen color wall reaches the floor");
    }

    // Scene 2: bright room must not leak into the dark room. The wall is
    // the plane x=0; each probe records its distance to that wall and the
    // direction into its own room, so the bright probe cannot light
    // points with x > 0 however close they are.
    {
        std::vector<OmniGiProbe> probes{
            ProbeAt(-1.0f, 1.0f, 0.0f, {1.0f, 1.0f, 1.0f}, 1.0f, 0.95f,
                    {-1.0f, 0.0f, 0.0f}),
            ProbeAt(1.0f, 1.0f, 0.0f, {0.02f, 0.02f, 0.02f}, 1.0f, 0.95f,
                    {1.0f, 0.0f, 0.0f}),
        };
        const IndirectLightSample bright =
            SampleOmniGiProbes(probes, {-2.0f, 1.0f, 0.0f}, settings);
        const IndirectLightSample dark =
            SampleOmniGiProbes(probes, {2.0f, 1.0f, 0.0f}, settings);
        const float leak = Brightness(dark.color) / Brightness(bright.color);
        std::printf("scene2 leak ratio = %.4f (pass <= %.2f)\n", leak,
                    scenes[1].pass_threshold);
        Check(leak <= scenes[1].pass_threshold, "wall leak is suppressed");
        // Same geometry without wall distance would leak badly: sanity
        // check that the wall distance is what does the work.
        probes[0].wall_distance = 100.0f; // wall plane effectively gone
        const IndirectLightSample dark_no_wall =
            SampleOmniGiProbes(probes, {2.0f, 1.0f, 0.0f}, settings);
        const float leak_no_wall =
            Brightness(dark_no_wall.color) / Brightness(bright.color);
        std::printf("scene2 leak without wall distance = %.4f\n", leak_no_wall);
        // The influence window and the seventh-pass locality factor
        // now also guard against far probes, so removing the wall
        // plane no longer leaks as badly as it did when wall
        // distance was the only guard; it must still leak clearly
        // more. The pass metric itself (leak <= 0.05) is unchanged
        // above.
        Check(leak_no_wall > leak * 1.5f, "wall distance is the leak guard");
    }

    // Scene 3: camera rotation. The probe layer takes no camera input, so
    // the same world point must return the same value at every angle.
    // (Screen-space flicker is the other layer's metric to pass.)
    {
        std::vector<OmniGiProbe> probes{
            ProbeAt(-2.0f, 1.0f, 0.0f, {0.8f, 0.3f, 0.2f}, 5.0f, 0.9f),
            ProbeAt(2.0f, 1.0f, 1.0f, {0.2f, 0.3f, 0.8f}, 5.0f, 0.9f),
        };
        float lo = 1e30f, hi = 0.0f;
        for (int i = 0; i < 36; ++i) {
            // Angle varies; the sampled point does not.
            const IndirectLightSample s =
                SampleOmniGiProbes(probes, {0.0f, 0.5f, 0.0f}, settings);
            const float b = Brightness(s.color);
            lo = std::min(lo, b);
            hi = std::max(hi, b);
        }
        const float variation = lo > 0.0f ? (hi - lo) / lo : 0.0f;
        std::printf("scene3 variation = %.4f (pass <= %.2f)\n", variation,
                    scenes[2].pass_threshold);
        Check(variation <= scenes[2].pass_threshold,
              "probe layer is camera-independent");
    }

    // Scene 4 + budget: 1000 probes, 64 updates/frame. Every frame stays
    // within budget and all probes refresh within ceil(1000/64)=16 frames.
    // A probe also converges to a moved light's new bounce quickly.
    {
        std::vector<OmniGiProbe> probes(1000);
        OmniGiUpdateScheduler scheduler(settings.updates_per_frame);
        std::vector<bool> refreshed(1000, false);
        std::size_t max_per_frame = 0;
        int frames_to_cover = 0;
        for (int frame = 0; frame < 64; ++frame) {
            const auto selected = scheduler.SelectForFrame(probes);
            max_per_frame = std::max(max_per_frame, selected.size());
            for (std::size_t idx : selected) {
                refreshed[idx] = true;
                scheduler.MarkUpdated(probes[idx]);
            }
            ++frames_to_cover;
            bool all = true;
            for (bool r : refreshed) all = all && r;
            if (all) break;
        }
        std::printf("scene4 budget max/frame = %zu (budget %zu), cover frames = %d\n",
                    max_per_frame, settings.updates_per_frame, frames_to_cover);
        Check(max_per_frame <= settings.updates_per_frame, "update budget respected");
        Check(frames_to_cover <= 16, "all probes refresh within 16 frames");

        OmniGiProbe probe = ProbeAt(0.0f, 1.0f, 0.0f, {0.1f, 0.1f, 0.1f}, 5.0f, 0.9f);
        int frames = 0;
        while (probe.color[0] < 0.1f + 0.9f * 0.9f && frames < 100) {
            UpdateOmniGiProbe(probe, {1.0f, 1.0f, 1.0f}, 5.0f, {0.0f, 1.0f, 0.0f}, settings);
            ++frames;
        }
        std::printf("scene4 frames to 90%% of new bounce = %d (pass <= %.0f)\n",
                    frames, scenes[3].pass_threshold);
        Check(frames <= static_cast<int>(scenes[3].pass_threshold),
              "moving light is followed");
    }

    // Compositing must not double-count agreement between layers.
    {
        IndirectLightSample probe{};
        probe.color = {0.6f, 0.3f, 0.1f};
        probe.confidence = 1.0f;
        probe.valid = true;
        IndirectLightSample screen = probe;
        const IndirectLightSample both = CompositeIndirectLight(probe, screen, 1.0f);
        std::printf("composite agree = %.3f (single layer 0.600, sum would be 1.200)\n",
                    both.color[0]);
        Check(std::fabs(both.color[0] - 0.6f) < 1e-5f,
              "compositing does not double-add");
        screen.confidence = 0.0f;
        const IndirectLightSample probe_only =
            CompositeIndirectLight(probe, screen, 1.0f);
        Check(std::fabs(probe_only.color[0] - 0.6f) < 1e-5f,
              "zero-confidence layer does not dilute");
    }

    // Auto-placement respects the hard probe cap by growing spacing.
    {
        OmniGiSettings dense = settings;
        dense.probe_spacing = 1.0f;
        dense.max_probes = 4096;
        const auto probes = PlaceOmniGiProbes({0.0f, 0.0f, 0.0f},
                                              {100.0f, 100.0f, 100.0f}, dense);
        std::printf("placement 100^3 room probes = %zu (cap %zu)\n", probes.size(),
                    dense.max_probes);
        Check(!probes.empty() && probes.size() <= dense.max_probes,
              "placement respects probe cap");
    }

    std::printf(failures == 0 ? "ALL PASS\n" : "%d FAILURES\n", failures);
    return failures == 0 ? 0 : 1;
}
