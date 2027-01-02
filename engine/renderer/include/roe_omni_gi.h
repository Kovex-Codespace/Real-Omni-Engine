#pragma once

// Omni-GI foundation (v0.8, first slice).
//
// Design agreed 2026-12-30/31: the win over Unity is not peak quality but
// "no baking, follows moving objects, holds up on weak PCs". Three layers:
//   1. Probe layer (this file): auto-placed probes, updated a few per frame
//      under a strict budget, each carrying the distance to the nearest
//      wall so light does not leak through geometry.
//   2. Screen-space layer (syonantetsu's side, NOT implemented here):
//      fine bounce detail from what is on screen.
//   3. Compositing (this file): the two layers are mixed by confidence,
//      never simply added, so the same bounce is not counted twice.
// Composite position candidate: contact shadow -> GTAO -> Omni-GI ->
// volumetric fog -> bloom -> ACES (existing order preserved).
//
// This slice is the CPU reference and the handoff contract only. GPU
// integration, real-screen appearance and weak-PC frame cost are NOT
// implemented or measured yet.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace roe {

using OmniGiVec3 = std::array<float, 3>;
using OmniGiColor = std::array<float, 3>; // linear RGB, >= 0

enum class OmniGiQuality : std::uint8_t { Off, Recommended, High };

struct OmniGiSettings {
    OmniGiQuality quality = OmniGiQuality::Off;
    float strength = 1.0f;          // overall indirect strength [0, 4]
    float probe_spacing = 2.0f;     // world units between probes (0, 100]
    std::size_t max_probes = 4096;  // hard cap; spacing grows to fit
    std::size_t updates_per_frame = 64; // probe update budget per frame
    float temporal_blend = 0.25f;   // new measurement weight per update (0, 1]
    float leak_softness = 0.5f;     // wall-distance falloff width, world units
};

// Fast Test must never enable Omni-GI. Recommended turns it on with a
// conservative budget; High spends more probes and updates per frame.
inline constexpr OmniGiSettings DefaultOmniGiSettings(bool fast_test_profile,
                                                      bool high_quality) noexcept {
    OmniGiSettings settings{};
    if (fast_test_profile) {
        settings.quality = OmniGiQuality::Off;
        settings.updates_per_frame = 0;
        return settings;
    }
    if (high_quality) {
        settings.quality = OmniGiQuality::High;
        settings.probe_spacing = 1.25f;
        settings.max_probes = 16384;
        settings.updates_per_frame = 256;
        settings.temporal_blend = 0.35f;
    } else {
        settings.quality = OmniGiQuality::Recommended;
    }
    return settings;
}

// Probe interpolation weight (fifth + seventh quality passes):
// smootherstep window over a softened inverse-distance falloff,
// times a locality factor. The old window^2/(0.25+d^2) peaked
// hard at each probe (weight 4 at d=0), which read as round
// blobs; the fifth pass halved the peak but then normalized
// blending averaged so many probes that a back wall and a box
// front washed to one flat pink. The locality factor
// 1/(0.7+0.3*d^2) lets the nearest probes — the ones whose
// measurement describes this place — lead, while the smootherstep
// window still blends neighbours without steps. Peak is ~2.86 at
// d=0, mid-field ~0.65 at one unit (radius 3), far field falls
// faster than the fifth pass. Shared by the probe sampler,
// multi-bounce feedback, the CPU screen composite and (mirrored)
// the Vulkan composite shader.
inline constexpr float OmniGiProbeWeight(float window,
                                        float dist_sq) noexcept {
    const float w = window < 0.0f ? 0.0f : (window > 1.0f ? 1.0f : window);
    const float smooth = w * w * (3.0f - 2.0f * w);
    const float d2 = dist_sq > 0.0f ? dist_sq : 0.0f;
    return smooth / (0.5f + d2) / (0.7f + 0.3f * d2);
}

