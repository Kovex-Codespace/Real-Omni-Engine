#include "roe_omni_gi_screen.h"

#include <algorithm>
#include <cmath>

namespace roe {
namespace {

bool Finite(float v) noexcept { return std::isfinite(v); }

float Clamp01(float v) noexcept {
    return Finite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
}

} // namespace

namespace {
OmniGiGpuProbe PackOneProbe(const OmniGiProbe& probe) {
        OmniGiGpuProbe gpu{};
        const bool usable = probe.confidence > 0.0f &&
                            Finite(probe.position[0]) &&
                            Finite(probe.position[1]) &&
                            Finite(probe.position[2]);
        gpu.position_confidence = {probe.position[0], probe.position[1],
                                   probe.position[2],
                                   Clamp01(probe.confidence)};
        gpu.color_wall = {std::max(0.0f, probe.color[0]),
                          std::max(0.0f, probe.color[1]),
                          std::max(0.0f, probe.color[2]),
                          std::max(0.0f, probe.wall_distance)};
        gpu.wall_normal_valid = {probe.wall_normal[0], probe.wall_normal[1],
                                 probe.wall_normal[2],
                                 usable ? 1.0f : 0.0f};
        // Gradient window 0.75, matching EvaluateOmniGiProbe.
        gpu.gradient_x = {probe.gradient[0][0] * 0.75f,
                          probe.gradient[0][1] * 0.75f,
                          probe.gradient[0][2] * 0.75f, 0.0f};
        gpu.gradient_y = {probe.gradient[1][0] * 0.75f,
                          probe.gradient[1][1] * 0.75f,
                          probe.gradient[1][2] * 0.75f, 0.0f};
        gpu.gradient_z = {probe.gradient[2][0] * 0.75f,
                          probe.gradient[2][1] * 0.75f,
                          probe.gradient[2][2] * 0.75f, 0.0f};
        bool measured = false;
        std::array<float, kOmniGiWallDirections> distances{};
        for (std::size_t i = 0; i < kOmniGiWallDirections; ++i) {
            const float value = probe.wall_distances[i];
            if (Finite(value) && value >= 0.0f) {
                measured = true;
                distances[i] = value;
            } else {
                distances[i] = 1.0e4f; // open side
            }
        }
        gpu.wall_distances_a = {distances[0], distances[1], distances[2],
                                distances[3]};
        gpu.wall_distances_b = {distances[4], distances[5],
                                measured ? 1.0f : 0.0f, 0.0f};
        return gpu;
}
} // namespace

std::vector<OmniGiGpuProbe> PackOmniGiProbesForScreen(
    const std::vector<OmniGiProbe>& probes, std::size_t cap) {
    std::vector<OmniGiGpuProbe> packed;
    if (cap == 0 || probes.empty()) return packed;
    const std::size_t count = std::min(probes.size(), cap);
    packed.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        // Stride-sample so the cap covers the whole field, not one corner.
        const std::size_t index = probes.size() <= cap
            ? i
            : (i * probes.size()) / count;
        packed.push_back(PackOneProbe(probes[index]));
    }
    return packed;
}

OmniGiPackedProbes PackOmniGiProbesWithGrid(
    const std::vector<OmniGiProbe>& probes, std::size_t cap,
    float influence_radius) {
    OmniGiPackedProbes result{};
    if (cap == 0 || probes.empty()) return result;
    // Stride-sample down to the cap first, then grid the survivors.
    std::vector<OmniGiProbe> selected;
    const std::size_t count = std::min(probes.size(), cap);
    selected.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t index = probes.size() <= cap
            ? i
            : (i * probes.size()) / count;
        selected.push_back(probes[index]);
    }
    const float cell = Finite(influence_radius) && influence_radius > 0.01f
        ? influence_radius
        : 3.0f;
    const OmniGiProbeGrid grid = BuildOmniGiProbeGrid(selected, cell);
    result.origin = grid.origin;
    result.cell_size = grid.cell_size;
    result.dims = grid.dims;
    result.cells = grid.cells;
    result.probes.reserve(selected.size());
    for (std::uint32_t index : grid.order)
        result.probes.push_back(PackOneProbe(selected[index]));
    return result;
}

OmniGiColor ApplyOmniGiToPixel(const OmniGiColor& base,
                               const OmniGiVec3& world_position,
                               const std::vector<OmniGiProbe>& probes,
                               const OmniGiSettings& settings) noexcept {
    return ApplyOmniGiToPixel(base, world_position,
                              OmniGiVec3{0.0f, 0.0f, 0.0f}, probes,
                              settings);
}

float OmniGiAlbedoEstimate(float base_channel) noexcept {
    const float b = Clamp01(base_channel);
    return std::min(1.0f, 0.04f + 0.96f * std::pow(
                                        std::min(1.0f, b * 2.4f), 0.65f));
}

