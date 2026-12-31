// Omni-GI on screen: CPU reference composite tests. The Vulkan composite
// shader mirrors ApplyOmniGiToPixel; these numbers pin the shared math
// (off = bit-identical, red bounce visible, no leak through the wall,
// High stronger than Recommended, packed probe cap).

#include "roe_omni_gi_screen.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

int failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

roe::OmniGiProbe ProbeAt(float x, float y, float z, roe::OmniGiColor color,
                         float wall_distance, roe::OmniGiVec3 wall_normal) {
    roe::OmniGiProbe probe{};
    probe.position = {x, y, z};
    probe.color = color;
    probe.wall_distance = wall_distance;
    probe.wall_normal = wall_normal;
    probe.confidence = 1.0f;
    return probe;
}

// Bright room x < 0 with a red wall at x = -2, dark room x > 0 behind a
// wall at x = 0. Probes live in the bright room only.
std::vector<roe::OmniGiProbe> ColorWallProbes() {
    std::vector<roe::OmniGiProbe> probes;
    for (float x : {-1.5f, -0.5f}) {
        for (float z : {-1.0f, 0.0f, 1.0f}) {
            // Nearest wall is the dividing wall at x = 0 for x = -0.5
            // probes (open side faces -x) and the red wall for x = -1.5.
            const bool near_divider = x > -1.0f;
            probes.push_back(ProbeAt(
                x, 1.0f, z, {0.38f, 0.09f, 0.08f},
                near_divider ? 0.5f : 0.5f,
                near_divider ? roe::OmniGiVec3{-1.0f, 0.0f, 0.0f}
                             : roe::OmniGiVec3{1.0f, 0.0f, 0.0f}));
        }
    }
    return probes;
}

float RedShare(const roe::OmniGiColor& c) {
    const float sum = c[0] + c[1] + c[2];
    return sum > 0.0f ? c[0] / sum : 0.0f;
}

} // namespace

int main() {
    using namespace roe;
    const auto probes = ColorWallProbes();
    const OmniGiSettings recommended = DefaultOmniGiSettings(false, false);
    const OmniGiSettings high = DefaultOmniGiSettings(false, true);
    const OmniGiSettings off = DefaultOmniGiSettings(true, true);
    Check(off.quality == OmniGiQuality::Off, "Fast Test forces Omni-GI off");

    // White floor in the bright room picks up the red bounce.
    const OmniGiColor floor_base{0.8f, 0.8f, 0.8f};
    const OmniGiVec3 floor_point{-1.0f, 0.0f, 0.0f};
    const OmniGiColor lit =
        ApplyOmniGiToPixel(floor_base, floor_point, probes, recommended);
    std::printf("floor base %.3f %.3f %.3f -> lit %.3f %.3f %.3f "
                "(red share %.3f -> %.3f)\n",
                floor_base[0], floor_base[1], floor_base[2], lit[0], lit[1],
                lit[2], RedShare(floor_base), RedShare(lit));
    Check(lit[0] > floor_base[0] + 0.05f, "red bounce reaches the floor");
    Check(RedShare(lit) > RedShare(floor_base) + 0.03f,
          "floor shifts red, not just brighter");

    // Dark room behind the dividing wall receives (almost) nothing.
    const OmniGiVec3 dark_point{1.5f, 0.0f, 0.0f};
    const OmniGiColor dark =
        ApplyOmniGiToPixel(floor_base, dark_point, probes, recommended);
    const float bright_gain = lit[0] - floor_base[0];
    const float dark_gain = dark[0] - floor_base[0];
    std::printf("leak: bright gain %.4f dark gain %.4f ratio %.4f\n",
                bright_gain, dark_gain,
                bright_gain > 0.0f ? dark_gain / bright_gain : 0.0f);
    Check(bright_gain > 0.0f && dark_gain / bright_gain <= 0.05f,
          "wall leak ratio <= 0.05 on screen");

    // High is stronger than Recommended; Off is exactly the base color.
    const OmniGiColor lit_high =
        ApplyOmniGiToPixel(floor_base, floor_point, probes, high);
    Check(lit_high[0] > lit[0], "High stronger than Recommended");
    const OmniGiColor lit_off =
        ApplyOmniGiToPixel(floor_base, floor_point, probes, off);
    Check(lit_off == floor_base, "Off returns base unchanged");

    // Image path: Off leaves pixels bit-identical (Fast Test guarantee),
    // Recommended changes the bright side and not the dark side.
    ImageData image;
    image.width = 4;
    image.height = 1;
    image.pixels.assign(4 * 4, 160); // gray floor, alpha included
    std::vector<OmniGiVec3> world = {
        {-1.5f, 0.0f, 0.0f}, {-0.5f, 0.0f, 0.0f},
        {0.5f, 0.0f, 0.0f}, {1.5f, 0.0f, 0.0f}};
    ImageData off_image = image;
    Check(ApplyOmniGiToImage(off_image, world, probes, off),
          "image Off succeeds");
    Check(off_image.pixels == image.pixels, "image Off is bit-identical");
    Check(ApplyOmniGiToImage(image, world, probes, recommended),
          "image Recommended succeeds");
    std::printf("image pixels R: %u %u %u %u (base 160)\n", image.pixels[0],
                image.pixels[4], image.pixels[8], image.pixels[12]);
    Check(image.pixels[0] > 160 && image.pixels[4] > 160,
          "bright side pixels gain red");
    Check(image.pixels[12] <= 161, "dark side far pixel stays dark");
    Check(!ApplyOmniGiToImage(image, {}, probes, recommended),
          "mismatched world positions rejected");

    // Packing: cap is a hard bound and stride-samples the whole field.
    std::vector<OmniGiProbe> many;
    for (int i = 0; i < 1000; ++i)
        many.push_back(ProbeAt(static_cast<float>(i), 0.0f, 0.0f,
                               {0.1f, 0.1f, 0.1f}, 1.0f, {0.0f, 1.0f, 0.0f}));
    const auto packed = PackOmniGiProbesForScreen(many);
    Check(packed.size() == kOmniGiMaxScreenProbes, "packed cap holds");
    Check(packed.front().position_confidence[0] == 0.0f &&
              packed.back().position_confidence[0] > 900.0f,
          "packed probes span the field");
    Check(packed.front().wall_normal_valid[3] == 1.0f,
          "confident probe marked usable");
    many[0].confidence = 0.0f;
    Check(PackOmniGiProbesForScreen(many).front().wall_normal_valid[3] ==
              0.0f,
          "zero-confidence probe marked unusable");

    if (failures == 0) std::printf("omni_gi_screen_tests: all passed\n");
    return failures == 0 ? 0 : 1;
}
