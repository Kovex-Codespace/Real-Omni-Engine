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


OmniGiVec3 Cross(const OmniGiVec3& a, const OmniGiVec3& b) noexcept {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0]};
}

// Exact ray/triangle (Moller-Trumbore, double-sided). Normal faces
// the ray's open side, matching the analytic shapes.
bool IntersectTriangle(const OmniGiAutoTriangle& tri,
                       const OmniGiVec3& origin,
                       const OmniGiVec3& direction, float max_distance,
                       float& out_distance,
                       OmniGiVec3& out_normal) noexcept {
    const OmniGiVec3 e1 = Sub(tri.vertices[1], tri.vertices[0]);
    const OmniGiVec3 e2 = Sub(tri.vertices[2], tri.vertices[0]);
    const OmniGiVec3 pvec = Cross(direction, e2);
    const float det = Dot(e1, pvec);
    if (std::abs(det) < 1e-9f) return false;
    const float inv_det = 1.0f / det;
    const OmniGiVec3 tvec = Sub(origin, tri.vertices[0]);
    const float u = Dot(tvec, pvec) * inv_det;
    if (u < -1e-6f || u > 1.0f + 1e-6f) return false;
    const OmniGiVec3 qvec = Cross(tvec, e1);
    const float v = Dot(direction, qvec) * inv_det;
    if (v < -1e-6f || u + v > 1.0f + 1e-6f) return false;
    const float t = Dot(e2, qvec) * inv_det;
    if (t <= kEpsilon || t > max_distance) return false;
    OmniGiVec3 normal = Normalized(Cross(e1, e2), OmniGiVec3{0.0f, 1.0f, 0.0f});
    if (Dot(normal, direction) > 0.0f)
        normal = {-normal[0], -normal[1], -normal[2]};
    out_distance = t;
    out_normal = normal;
    return true;
}

bool RayBoxOverlap(const OmniGiVec3& lo, const OmniGiVec3& hi,
                   const OmniGiVec3& origin, const OmniGiVec3& direction,
                   float max_distance) noexcept {
    float t_min = 0.0f;
    float t_max = max_distance;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1e-8f) {
            if (origin[axis] < lo[axis] || origin[axis] > hi[axis])
                return false;
            continue;
        }
        const float inv = 1.0f / direction[axis];
        float t0 = (lo[axis] - origin[axis]) * inv;
        float t1 = (hi[axis] - origin[axis]) * inv;
        if (t0 > t1) std::swap(t0, t1);
        t_min = std::max(t_min, t0);
        t_max = std::min(t_max, t1);
        if (t_min > t_max) return false;
    }
    return true;
}

