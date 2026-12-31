#include "roe_omni_gi_auto.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace roe {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kEpsilon = 1e-4f;

bool Finite(float v) noexcept { return std::isfinite(v); }
bool FiniteVec(const OmniGiVec3& v) noexcept {
    return Finite(v[0]) && Finite(v[1]) && Finite(v[2]);
}

float Clamp(float v, float lo, float hi) noexcept {
    return Finite(v) ? std::clamp(v, lo, hi) : lo;
}

OmniGiVec3 Sub(const OmniGiVec3& a, const OmniGiVec3& b) noexcept {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}
float Dot(const OmniGiVec3& a, const OmniGiVec3& b) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
OmniGiVec3 Normalized(const OmniGiVec3& v, const OmniGiVec3& fallback) noexcept {
    const float length = std::sqrt(Dot(v, v));
    if (!(length > 0.0f) || !Finite(length)) return fallback;
    return {v[0] / length, v[1] / length, v[2] / length};
}

// One analytic intersection. Geometry the origin sits inside is skipped:
// probes are culled out of solid geometry at placement, and shadow-ray
// origins are offset off their surface, so an inside origin means the
// shape is the one being shaded, not an occluder.
struct Intersection {
    float distance = std::numeric_limits<float>::max();
    OmniGiVec3 normal{0.0f, 1.0f, 0.0f};
    OmniGiColor albedo{1.0f, 1.0f, 1.0f};
    OmniGiColor emissive{0.0f, 0.0f, 0.0f};
    bool hit = false;
};

void Consider(Intersection& best, float distance, const OmniGiVec3& normal,
              const OmniGiColor& albedo, const OmniGiColor& emissive,
              float max_distance) noexcept {
    if (distance > kEpsilon && distance <= max_distance &&
        distance < best.distance) {
        best.distance = distance;
        best.normal = normal;
        best.albedo = albedo;
        best.emissive = emissive;
        best.hit = true;
    }
}

Intersection IntersectScene(const OmniGiAutoScene& scene,
                            const OmniGiVec3& origin,
                            const OmniGiVec3& direction,
                            float max_distance) noexcept {
    Intersection best{};
    const std::size_t box_count =
        std::min(scene.boxes.size(), kOmniGiAutoMaxBoxes);
    for (std::size_t i = 0; i < box_count; ++i) {
        const OmniGiAutoBox& box = scene.boxes[i];
        if (!FiniteVec(box.min) || !FiniteVec(box.max)) continue;
        float t_min = 0.0f;
        float t_max = max_distance;
        int hit_axis = -1;
        float hit_sign = 0.0f;
        bool missed = false;
        for (int axis = 0; axis < 3; ++axis) {
            const float lo = std::min(box.min[axis], box.max[axis]);
            const float hi = std::max(box.min[axis], box.max[axis]);
            if (std::abs(direction[axis]) < 1e-8f) {
                if (origin[axis] < lo || origin[axis] > hi) missed = true;
                continue;
            }
            const float inv = 1.0f / direction[axis];
            float t0 = (lo - origin[axis]) * inv;
            float t1 = (hi - origin[axis]) * inv;
            float sign = -1.0f; // entering through the lo face
            if (t0 > t1) {
                std::swap(t0, t1);
                sign = 1.0f; // entering through the hi face
            }
            if (t0 > t_min) {
                t_min = t0;
                hit_axis = axis;
                hit_sign = sign;
            }
            t_max = std::min(t_max, t1);
            if (t_min > t_max) missed = true;
        }
        if (missed || hit_axis < 0) continue; // hit_axis < 0: origin inside
        OmniGiVec3 normal{0.0f, 0.0f, 0.0f};
        normal[hit_axis] = hit_sign;
        Consider(best, t_min, normal, box.albedo, box.emissive, max_distance);
    }

    const std::size_t plane_count =
        std::min(scene.planes.size(), kOmniGiAutoMaxPlanes);
    for (std::size_t i = 0; i < plane_count; ++i) {
        const OmniGiAutoPlane& plane = scene.planes[i];
        if (!FiniteVec(plane.point) || !FiniteVec(plane.normal)) continue;
        const OmniGiVec3 normal =
            Normalized(plane.normal, OmniGiVec3{0.0f, 1.0f, 0.0f});
        const float denom = Dot(direction, normal);
        if (std::abs(denom) < 1e-8f) continue;
        const float t = Dot(Sub(plane.point, origin), normal) / denom;
        OmniGiVec3 facing = normal;
        if (denom > 0.0f) facing = {-normal[0], -normal[1], -normal[2]};
        Consider(best, t, facing, plane.albedo, plane.emissive, max_distance);
    }

    const std::size_t sphere_count =
        std::min(scene.spheres.size(), kOmniGiAutoMaxSpheres);
    for (std::size_t i = 0; i < sphere_count; ++i) {
        const OmniGiAutoSphere& sphere = scene.spheres[i];
        if (!FiniteVec(sphere.center) || !Finite(sphere.radius) ||
            sphere.radius <= 0.0f)
            continue;
        const OmniGiVec3 oc = Sub(origin, sphere.center);
        const float b = Dot(oc, direction);
        const float c = Dot(oc, oc) - sphere.radius * sphere.radius;
        if (c < 0.0f) continue; // origin inside
        const float discriminant = b * b - c;
        if (discriminant < 0.0f) continue;
        const float t = -b - std::sqrt(discriminant);
        if (t <= kEpsilon) continue;
        const OmniGiVec3 hit_point{origin[0] + direction[0] * t,
                                   origin[1] + direction[1] * t,
                                   origin[2] + direction[2] * t};
        const OmniGiVec3 normal = Normalized(
            Sub(hit_point, sphere.center), OmniGiVec3{0.0f, 1.0f, 0.0f});
        Consider(best, t, normal, sphere.albedo, sphere.emissive,
                 max_distance);
    }
    return best;
}