// ---- Handoff contract -------------------------------------------------
// What each layer hands to compositing, per shaded point. The probe layer
// fills this from the probe field; the screen-space layer fills the same
// shape from screen data. confidence is how much the layer trusts its own
// answer at this point (0 = no idea, 1 = certain); compositing mixes by
// confidence instead of adding, which is what prevents double counting.
struct IndirectLightSample {
    OmniGiColor color{0.0f, 0.0f, 0.0f}; // indirect irradiance, linear RGB
    float confidence = 0.0f;              // [0, 1]
    float wall_distance = 0.0f;           // nearest wall distance behind
                                          // this estimate, world units
    bool valid = false;
};

// Confidence-weighted mix. If both layers agree on a color, the result is
// that color (not twice it). If one layer has no confidence, the other
// wins outright. strength scales the final result.
IndirectLightSample CompositeIndirectLight(const IndirectLightSample& probe_layer,
                                           const IndirectLightSample& screen_layer,
                                           float strength) noexcept;

// ---- Probe layer ------------------------------------------------------
// Directional indirect light is stored as a first-order spherical
// harmonic: the mean color plus one color gradient per axis, so the
// indirect light a surface with unit normal n receives is
//   E(n) = max(color + n.x*gradient[0] + n.y*gradient[1]
//                  + n.z*gradient[2], 0)
// A floor (n = +y) and a wall facing the bounce source therefore get
// different light from the same probe, which is what stops the bounce
// looking like a round blob. Cost is 9 extra floats per probe and a
// dot product per sample; no extra rays. A uniform environment has
// zero gradient, so E(n) is the same from every direction, as it must
// be.
//
// Wall distances are kept per axis direction (+x, -x, +y, -y, +z, -z)
// instead of only the single nearest surface: a probe hovering just
// above the floor remembers the floor below AND the wall beside it,
// so the wall still blocks leak sideways. -1 means "not measured";
// probes without measured axis distances fall back to the single
// nearest-wall plane below.
inline constexpr std::size_t kOmniGiWallDirections = 6;

struct OmniGiProbe {
    OmniGiVec3 position{0.0f, 0.0f, 0.0f};
    OmniGiColor color{0.0f, 0.0f, 0.0f}; // mean indirect irradiance
    // Per-axis color gradient of the directional estimate (see above).
    std::array<OmniGiColor, 3> gradient{};
    float wall_distance = 0.0f; // distance to nearest wall, world units
    OmniGiVec3 wall_normal{0.0f, 1.0f, 0.0f}; // direction from that wall
                                // into the probe's open side. Together
                                // they define the wall plane: points on
                                // the far side of it must not be lit by
                                // this probe, points on the open side
                                // are lit however far away they are.
    // Distance to the nearest wall in each axis direction
    // (+x, -x, +y, -y, +z, -z); -1 = not measured yet.
    std::array<float, kOmniGiWallDirections> wall_distances{
        -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f};
    float confidence = 0.0f;    // [0, 1], grows as the probe is updated
    std::uint32_t age_frames = 0; // frames since last update
};

// Indirect light from one probe for a surface with the given normal.
// A zero or non-finite normal returns the directionless mean color.
OmniGiColor EvaluateOmniGiProbe(const OmniGiProbe& probe,
                                const OmniGiVec3& normal) noexcept;

// Same, at a point offset from the probe (seventh quality pass):
// the directional gradient also says which way the bounce grows in
// space — a probe whose red gradient points -x sits in a field
// that gets redder toward -x — so a point displaced toward the
// source receives more than the probe's own value and a point
// displaced away receives less. Without this, normalized probe
// blending washed a whole back wall and a box front to one flat
// pink: every point averaged the same probes to the same answer.
// The offset is clamped to one probe spacing (extrapolation past
// the neighbouring probe would double-count its field), and the
// adjustment is capped so it shapes a gradient, never invents
// light. Mirrored in the Vulkan composite shader.
OmniGiColor EvaluateOmniGiProbeAt(const OmniGiProbe& probe,
                                  const OmniGiVec3& point,
                                  const OmniGiVec3& normal,
                                  float probe_spacing) noexcept;

// Auto-placement: a regular grid over the bounds, no baking and no manual
// placement. If the grid would exceed max_probes, spacing grows until it
// fits, so the cap is a hard memory bound on weak PCs.
std::vector<OmniGiProbe> PlaceOmniGiProbes(const OmniGiVec3& bounds_min,
                                           const OmniGiVec3& bounds_max,
                                           const OmniGiSettings& settings);

