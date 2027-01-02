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

// Strength multiplier per quality tier: Recommended is the natural
// look, High is visibly richer, Off is exactly zero (bit-identical
// output). Raised in the third quality pass (bounce invisible on a
// dark floor), then eased back in the seventh: with true albedo,
// spatial gradient and locality in place, 1.35/2.1 saturated the
// back wall to a uniform pink and erased the gradient the field
// carries. 1.15/1.8 keeps the bounce clearly visible with its
// near-to-far falloff intact.
inline constexpr float OmniGiTierStrengthScale(OmniGiQuality quality) noexcept {
    switch (quality) {
        case OmniGiQuality::High: return 1.8f;
        case OmniGiQuality::Recommended: return 1.15f;
        case OmniGiQuality::Off: return 0.0f;
    }
    return 0.0f;
}

// Influence radius in world units, shared by the CPU composite, the
// grid packing and the Vulkan uniform so all three agree. World-fixed
// (at least 3 units, 1.5 probe spacings): denser High probes improve
// quality inside the same radius instead of shrinking it, which would
// cancel the tier strength gain. A wider radius was tried in the
// third quality pass and reverted: far probes whose remembered wall
// is not the divider then reach across it (screen leak ratio rose
// past 0.05). Spread comes from the coverage and albedo fixes
// instead, which do not weaken the leak guard.
inline constexpr float OmniGiInfluenceRadius(
    const OmniGiSettings& settings) noexcept {
    const float by_spacing = settings.probe_spacing * 1.5f;
    return by_spacing > 3.0f ? by_spacing : 3.0f;
}

// One probe as the GPU sees it: eight vec4s, matching the storage
// buffer layout in bloom_composite.frag.
//   position_confidence: xyz = world position, w = confidence [0, 1]
//   color_wall:          rgb = mean indirect irradiance, w = wall dist
//   wall_normal_valid:   xyz = wall normal (open side), w = 1 if usable
//   gradient_x/y/z:      rgb = directional color gradient per axis
//   wall_distances_a:    wall plane offsets +x, -x, +y, -y
//   wall_distances_b:    +z, -z, w = 1 when axis distances are measured
// 128 bytes per probe: 16KB at the Recommended cap of 128, 32KB at
// the High cap of 256. Still negligible next to any texture.
struct OmniGiGpuProbe {
    std::array<float, 4> position_confidence{};
    std::array<float, 4> color_wall{};
    std::array<float, 4> wall_normal_valid{};
    std::array<float, 4> gradient_x{};
    std::array<float, 4> gradient_y{};
    std::array<float, 4> gradient_z{};
    std::array<float, 4> wall_distances_a{};
    std::array<float, 4> wall_distances_b{};
};
static_assert(sizeof(OmniGiGpuProbe) == sizeof(float) * 32);

// Packs probes for upload, stride-sampling down to cap (default the
// screen cap) so a large field still covers the scene. Probes with no
// confidence are kept but marked unusable (w = 0), so the shader skips
// them exactly like the CPU reference does.
std::vector<OmniGiGpuProbe> PackOmniGiProbesForScreen(
    const std::vector<OmniGiProbe>& probes,
    std::size_t cap = kOmniGiMaxScreenProbes);

// Probes packed in grid-cell order plus the cell table, for the
// shader's neighbour-cell lookup: each pixel checks 27 cells and
// only the probes inside them, instead of scanning the whole field.
// cells is dims.x*dims.y*dims.z entries of (start, count) into
// probes; cell_size equals the influence radius so 27 cells always
// cover every probe that could contribute.
struct OmniGiPackedProbes {
    std::vector<OmniGiGpuProbe> probes;
    std::vector<std::array<std::uint32_t, 2>> cells;
    OmniGiVec3 origin{0.0f, 0.0f, 0.0f};
    float cell_size = 1.0f;
    std::array<std::uint32_t, 3> dims{0, 0, 0};
};
OmniGiPackedProbes PackOmniGiProbesWithGrid(
    const std::vector<OmniGiProbe>& probes, std::size_t cap,
    float influence_radius);

// CPU reference for one pixel, mirrored by the Vulkan composite shader.
// base is the scene color after contact shadow and GTAO, before fog.
// Returns base unchanged when quality is Off, there are no usable
// probes, or the point is behind every probe's wall plane (leak guard).
OmniGiColor ApplyOmniGiToPixel(const OmniGiColor& base,
                               const OmniGiVec3& world_position,
                               const std::vector<OmniGiProbe>& probes,
                               const OmniGiSettings& settings) noexcept;

// Same, with the surface normal: probes contribute their directional
// estimate for that normal and probes behind the surface plane are
// down-weighted. The Vulkan shader passes its depth-reconstructed
// normal, so floor and walls receive different bounce on screen.
OmniGiColor ApplyOmniGiToPixel(const OmniGiColor& base,
                               const OmniGiVec3& world_position,
                               const OmniGiVec3& world_normal,
                               const std::vector<OmniGiProbe>& probes,
                               const OmniGiSettings& settings) noexcept;
// Albedo estimate from the lit base color when no material albedo
// is available. The Vulkan composite now receives true albedo from
// the scene pass's second attachment (alpha marks drawn surfaces)
// and only falls back to this curve where none was drawn.
// Fourth quality pass: the old linear 0.35 floor made a truly black
// material receive a third of the bounce. This curve keeps a
// shadowed white floor (base 0.12) at ~0.47 so bounce stays
// visible where it matters, while a near-black surface (base 0.01)
// drops to ~0.13 and pure black to 0.04. It cannot fully tell a
// dark material in bright light from a white one in shadow; the
// albedo overload below is exact when material color is known.
float OmniGiAlbedoEstimate(float base_channel) noexcept;

// Same, with the true material albedo: bounce scales by albedo
// exactly, so black materials stay black and white shadowed floors
// receive the full bounce. The Vulkan albedo attachment feeds the
// shader the same values per pixel.
OmniGiColor ApplyOmniGiToPixel(const OmniGiColor& base,
                               const OmniGiVec3& world_position,
                               const OmniGiVec3& world_normal,
                               const OmniGiColor& material_albedo,
                               const std::vector<OmniGiProbe>& probes,
                               const OmniGiSettings& settings) noexcept;
// Grid-accelerated pixel: same result, candidates from the grid.
OmniGiColor ApplyOmniGiToPixel(const OmniGiColor& base,
                               const OmniGiVec3& world_position,
                               const OmniGiVec3& world_normal,
                               const std::vector<OmniGiProbe>& probes,
                               const OmniGiProbeGrid& grid,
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

// Same, with a world normal and a true material albedo per pixel
// (same layout as positions; empty albedo = estimate from base).
bool ApplyOmniGiToImage(ImageData& image,
                        const std::vector<OmniGiVec3>& world_positions,
                        const std::vector<OmniGiVec3>& world_normals,
                        const std::vector<OmniGiColor>& world_albedos,
                        const std::vector<OmniGiProbe>& probes,
                        const OmniGiSettings& settings) noexcept;

// Same, with a world normal per pixel (same layout as positions).
bool ApplyOmniGiToImage(ImageData& image,
                        const std::vector<OmniGiVec3>& world_positions,
                        const std::vector<OmniGiVec3>& world_normals,
                        const std::vector<OmniGiProbe>& probes,
                        const OmniGiSettings& settings) noexcept;

} // namespace roe