bool Occluded(const OmniGiAutoScene& scene, const OmniGiVec3& origin,
              const OmniGiVec3& direction, float max_distance) noexcept {
    return IntersectScene(scene, origin, direction, max_distance).hit;
}

} // namespace

OmniGiRayHit QueryOmniGiAutoScene(const OmniGiAutoScene& scene,
                                  const OmniGiVec3& origin,
                                  const OmniGiVec3& direction,
                                  float max_distance,
                                  std::size_t* shadow_rays) {
    OmniGiRayHit result{};
    if (!FiniteVec(origin) || !FiniteVec(direction) ||
        !Finite(max_distance) || max_distance <= 0.0f)
        return result;
    const OmniGiVec3 dir =
        Normalized(direction, OmniGiVec3{0.0f, 1.0f, 0.0f});
    const Intersection hit = IntersectScene(scene, origin, dir, max_distance);
    if (!hit.hit) return result;

    const OmniGiVec3 point{origin[0] + dir[0] * hit.distance,
                           origin[1] + dir[1] * hit.distance,
                           origin[2] + dir[2] * hit.distance};
    const OmniGiVec3 shadow_origin{
        point[0] + hit.normal[0] * 1e-3f,
        point[1] + hit.normal[1] * 1e-3f,
        point[2] + hit.normal[2] * 1e-3f};

    // Irradiance at the hit: ambient plus shadowed directional and
    // point lights. This is direct light only; the bounce itself comes
    // from probes measuring these surfaces, never from recursion.
    OmniGiColor irradiance{Clamp(scene.ambient, 0.0f, 4.0f),
                           Clamp(scene.ambient, 0.0f, 4.0f),
                           Clamp(scene.ambient, 0.0f, 4.0f)};
    if (Finite(scene.directional_intensity) &&
        scene.directional_intensity > 0.0f) {
        const OmniGiVec3 to_light = Normalized(
            scene.directional_direction, OmniGiVec3{0.0f, 1.0f, 0.0f});
        const float facing = Dot(hit.normal, to_light);
        if (facing > 0.0f) {
            if (shadow_rays) ++*shadow_rays;
            if (!Occluded(scene, shadow_origin, to_light, max_distance)) {
                const float scale =
                    Clamp(scene.directional_intensity, 0.0f, 16.0f) * facing;
                for (int c = 0; c < 3; ++c)
                    irradiance[c] +=
                        Clamp(scene.directional_color[c], 0.0f, 4.0f) * scale;
            }
        }
    }
    const std::size_t light_count =
        std::min(scene.point_lights.size(), kOmniGiAutoMaxPointLights);
    for (std::size_t i = 0; i < light_count; ++i) {
        const OmniGiAutoPointLight& light = scene.point_lights[i];
        if (!FiniteVec(light.position) || !Finite(light.intensity) ||
            light.intensity <= 0.0f)
            continue;
        const OmniGiVec3 to_light_vec = Sub(light.position, point);
        const float dist_sq = Dot(to_light_vec, to_light_vec);
        const float distance = std::sqrt(dist_sq);
        if (!(distance > kEpsilon)) continue;
        const OmniGiVec3 to_light{to_light_vec[0] / distance,
                                  to_light_vec[1] / distance,
                                  to_light_vec[2] / distance};
        const float facing = Dot(hit.normal, to_light);
        if (facing <= 0.0f) continue;
        if (shadow_rays) ++*shadow_rays;
        if (Occluded(scene, shadow_origin, to_light, distance)) continue;
        const float scale = Clamp(light.intensity, 0.0f, 1000.0f) * facing /
                            (1.0f + dist_sq);
        for (int c = 0; c < 3; ++c)
            irradiance[c] += Clamp(light.color[c], 0.0f, 4.0f) * scale;
    }

    result.hit = true;
    result.distance = hit.distance;
    result.normal = hit.normal;
    for (int c = 0; c < 3; ++c) {
        result.radiance[c] =
            std::max(0.0f, Finite(hit.emissive[c]) ? hit.emissive[c] : 0.0f) +
            Clamp(hit.albedo[c], 0.0f, 1.0f) * irradiance[c] / kPi;
    }
    return result;
}