// Build the triangle BVH into the scene cache (median split on the
// widest centroid axis, leaves of at most 8). Allocation failure
// leaves the cache empty and queries fall back to a bounded linear
// scan, so a weak PC never crashes on GI bookkeeping.
void EnsureTriangleBvh(const OmniGiAutoScene& scene) noexcept {
    const std::size_t count =
        std::min(scene.triangles.size(), kOmniGiAutoMaxTriangles);
    if (scene.triangle_bvh_count == count) return;
    scene.triangle_bvh.clear();
    scene.triangle_order.clear();
    scene.triangle_bvh_count = count;
    if (count == 0) return;
    try {
        scene.triangle_order.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            scene.triangle_order.push_back(static_cast<std::uint32_t>(i));
        std::vector<std::pair<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>>>
            stack;
        scene.triangle_bvh.emplace_back();
        stack.push_back({0, {0, static_cast<std::uint32_t>(count)}});
        while (!stack.empty()) {
            const auto [node_index, range] = stack.back();
            stack.pop_back();
            const std::uint32_t start = range.first;
            const std::uint32_t end = range.second;
            OmniGiVec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
            OmniGiVec3 clo{1e30f, 1e30f, 1e30f}, chi{-1e30f, -1e30f, -1e30f};
            for (std::uint32_t i = start; i < end; ++i) {
                const OmniGiAutoTriangle& tri =
                    scene.triangles[scene.triangle_order[i]];
                OmniGiVec3 centroid{0.0f, 0.0f, 0.0f};
                for (const OmniGiVec3& v : tri.vertices)
                    for (int axis = 0; axis < 3; ++axis) {
                        lo[axis] = std::min(lo[axis], v[axis]);
                        hi[axis] = std::max(hi[axis], v[axis]);
                        centroid[axis] += v[axis] / 3.0f;
                    }
                for (int axis = 0; axis < 3; ++axis) {
                    clo[axis] = std::min(clo[axis], centroid[axis]);
                    chi[axis] = std::max(chi[axis], centroid[axis]);
                }
            }
            OmniGiAutoBvhNode& node = scene.triangle_bvh[node_index];
            node.min = lo;
            node.max = hi;
            if (end - start <= 8) {
                node.start = start;
                node.count = end - start;
                continue;
            }
            int axis = 0;
            for (int a = 1; a < 3; ++a)
                if (chi[a] - clo[a] > chi[axis] - clo[axis]) axis = a;
            const std::uint32_t mid = start + (end - start) / 2;
            std::nth_element(
                scene.triangle_order.begin() + start,
                scene.triangle_order.begin() + mid,
                scene.triangle_order.begin() + end,
                [&](std::uint32_t a, std::uint32_t b) {
                    const auto centroid_axis = [&](std::uint32_t idx) {
                        const OmniGiAutoTriangle& tri = scene.triangles[idx];
                        return (tri.vertices[0][axis] + tri.vertices[1][axis] +
                                tri.vertices[2][axis]) / 3.0f;
                    };
                    return centroid_axis(a) < centroid_axis(b);
                });
            const std::uint32_t left =
                static_cast<std::uint32_t>(scene.triangle_bvh.size());
            scene.triangle_bvh.emplace_back();
            scene.triangle_bvh.emplace_back();
            scene.triangle_bvh[node_index].left = left;
            scene.triangle_bvh[node_index].right = left + 1;
            stack.push_back({left, {start, mid}});
            stack.push_back({left + 1, {mid, end}});
        }
    } catch (...) {
        scene.triangle_bvh.clear();
        scene.triangle_order.clear();
    }
}