namespace {
// Shared composite core; candidates == nullptr scans the whole
// field, otherwise only the listed probes (grid path, same math).
// material_albedo == nullptr estimates albedo from the lit base.
OmniGiColor ApplyCore(const OmniGiColor& base,
                      const OmniGiVec3& world_position,
                      const OmniGiVec3& world_normal,
                      const OmniGiColor* material_albedo,
                      const std::vector<OmniGiProbe>& probes,
                      const std::vector<std::uint32_t>* candidates,
                      const OmniGiSettings& settings) noexcept {
    const float tier = OmniGiTierStrengthScale(settings.quality);
    if (tier <= 0.0f || probes.empty()) return base;
    if (!Finite(world_position[0]) || !Finite(world_position[1]) ||
        !Finite(world_position[2]))
        return base;
    const float normal_length_sq = world_normal[0] * world_normal[0] +
                                   world_normal[1] * world_normal[1] +
                                   world_normal[2] * world_normal[2];
    const bool has_normal = Finite(normal_length_sq) &&
                            normal_length_sq > 1e-8f;
    const float inv_normal_length =
        has_normal ? 1.0f / std::sqrt(normal_length_sq) : 0.0f;

    // Screen sampling adds a distance window on top of the probe field:
    // a probe farther than 1.5 spacings contributes nothing, so a bright
    // room's far probes cannot light the dark room through normalization
    // (their wall plane is the red wall, not the divider). The shader
    // mirrors this loop over the packed probes.
    // Influence radius is world-fixed; see OmniGiInfluenceRadius.
    const float radius = OmniGiInfluenceRadius(settings);
    double weight_sum = 0.0;
    std::array<double, 3> color_sum{0.0, 0.0, 0.0};
    double confidence_sum = 0.0;
    const std::size_t scan_count =
        candidates ? candidates->size() : probes.size();
    for (std::size_t scan = 0; scan < scan_count; ++scan) {
        const OmniGiProbe& probe =
            candidates ? probes[(*candidates)[scan]] : probes[scan];
        if (probe.confidence <= 0.0f) continue;
        const float dx = world_position[0] - probe.position[0];
        const float dy = world_position[1] - probe.position[1];
        const float dz = world_position[2] - probe.position[2];
        const float dist_sq = dx * dx + dy * dy + dz * dz;
        if (dist_sq >= radius * radius) continue;
        const float leak =
            OmniGiLeakFactor(probe, world_position, settings.leak_softness);
        if (leak <= 0.0f) continue;
        const float window = 1.0f - dist_sq / (radius * radius);
        float facing = 1.0f;
        const float dist = std::sqrt(dist_sq);
        if (has_normal && dist > 1e-4f) {
            // Same rule as SampleOmniGiProbes: probes behind the
            // surface plane keep only a quarter weight.
            const float cosine =
                (world_normal[0] * -dx + world_normal[1] * -dy +
                 world_normal[2] * -dz) * inv_normal_length / dist;
            facing = 0.25f + 0.75f * Clamp01(cosine * 0.5f + 0.5f);
        }
        const float weight = OmniGiProbeWeight(window, dist_sq) * leak *
                             facing * Clamp01(probe.confidence);
        if (weight <= 0.0f) continue;
        weight_sum += weight;
        const OmniGiColor directional =
            has_normal ? EvaluateOmniGiProbeAt(probe, world_position,
                                               world_normal,
                                               settings.probe_spacing)
                       : probe.color;
        // Grounding (mirrored in the Vulkan composite): nearby
        // walls block part of the hemisphere, so corners and the
        // foot of an object receive less bounce than open floor.
        const float occlusion = has_normal
            ? OmniGiDirectionalOcclusion(probe, world_position,
                                         world_normal)
            : 1.0f;
        for (int c = 0; c < 3; ++c)
            color_sum[c] += directional[c] * occlusion * weight;
        confidence_sum += Clamp01(probe.confidence) * weight;
    }
    if (weight_sum <= 0.0) return base;
    IndirectLightSample sample{};
    for (int c = 0; c < 3; ++c)
        sample.color[c] = static_cast<float>(color_sum[c] / weight_sum);
    // Coverage: sparse/far probes trust less, a surrounded point trusts
    // fully. This is what fades indirect light out with distance. The
    // divisor was 1.5, which kept coverage low across most of a room
    // and made the bounce invisible away from probes; 0.6 then
    // saturated coverage across the whole room, erasing the
    // near-to-far gradient (seventh quality pass). 0.95 keeps full
    // trust near probes while the far side of a room and the corners
    // fall off naturally.
    const float coverage =
        Clamp01(static_cast<float>(weight_sum) / 0.95f);
    sample.confidence =
        Clamp01(static_cast<float>(confidence_sum / weight_sum)) * coverage;
    sample.valid = sample.confidence > 0.0f;
    if (!sample.valid) return base;

    // Composite through the shared contract: screen-space layer is empty
    // in this slice, so the probe layer wins by its own confidence and
    // nothing is double-added when syonantetsu's layer joins later.
    const IndirectLightSample mixed = CompositeIndirectLight(
        sample, IndirectLightSample{},
        settings.strength * tier);
    if (!mixed.valid) return base;

    OmniGiColor result = base;
    for (int c = 0; c < 3; ++c) {
        // Bounce scales by material albedo. With true albedo this
        // is exact (black stays black). Without it, base is the lit
        // color, not the material color: using it directly
        // double-darkens a shadowed white floor, while the old
        // linear 0.35 floor over-lit black materials. The estimate
        // curve (OmniGiAlbedoEstimate) separates the two cases as
        // far as lit color alone allows; the shader mirrors it.
        const float albedo =
            material_albedo ? Clamp01((*material_albedo)[c])
                            : OmniGiAlbedoEstimate(base[c]);
        result[c] =
            base[c] + mixed.color[c] * mixed.confidence * albedo;
    }
    return result;
}
} // namespace