void OmniGiAutoSystem::Configure(const OmniGiSettings& settings) {
    const bool placement_changed =
        settings.quality != settings_.quality ||
        settings.probe_spacing != settings_.probe_spacing ||
        settings.max_probes != settings_.max_probes ||
        settings.updates_per_frame != settings_.updates_per_frame;
    settings_ = settings;
    measure_ = DefaultOmniGiMeasureSettings(settings_);
    scheduler_ = OmniGiUpdateScheduler(settings_.updates_per_frame);
    if (placement_changed) placement_valid_ = false;
    if (settings_.quality == OmniGiQuality::Off) {
        probes_.clear();
        placement_valid_ = false;
    }
}

void OmniGiAutoSystem::Reset() noexcept {
    probes_.clear();
    placement_valid_ = false;
}

OmniGiAutoStats OmniGiAutoSystem::Frame(const OmniGiAutoScene& scene) {
    OmniGiAutoStats stats{};
    if (settings_.quality == OmniGiQuality::Off) {
        probes_.clear();
        placement_valid_ = false;
        return stats;
    }

    // Scene bounds from solid geometry. Planes are infinite, so they
    // only anchor the bounds when nothing solid exists.
    bool have_bounds = false;
    OmniGiVec3 bounds_min{0.0f, 0.0f, 0.0f};
    OmniGiVec3 bounds_max{0.0f, 0.0f, 0.0f};
    auto grow = [&](const OmniGiVec3& lo, const OmniGiVec3& hi) {
        if (!have_bounds) {
            bounds_min = lo;
            bounds_max = hi;
            have_bounds = true;
            return;
        }
        for (int axis = 0; axis < 3; ++axis) {
            bounds_min[axis] = std::min(bounds_min[axis], lo[axis]);
            bounds_max[axis] = std::max(bounds_max[axis], hi[axis]);
        }
    };
    const std::size_t box_count =
        std::min(scene.boxes.size(), kOmniGiAutoMaxBoxes);
    for (std::size_t i = 0; i < box_count; ++i) {
        const OmniGiAutoBox& box = scene.boxes[i];
        if (!FiniteVec(box.min) || !FiniteVec(box.max)) continue;
        OmniGiVec3 lo, hi;
        for (int axis = 0; axis < 3; ++axis) {
            lo[axis] = std::min(box.min[axis], box.max[axis]);
            hi[axis] = std::max(box.min[axis], box.max[axis]);
        }
        grow(lo, hi);
    }
    const std::size_t sphere_count =
        std::min(scene.spheres.size(), kOmniGiAutoMaxSpheres);
    for (std::size_t i = 0; i < sphere_count; ++i) {
        const OmniGiAutoSphere& sphere = scene.spheres[i];
        if (!FiniteVec(sphere.center) || !Finite(sphere.radius) ||
            sphere.radius <= 0.0f)
            continue;
        grow({sphere.center[0] - sphere.radius,
              sphere.center[1] - sphere.radius,
              sphere.center[2] - sphere.radius},
             {sphere.center[0] + sphere.radius,
              sphere.center[1] + sphere.radius,
              sphere.center[2] + sphere.radius});
    }
    if (!have_bounds && !scene.planes.empty() &&
        FiniteVec(scene.planes.front().point)) {
        const OmniGiVec3& p = scene.planes.front().point;
        const float extent = std::max(1.0f, settings_.probe_spacing * 2.0f);
        grow({p[0] - extent, p[1], p[2] - extent},
             {p[0] + extent, p[1] + extent, p[2] + extent});
    }
    if (!have_bounds) {
        probes_.clear();
        placement_valid_ = false;
        return stats;
    }
    stats.bounds_min = bounds_min;
    stats.bounds_max = bounds_max;

    const float spacing = Clamp(settings_.probe_spacing, 0.05f, 100.0f);
    bool need_placement = !placement_valid_ || probes_.empty();
    if (!need_placement) {
        for (int axis = 0; axis < 3; ++axis) {
            if (std::abs(bounds_min[axis] - placed_bounds_min_[axis]) >
                    spacing * 0.5f ||
                std::abs(bounds_max[axis] - placed_bounds_max_[axis]) >
                    spacing * 0.5f)
                need_placement = true;
        }
    }
    if (need_placement) {
        // Shrink by half a spacing so probes sit inside the room, not
        // embedded in its walls; tiny bounds collapse to their center.
        OmniGiVec3 inner_min, inner_max;
        for (int axis = 0; axis < 3; ++axis) {
            const float center = (bounds_min[axis] + bounds_max[axis]) * 0.5f;
            inner_min[axis] =
                std::min(bounds_min[axis] + spacing * 0.5f, center);
            inner_max[axis] =
                std::max(bounds_max[axis] - spacing * 0.5f, center);
        }
        OmniGiSettings placement = settings_;
        placement.max_probes = std::min(settings_.max_probes,
                                        OmniGiScreenProbeCap(settings_.quality));
        std::vector<OmniGiProbe> placed =
            PlaceOmniGiProbes(inner_min, inner_max, placement);
        // Cull probes embedded in solid geometry: they would measure
        // the inside of a wall and leak its color everywhere.
        std::vector<OmniGiProbe> kept;
        kept.reserve(placed.size());
        for (const OmniGiProbe& probe : placed) {
            bool inside = false;
            for (std::size_t i = 0; i < box_count && !inside; ++i) {
                const OmniGiAutoBox& box = scene.boxes[i];
                if (!FiniteVec(box.min) || !FiniteVec(box.max)) continue;
                inside = true;
                for (int axis = 0; axis < 3; ++axis) {
                    const float lo =
                        std::min(box.min[axis], box.max[axis]) - 0.01f;
                    const float hi =
                        std::max(box.min[axis], box.max[axis]) + 0.01f;
                    if (probe.position[axis] < lo ||
                        probe.position[axis] > hi)
                        inside = false;
                }
            }
            for (std::size_t i = 0; i < sphere_count && !inside; ++i) {
                const OmniGiAutoSphere& sphere = scene.spheres[i];
                if (!FiniteVec(sphere.center) || !Finite(sphere.radius))
                    continue;
                const OmniGiVec3 d = Sub(probe.position, sphere.center);
                inside = Dot(d, d) < sphere.radius * sphere.radius;
            }
            if (!inside) kept.push_back(probe);
        }
        if (kept.empty() && !placed.empty()) {
            // Whole grid inside geometry (tiny or solid scene): keep one
            // probe at the bounds center rather than none at all.
            OmniGiProbe probe{};
            for (int axis = 0; axis < 3; ++axis)
                probe.position[axis] =
                    (bounds_min[axis] + bounds_max[axis]) * 0.5f;
            kept.push_back(probe);
        }
        probes_ = std::move(kept);
        placed_bounds_min_ = bounds_min;
        placed_bounds_max_ = bounds_max;
        placement_valid_ = true;
        stats.replaced = true;
    }
    stats.probes_placed = probes_.size();

    OmniGiMeasureSettings measure = measure_;
    measure.environment = scene.environment;
    std::size_t shadow_rays = 0;
    const OmniGiSceneQuery query =
        [&scene, &shadow_rays](const OmniGiVec3& origin,
                               const OmniGiVec3& direction,
                               float max_distance) {
            return QueryOmniGiAutoScene(scene, origin, direction,
                                        max_distance, &shadow_rays);
        };
    const OmniGiFrameStats frame =
        MeasureOmniGiFrame(probes_, query, settings_, measure, scheduler_);
    stats.probes_updated = frame.probes_updated;
    stats.rays_cast = frame.rays_cast;
    stats.shadow_rays_cast = shadow_rays;
    return stats;
}

} // namespace roe
