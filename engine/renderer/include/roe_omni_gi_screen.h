#pragma once

// Omni-GI on screen (v0.8, third slice): composite the probe layer's
// indirect light into the frame, after GTAO and before volumetric fog
// (contact shadow -> GTAO -> Omni-GI -> fog -> bloom -> ACES).
//
// Probe measurement still runs on the CPU reference; the measured probes
// are handed to the GPU as a packed buffer (GPU measurement is the next
// slice). The Vulkan composite shader mirrors ApplyOmniGiToPixel: each
// pixel samples nearby probes with inverse-distance weights times the
// wall-plane leak factor, mixes by confidence, and adds the result
// scaled by the surface brightness estimate. Fast Test (quality Off)
// leaves the image bit-identical. Metal does not composite Omni-GI yet.

#include "roe_image.h"
#include "roe_omni_gi.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace roe {

// Hard cap on probes the composite pass loops over per pixel. Weak-PC
// frame cost is not measured yet; the cap keeps the loop bounded no
// matter how large the probe field is. Packing stride-samples the field
// down to the cap so coverage stays spread over the whole scene.
inline constexpr std::size_t kOmniGiMaxScreenProbes = 256;

// Strength multiplier per quality tier: High is visibly stronger than
// Recommended, Off is exactly zero (bit-identical output).
inline constexpr float OmniGiTierStrengthScale(OmniGiQuality quality) noexcept {
    switch (quality) {
        case OmniGiQuality::High: return 1.5f;
        case OmniGiQuality::Recommended: return 1.0f;
        case OmniGiQuality::Off: return 0.0f;
    }
    return 0.0f;
}

// One probe as the GPU sees it: three vec4s, matching the storage buffer
// layout in bloom_composite.frag.
//   position_confidence: xyz = world position, w = confidence [0, 1]
//   color_wall:          rgb = indirect irradiance, w = wall distance
//   wall_normal_valid:   xyz = wall normal (open side), w = 1 if usable
struct OmniGiGpuProbe {
    std::array<float, 4> position_confidence{};
    std::array<float, 4> color_wall{};
    std::array<float, 4> wall_normal_valid{};
};
static_assert(sizeof(OmniGiGpuProbe) == sizeof(float) * 12);

// Packs probes for upload, stride-sampling down to cap (default the
// screen cap) so a large field still covers the scene. Probes with no
// confidence are kept but marked unusable (w = 0), so the shader skips
// them exactly like the CPU reference does.
std::vector<OmniGiGpuProbe> PackOmniGiProbesForScreen(
    const std::vector<OmniGiProbe>& probes,
    std::size_t cap = kOmniGiMaxScreenProbes);

// CPU reference for one pixel, mirrored by the Vulkan composite shader.
// base is the scene color after contact shadow and GTAO, before fog.
// Returns base unchanged when quality is Off, there are no usable
// probes, or the point is behind every probe's wall plane (leak guard).
OmniGiColor ApplyOmniGiToPixel(const OmniGiColor& base,
                               const OmniGiVec3& world_position,
                               const std::vector<OmniGiProbe>& probes,
                               const OmniGiSettings& settings) noexcept;

// CPU reference over an RGBA8 image with a world position per pixel
// (row-major, width*height entries; sky pixels should pass a position
// far away or NaN, both receive nothing). Returns false on invalid
// input without touching pixels. Quality Off is a successful no-op:
// the image stays bit-identical, which is the Fast Test guarantee.
bool ApplyOmniGiToImage(ImageData& image,
                        const std::vector<OmniGiVec3>& world_positions,
                        const std::vector<OmniGiProbe>& probes,
                        const OmniGiSettings& settings) noexcept;

} // namespace roe