void IntersectTriangles(const OmniGiAutoScene& scene,
                        const OmniGiVec3& origin,
                        const OmniGiVec3& direction, float max_distance,
                        Intersection& best) noexcept {
    const std::size_t count =
        std::min(scene.triangles.size(), kOmniGiAutoMaxTriangles);
    if (count == 0) return;
    EnsureTriangleBvh(scene);
    auto test_one = [&](std::size_t index) {
        const OmniGiAutoTriangle& tri = scene.triangles[index];
        float distance = 0.0f;
        OmniGiVec3 normal{0.0f, 1.0f, 0.0f};
        if (IntersectTriangle(tri, origin, direction, max_distance,
                              distance, normal))
            Consider(best, distance, normal, tri.albedo, tri.emissive,
                     max_distance);
    };
    if (scene.triangle_bvh.empty()) { // allocation-failure fallback
        for (std::size_t i = 0; i < count; ++i) test_one(i);
        return;
    }
    std::uint32_t stack[64];
    int depth = 0;
    stack[depth++] = 0;
    while (depth > 0) {
        const OmniGiAutoBvhNode& node = scene.triangle_bvh[stack[--depth]];
        if (!RayBoxOverlap(node.min, node.max, origin, direction,
                           std::min(max_distance, best.distance)))
            continue;
        if (node.count > 0) {
            for (std::uint32_t i = 0; i < node.count; ++i)
                test_one(scene.triangle_order[node.start + i]);
        } else if (depth + 2 <= 64) {
            stack[depth++] = node.left;
            stack[depth++] = node.right;
        }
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
        if (!box.occludes) continue; // bounds/culling only, see header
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
    IntersectTriangles(scene, origin, direction, max_distance, best);
    return best;
}

bool Occluded(const OmniGiAutoScene& scene, const OmniGiVec3& origin,
              const OmniGiVec3& direction, float max_distance) noexcept {
    return IntersectScene(scene, origin, direction, max_distance).hit;
}

// Previous-frame bounce at a surface point, for multi-bounce feedback.
// Same weighting as the screen composite (world-fixed influence
// radius, window, leak factor, facing, directional estimate), so the
// feedback is local: a bright room's far probes cannot spread bounce
// into the dark room through normalization. Returns color scaled by
// confidence and coverage; zero when nothing usable is near.
OmniGiColor FeedbackBounce(const std::vector<OmniGiProbe>& probes,
                           const OmniGiProbeGrid& grid,
                           const OmniGiVec3& point,
                           const OmniGiVec3& normal,
                           const OmniGiSettings& settings) noexcept {
    OmniGiColor result{0.0f, 0.0f, 0.0f};
    // Tighter radius than the screen composite: feedback that reaches
    // across the room spreads one object's bounce everywhere and
    // stops following it when it moves.
    const float radius = std::max(2.0f, settings.probe_spacing * 1.0f);
    double weight_sum = 0.0;
    std::array<double, 3> color_sum{0.0, 0.0, 0.0};
    double confidence_sum = 0.0;
    // Grid candidates only: feedback cost follows local density, not
    // field size (worst case still the whole field, cap-bounded).
    std::vector<std::uint32_t> candidates;
    candidates.reserve(64);
    OmniGiGridCandidates(grid, point, candidates);
    const std::size_t scan_count =
        grid.empty() ? probes.size() : candidates.size();
    for (std::size_t scan = 0; scan < scan_count; ++scan) {
        const OmniGiProbe& probe =
            grid.empty() ? probes[scan] : probes[candidates[scan]];
        if (probe.confidence <= 0.0f) continue;
        const OmniGiVec3 delta = Sub(point, probe.position);
        const float dist_sq = Dot(delta, delta);
        if (dist_sq >= radius * radius) continue;
        const float leak =
            OmniGiLeakFactor(probe, point, settings.leak_softness);
        if (leak <= 0.0f) continue;
        const float dist = std::sqrt(dist_sq);
        float facing = 1.0f;
        if (dist > 1e-4f) {
            const float cosine = -Dot(normal, delta) / dist;
            facing = 0.25f +
                     0.75f * Clamp(cosine * 0.5f + 0.5f, 0.0f, 1.0f);
        }
        const float window = 1.0f - dist_sq / (radius * radius);
        const float confidence = Clamp(probe.confidence, 0.0f, 1.0f);
        const float weight = window * window * leak * facing * confidence /
                             (0.25f + dist_sq);
        if (weight <= 0.0f) continue;
        weight_sum += weight;
        const OmniGiColor directional = EvaluateOmniGiProbe(probe, normal);
        for (int c = 0; c < 3; ++c)
            color_sum[c] += directional[c] * weight;
        confidence_sum += confidence * weight;
    }
    if (weight_sum <= 0.0) return result;
    // No coverage fade here (unlike the screen composite): the hit
    // surface is inside the probe field by construction, and fading
    // by weight sum would double-count sparsity that the normalized
    // average already handles, starving the second bounce.
    const float confidence =
        Clamp(static_cast<float>(confidence_sum / weight_sum), 0.0f, 1.0f);
    for (int c = 0; c < 3; ++c)
        result[c] = static_cast<float>(color_sum[c] / weight_sum) *
                    confidence;
    return result;
}

} // namespace