OmniGiColor ApplyOmniGiToPixel(const OmniGiColor& base,
                               const OmniGiVec3& world_position,
                               const OmniGiVec3& world_normal,
                               const std::vector<OmniGiProbe>& probes,
                               const OmniGiSettings& settings) noexcept {
    return ApplyCore(base, world_position, world_normal, nullptr, probes,
                     nullptr,
                     settings);
}

OmniGiColor ApplyOmniGiToPixel(const OmniGiColor& base,
                               const OmniGiVec3& world_position,
                               const OmniGiVec3& world_normal,
                               const std::vector<OmniGiProbe>& probes,
                               const OmniGiProbeGrid& grid,
                               const OmniGiSettings& settings) noexcept {
    if (grid.empty())
        return ApplyCore(base, world_position, world_normal, nullptr,
                         probes, nullptr, settings);
    std::vector<std::uint32_t> candidates;
    candidates.reserve(64);
    OmniGiGridCandidates(grid, world_position, candidates);
    return ApplyCore(base, world_position, world_normal, nullptr, probes,
                     &candidates, settings);
}

OmniGiColor ApplyOmniGiToPixel(const OmniGiColor& base,
                               const OmniGiVec3& world_position,
                               const OmniGiVec3& world_normal,
                               const OmniGiColor& material_albedo,
                               const std::vector<OmniGiProbe>& probes,
                               const OmniGiSettings& settings) noexcept {
    return ApplyCore(base, world_position, world_normal,
                     &material_albedo, probes, nullptr, settings);
}

bool ApplyOmniGiToImage(ImageData& image,
                        const std::vector<OmniGiVec3>& world_positions,
                        const std::vector<OmniGiProbe>& probes,
                        const OmniGiSettings& settings) noexcept {
    return ApplyOmniGiToImage(image, world_positions, {}, probes, settings);
}

bool ApplyOmniGiToImage(ImageData& image,
                        const std::vector<OmniGiVec3>& world_positions,
                        const std::vector<OmniGiVec3>& world_normals,
                        const std::vector<OmniGiProbe>& probes,
                        const OmniGiSettings& settings) noexcept {
    return ApplyOmniGiToImage(image, world_positions, world_normals, {},
                              probes, settings);
}

bool ApplyOmniGiToImage(ImageData& image,
                        const std::vector<OmniGiVec3>& world_positions,
                        const std::vector<OmniGiVec3>& world_normals,
                        const std::vector<OmniGiColor>& world_albedos,
                        const std::vector<OmniGiProbe>& probes,
                        const OmniGiSettings& settings) noexcept {
    if (!image.IsValid()) return false;
    const std::size_t pixel_count =
        static_cast<std::size_t>(image.width) * image.height;
    if (world_positions.size() != pixel_count) return false;
    if (!world_normals.empty() && world_normals.size() != pixel_count)
        return false;
    if (!world_albedos.empty() && world_albedos.size() != pixel_count)
        return false;
    if (settings.quality == OmniGiQuality::Off || probes.empty())
        return true; // Fast Test guarantee: bit-identical image

    const OmniGiVec3 no_normal{0.0f, 0.0f, 0.0f};
    // One grid for the whole image: per-pixel cost follows local
    // density instead of field size.
    const float radius = OmniGiInfluenceRadius(settings);
    const OmniGiProbeGrid grid = BuildOmniGiProbeGrid(probes, radius);
    std::vector<std::uint32_t> candidates;
    candidates.reserve(64);
    for (std::size_t i = 0; i < pixel_count; ++i) {
        std::uint8_t* pixel = &image.pixels[i * 4];
        const OmniGiColor base{pixel[0] / 255.0f, pixel[1] / 255.0f,
                               pixel[2] / 255.0f};
        candidates.clear();
        OmniGiGridCandidates(grid, world_positions[i], candidates);
        const OmniGiColor lit = ApplyCore(
            base, world_positions[i],
            world_normals.empty() ? no_normal : world_normals[i],
            world_albedos.empty() ? nullptr : &world_albedos[i], probes,
            grid.empty() ? nullptr : &candidates, settings);
        for (int c = 0; c < 3; ++c) {
            pixel[c] = static_cast<std::uint8_t>(std::lround(
                Clamp01(lit[c]) * 255.0f));
        }
    }
    return true;
}

} // namespace roe