// Leak factor in [0, 1]: how much a probe may contribute to a point.
// The probe's nearest-wall plane splits space; points behind the plane
// (the other side of the wall) fade out across leak_softness instead of
// being lit through the wall. Points on the open side keep full weight.
float OmniGiLeakFactor(const OmniGiProbe& probe, const OmniGiVec3& point,
                       float leak_softness) noexcept;

// Directional occlusion in (0, 1] from the probe's six remembered
// wall planes (sixth quality pass, grounding): a wall standing close
// beside a point blocks part of the hemisphere the indirect light
// would arrive from, so corners and the foot of an object receive
// less bounce than open floor and stop looking floaty. A wall whose
// inward normal aligns with the surface normal (the floor under a
// floor point) occludes nothing; a side wall occludes moderately; a
// ceiling close above a floor occludes most. Probes without measured
// axis distances return 1 (no opinion), as does a zero normal. This
// is probe-side only; the screen-space layer is syonantetsu's side.
float OmniGiDirectionalOcclusion(const OmniGiProbe& probe,
                                 const OmniGiVec3& point,
                                 const OmniGiVec3& normal) noexcept;

// Uniform grid over the probe field: composite and feedback look at
// the 27 cells around a point instead of scanning every probe, so
// per-pixel cost follows local probe density, not field size. That
// is what lets the Recommended cap rise to 128 probes under the same
// ray budget (64 updates/frame refresh the field in 2 frames) while
// a large scene's far probes cost a cell lookup, not a full scan.
// Worst case (every probe inside the neighbouring cells) is still
// the whole field, bounded by the cap; typical large scenes scan a
// small fraction. Dims are capped at 16 per axis (4096 cells); the
// cell grows to fit larger fields.
inline constexpr std::size_t kOmniGiGridMaxDim = 16;
struct OmniGiProbeGrid {
    OmniGiVec3 origin{0.0f, 0.0f, 0.0f};
    float cell_size = 1.0f;
    std::array<std::uint32_t, 3> dims{0, 0, 0};
    // Per cell: start index into order + probe count.
    std::vector<std::array<std::uint32_t, 2>> cells;
    std::vector<std::uint32_t> order; // probe indices, grouped by cell
    bool empty() const noexcept { return cells.empty() || order.empty(); }
};
OmniGiProbeGrid BuildOmniGiProbeGrid(const std::vector<OmniGiProbe>& probes,
                                     float cell_size);
// Candidate probe indices near a point (27 neighbouring cells).
// Appends to out (cleared by caller); returns how many were added.
std::size_t OmniGiGridCandidates(const OmniGiProbeGrid& grid,
                                 const OmniGiVec3& point,
                                 std::vector<std::uint32_t>& out);

// Sample the probe field at a point (inverse-distance weights times the
// leak factor). Camera-independent by construction, which is what keeps
// the probe layer flicker-free while the camera rotates.
IndirectLightSample SampleOmniGiProbes(const std::vector<OmniGiProbe>& probes,
                                       const OmniGiVec3& point,
                                       const OmniGiSettings& settings) noexcept;

// Same, for a surface with the given normal: each probe contributes its
// directional estimate for that normal, and probes behind the surface
// plane are down-weighted (their light would have to pass through the
// surface to reach its front face).
IndirectLightSample SampleOmniGiProbes(const std::vector<OmniGiProbe>& probes,
                                       const OmniGiVec3& point,
                                       const OmniGiVec3& normal,
                                       const OmniGiSettings& settings) noexcept;
// Grid-accelerated sample: same result, candidates from the grid.
IndirectLightSample SampleOmniGiProbes(const std::vector<OmniGiProbe>& probes,
                                       const OmniGiProbeGrid& grid,
                                       const OmniGiVec3& point,
                                       const OmniGiVec3& normal,
                                       const OmniGiSettings& settings) noexcept;