OmniGiRayHit QueryOmniGiAutoScene(const OmniGiAutoScene& scene,
                                  const OmniGiVec3& origin,
                                  const OmniGiVec3& direction,
                                  float max_distance,
                                  std::size_t* shadow_rays,
                                  OmniGiColor* hit_albedo) {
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
    // point lights. This is direct light only; the automatic loop adds
    // the previous frame's probe bounce on top (multi-bounce by
    // feedback, never by recursion inside one query).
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
        const float albedo = Clamp(hit.albedo[c], 0.0f, 1.0f);
        if (hit_albedo) (*hit_albedo)[c] = albedo;
        result.radiance[c] =
            std::max(0.0f, Finite(hit.emissive[c]) ? hit.emissive[c] : 0.0f) +
            albedo * irradiance[c] / kPi;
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
    const std::size_t triangle_count =
        std::min(scene.triangles.size(), kOmniGiAutoMaxTriangles);
    for (std::size_t i = 0; i < triangle_count; ++i) {
        const OmniGiAutoTriangle& tri = scene.triangles[i];
        for (const OmniGiVec3& v : tri.vertices)
            if (FiniteVec(v)) grow(v, v);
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
        // Adaptive density: a small scene at the default spacing uses
        // only a fraction of the probe budget (11 of 64 in a room),
        // which is what makes bounce look like round blobs. Shrink
        // spacing while the grid still fits the same hard cap, so the
        // budget is spent on locality instead of left unused. The cap
        // itself never grows, so weak-PC cost bounds are unchanged.
        for (int guard = 0; guard < 24; ++guard) {
            if (placed.size() * 2 >= placement.max_probes) break;
            OmniGiSettings denser = placement;
            denser.probe_spacing = placement.probe_spacing * 0.85f;
            if (denser.probe_spacing < 0.35f) break;
            std::vector<OmniGiProbe> candidate =
                PlaceOmniGiProbes(inner_min, inner_max, denser);
            if (candidate.size() < placed.size() ||
                candidate.size() > placement.max_probes)
                break;
            // Equal counts still shrink spacing: the grid count jumps
            // in steps, so keep going until it actually grows.
            placement = denser;
            if (candidate.size() > placed.size())
                placed = std::move(candidate);
        }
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
    // Multi-bounce by feedback: surfaces measured this frame also
    // reflect the previous frame's probe field, so light bounces
    // wall -> floor -> wall over successive frames instead of stopping
    // after one bounce. The snapshot is the field as of last frame
    // (probes are updated in place below); sampling it is bounded by
    // rays_cast * probes_placed evaluations. The feedback gain is
    // capped at 0.50 (times albedo <= 1 and confidence <= 1): a white
    // room's physical gain approaches albedo itself, but uncapped
    // feedback converges too slowly and follows moving objects late,
    // which breaks the flicker and follow budgets. 0.50 keeps the
    // per-frame loop gain (gain * temporal blend) well under 1, so
    // the field still converges in a few frames and a moving light
    // is followed inside budget, while the second and third bounces
    // carry close to their physical weight. Leak guards apply to
    // the feedback sample too, so bounce does not cross walls either.
    // Third quality pass: gain 0.38 -> 0.50 for a richer look on the
    // Recommended target (RTX 3060 class; ROE squeezes an ordinary
    // PC rather than designing for the weakest one). Measured cost:
    // multi-bounce convergence x1.39 -> x1.56, flicker 0.00435 ->
    // 0.00772 (pass <= 0.02), moving light 7 -> 9 frames (pass <= 30),
    // leak ratio 0.0108 -> 0.0119 (pass <= 0.05).
    constexpr float kFeedbackGain = 0.50f;
    const std::vector<OmniGiProbe> previous = probes_;
    const OmniGiSettings settings = settings_;
    const OmniGiProbeGrid previous_grid = BuildOmniGiProbeGrid(
        previous, std::max(2.0f, settings.probe_spacing * 1.0f));
    const OmniGiSceneQuery query =
        [&scene, &shadow_rays, &previous, &previous_grid, &settings](
            const OmniGiVec3& origin, const OmniGiVec3& direction,
            float max_distance) {
            OmniGiColor albedo{0.0f, 0.0f, 0.0f};
            OmniGiRayHit hit = QueryOmniGiAutoScene(
                scene, origin, direction, max_distance, &shadow_rays,
                &albedo);
            if (hit.hit && !previous.empty()) {
                const OmniGiVec3 point{
                    origin[0] + direction[0] * hit.distance +
                        hit.normal[0] * 0.1f,
                    origin[1] + direction[1] * hit.distance +
                        hit.normal[1] * 0.1f,
                    origin[2] + direction[2] * hit.distance +
                        hit.normal[2] * 0.1f};
                const OmniGiColor bounce = FeedbackBounce(
                    previous, previous_grid, point, hit.normal, settings);
                for (int c = 0; c < 3; ++c)
                    hit.radiance[c] +=
                        kFeedbackGain * albedo[c] * bounce[c];
            }
            return hit;
        };
    const OmniGiFrameStats frame =
        MeasureOmniGiFrame(probes_, query, settings_, measure, scheduler_,
                           focus_);
    stats.probes_updated = frame.probes_updated;
    stats.rays_cast = frame.rays_cast;
    stats.shadow_rays_cast = shadow_rays;
    return stats;
}

} // namespace roe