// One incremental probe update: blend a fresh measurement in. Repeated
// updates converge on a moving light's new bounce without a full rebake.
void UpdateOmniGiProbe(OmniGiProbe& probe, const OmniGiColor& measured_color,
                       float measured_wall_distance,
                       const OmniGiVec3& measured_wall_normal,
                       const OmniGiSettings& settings) noexcept;

// Where the camera is looking, for update prioritization: probes in
// view and near the camera refresh often, probes behind the camera
// or far away refresh rarely — coarse, never stopped, because an
// off-screen colored wall is exactly what must keep bouncing into
// view (test scene 1) and a camera turn must not find a stale field.
struct OmniGiViewFocus {
    OmniGiVec3 position{0.0f, 0.0f, 0.0f};
    OmniGiVec3 forward{0.0f, 0.0f, -1.0f}; // need not be normalized
    bool valid = false;
};

// Update priority in [0.15, 1]: 1 for a probe right in front of the
// camera, falling with view angle and distance, floored at 0.15 so
// unseen probes still refresh at a coarse rate. Invalid focus = 1
// everywhere (the original oldest-first behavior).
float OmniGiProbePriority(const OmniGiProbe& probe,
                          const OmniGiViewFocus& focus) noexcept;

// Per-frame update budget: each frame selects at most updates_per_frame
// probes, oldest first, so every probe is refreshed within
// ceil(count / budget) frames and the per-frame cost is bounded no
// matter how large the scene is. With a view focus, selection scores
// age * priority instead: visible probes win the budget, unseen ones
// age until they are due anyway. The budget itself never changes.
class OmniGiUpdateScheduler {
public:
    explicit OmniGiUpdateScheduler(std::size_t updates_per_frame) noexcept
        : budget_(updates_per_frame) {}

    // Ages every probe by one frame and returns the indices to update
    // this frame (size <= budget). Selected probes have their age reset
    // by the caller after updating, or via MarkUpdated.
    std::vector<std::size_t> SelectForFrame(std::vector<OmniGiProbe>& probes);
    std::vector<std::size_t> SelectForFrame(std::vector<OmniGiProbe>& probes,
                                            const OmniGiViewFocus& focus);

    void MarkUpdated(OmniGiProbe& probe) const noexcept { probe.age_frames = 0; }
    std::size_t budget() const noexcept { return budget_; }

private:
    std::size_t budget_;
};

// ---- Test scenes ------------------------------------------------------
// The four scenes that decide whether Omni-GI may claim anything. Each
// carries its pass metric as data so results are numbers, not impressions.
enum class OmniGiTestSceneId : std::uint8_t {
    OffScreenColorWall,   // bounce from a colored wall outside the view
    WallLeak,             // bright room must not light the dark room
    CameraRotationFlicker,// same point, rotating camera, stable result
    MovingLight,          // bounce follows a moving light within budget
};

struct OmniGiTestScene {
    OmniGiTestSceneId id;
    const char* name;
    const char* setup;       // what is in the scene
    const char* metric;      // how the number is taken
    float pass_threshold;    // meaning depends on the scene, see metric
};

inline constexpr std::array<OmniGiTestScene, 4> OmniGiTestScenes() noexcept {
    return {{
        {OmniGiTestSceneId::OffScreenColorWall, "off-screen color wall",
         "red wall outside the camera view, white floor in view",
         "red share R/(R+G+B) of indirect light on the floor; "
         "screen-space alone scores ~1/3 (no red), probe layer must push it up",
         0.55f}, // pass: red share >= 0.55
        {OmniGiTestSceneId::WallLeak, "wall leak",
         "bright room and dark room separated by one wall",
         "indirect brightness in the dark room / in the bright room",
         0.05f}, // pass: leak ratio <= 0.05
        {OmniGiTestSceneId::CameraRotationFlicker, "camera rotation flicker",
         "fixed room, camera rotates 360 degrees around a sample point",
         "max relative variation of indirect light at the point over angles",
         0.02f}, // pass: variation <= 0.02
        {OmniGiTestSceneId::MovingLight, "moving light",
         "light jumps to a new position; probes update under frame budget",
         "frames until probe color reaches 90% of the new bounce, "
         "with per-frame updates never exceeding the budget",
         30.0f}, // pass: frames <= 30
    }};
}

} // namespace roe
