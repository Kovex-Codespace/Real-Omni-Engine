#include "roe_physics.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace roe {
namespace {

bool Finite(Vec3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
float Length(Vec3 v) noexcept { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
Vec3 Add(Vec3 a, Vec3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Sub(Vec3 a, Vec3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Scale(Vec3 a, float s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
float Dot(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(Vec3 a, Vec3 b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float Axis(Vec3 v, int i) noexcept { return i == 0 ? v.x : (i == 1 ? v.y : v.z); }
void SetAxis(Vec3& v, int i, float value) noexcept {
    if (i == 0) v.x = value; else if (i == 1) v.y = value; else v.z = value;
}

// Body orientation: local X/Y/Z axes in world space. Uses the same Euler
// order as the scene transform (document rotation is radians).
struct Basis {
    Vec3 axis[3]{{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
};

Basis BasisFromRotation(Vec3 rotation) noexcept {
    Basis basis;
    if (!Finite(rotation)) return basis;
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    // Wrap before sin/cos so even large finite angles lose no precision.
    const double rx = std::fmod(static_cast<double>(rotation.x), kTwoPi);
    const double ry = std::fmod(static_cast<double>(rotation.y), kTwoPi);
    const double rz = std::fmod(static_cast<double>(rotation.z), kTwoPi);
    const double sx = std::sin(rx), cx = std::cos(rx);
    const double sy = std::sin(ry), cy = std::cos(ry);
    const double sz = std::sin(rz), cz = std::cos(rz);
    basis.axis[0] = {static_cast<float>(cz * cy), static_cast<float>(sz * cy),
                     static_cast<float>(-sy)};
    basis.axis[1] = {static_cast<float>(cz * sy * sx - sz * cx),
                     static_cast<float>(sz * sy * sx + cz * cx),
                     static_cast<float>(cy * sx)};
    basis.axis[2] = {static_cast<float>(cz * sy * cx + sz * sx),
                     static_cast<float>(sz * sy * cx - cz * sx),
                     static_cast<float>(cy * cx)};
    return basis;
}

Vec3 Rotate(const Basis& basis, Vec3 v) noexcept {
    return Add(Add(Scale(basis.axis[0], v.x), Scale(basis.axis[1], v.y)),
               Scale(basis.axis[2], v.z));
}
Vec3 InverseRotate(const Basis& basis, Vec3 v) noexcept {
    return {Dot(basis.axis[0], v), Dot(basis.axis[1], v), Dot(basis.axis[2], v)};
}

Vec3 CenterOf(const PhysicsBody& body, const Basis& basis) noexcept {
    return Add(body.position, Rotate(basis, body.collider.offset));
}
float InverseMass(const PhysicsBody& body) noexcept {
    return body.rigid.is_static ? 0.0f : 1.0f / body.rigid.mass;
}
// Smallest collider feature, used to size substeps against tunneling.
float MinFeature(const PhysicsBody& body) noexcept {
    if (body.collider.shape == ColliderShape::Sphere) return body.collider.radius;
    const Vec3 h = body.collider.half_extents;
    return std::min(h.x, std::min(h.y, h.z));
}
void CapSpeed(Vec3& velocity) noexcept {
    const float speed = Length(velocity);
    if (speed > kMaxSpeed) velocity = Scale(velocity, kMaxSpeed / speed);
    if (!Finite(velocity)) velocity = {};
}

struct Contact {
    Vec3 normal{}; // from A toward B
    float penetration = 0.0f;
};

// Separating-axis test for two oriented boxes (also covers axis-aligned
// boxes when rotation is zero). The minimum-overlap axis wins; the
// normal is oriented from A toward B.
bool BoxBox(const PhysicsBody& a, const Basis& ba, const PhysicsBody& b,
            const Basis& bb, Contact& out) noexcept {
    const Vec3 ca = CenterOf(a, ba);
    const Vec3 cb = CenterOf(b, bb);
    if (!Finite(ca) || !Finite(cb)) return false;
    const Vec3 delta = Sub(cb, ca);
    const Vec3 ha = a.collider.half_extents;
    const Vec3 hb = b.collider.half_extents;

    float best = 0.0f;
    bool have_best = false;
    Vec3 best_normal{};

    auto test_axis = [&](Vec3 candidate) -> bool {
        const float length2 = Dot(candidate, candidate);
        if (length2 < 1.0e-10f) return true; // parallel edge pair: skip
        const Vec3 axis = Scale(candidate, 1.0f / std::sqrt(length2));
        float ra = 0.0f;
        float rb = 0.0f;
        for (int i = 0; i < 3; ++i) {
            ra += Axis(ha, i) * std::fabs(Dot(ba.axis[i], axis));
            rb += Axis(hb, i) * std::fabs(Dot(bb.axis[i], axis));
        }
        const float distance = Dot(delta, axis);
        const float overlap = ra + rb - std::fabs(distance);
        if (overlap <= 0.0f) return false;
        if (!have_best || overlap < best) {
            best = overlap;
            best_normal = distance < 0.0f ? Scale(axis, -1.0f) : axis;
            have_best = true;
        }
        return true;
    };

    for (int i = 0; i < 3; ++i) {
        if (!test_axis(ba.axis[i])) return false;
    }
    for (int i = 0; i < 3; ++i) {
        if (!test_axis(bb.axis[i])) return false;
    }
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            if (!test_axis(Cross(ba.axis[i], bb.axis[j]))) return false;
        }
    }
    if (!have_best || !Finite(best_normal) || !std::isfinite(best)) return false;
    out.normal = best_normal;
    out.penetration = best;
    return true;
}

bool SphereSphere(const PhysicsBody& a, const Basis& ba, const PhysicsBody& b,
                  const Basis& bb, Contact& out) noexcept {
    const Vec3 ca = CenterOf(a, ba);
    const Vec3 cb = CenterOf(b, bb);
    if (!Finite(ca) || !Finite(cb)) return false;
    const Vec3 delta = Sub(cb, ca);
    const float radii = a.collider.radius + b.collider.radius;
    const float dist2 = Dot(delta, delta);
    if (dist2 >= radii * radii) return false;
    const float dist = std::sqrt(dist2);
    out.penetration = radii - dist;
    out.normal = dist > 1e-6f ? Scale(delta, 1.0f / dist) : Vec3{0.0f, 1.0f, 0.0f};
    return true;
}

// Normal points from the box toward the sphere.
bool BoxSphere(const PhysicsBody& box, const Basis& box_basis,
               const PhysicsBody& sphere, const Basis& sphere_basis,
               Contact& out) noexcept {
    const Vec3 box_center = CenterOf(box, box_basis);
    const Vec3 sphere_center = CenterOf(sphere, sphere_basis);
    if (!Finite(box_center) || !Finite(sphere_center)) return false;
    // Work in the box's local frame: the box is axis-aligned there.
    const Vec3 local = InverseRotate(box_basis, Sub(sphere_center, box_center));
    const Vec3 h = box.collider.half_extents;
    const Vec3 closest{std::clamp(local.x, -h.x, h.x), std::clamp(local.y, -h.y, h.y),
                       std::clamp(local.z, -h.z, h.z)};
    const Vec3 delta = Sub(local, closest);
    const float dist2 = Dot(delta, delta);
    const float radius = sphere.collider.radius;
    if (dist2 > radius * radius) return false;
    Vec3 local_normal{};
    if (dist2 > 1e-12f) {
        const float dist = std::sqrt(dist2);
        local_normal = Scale(delta, 1.0f / dist);
        out.penetration = radius - dist;
    } else {
        // Sphere center inside the box: leave through the nearest face.
        float best = 0.0f;
        int best_axis = 0;
        for (int i = 0; i < 3; ++i) {
            const float depth = Axis(h, i) - std::fabs(Axis(local, i));
            if (i == 0 || depth < best) { best = depth; best_axis = i; }
        }
        local_normal = {};
        SetAxis(local_normal, best_axis, Axis(local, best_axis) < 0.0f ? -1.0f : 1.0f);
        out.penetration = best + radius;
    }
    out.normal = Rotate(box_basis, local_normal);
    if (!Finite(out.normal) || !std::isfinite(out.penetration)) return false;
    return true;
}

bool FindContact(const PhysicsBody& a, const Basis& ba, const PhysicsBody& b,
                 const Basis& bb, Contact& out) noexcept {
    const bool a_sphere = a.collider.shape == ColliderShape::Sphere;
    const bool b_sphere = b.collider.shape == ColliderShape::Sphere;
    if (a_sphere && b_sphere) return SphereSphere(a, ba, b, bb, out);
    if (!a_sphere && !b_sphere) return BoxBox(a, ba, b, bb, out);
    if (!a_sphere && b_sphere) return BoxSphere(a, ba, b, bb, out);
    if (!BoxSphere(b, bb, a, ba, out)) return false;
    out.normal = Scale(out.normal, -1.0f); // flip to A -> B
    return true;
}

void SolveContact(PhysicsBody& a, PhysicsBody& b, const Contact& contact) noexcept {
    const float inv_a = InverseMass(a);
    const float inv_b = InverseMass(b);
    const float inv_sum = inv_a + inv_b;
    if (inv_sum <= 0.0f) return; // two static bodies never move
    const float normal_length = Length(contact.normal);
    if (!std::isfinite(normal_length) || normal_length < 1e-6f ||
        !std::isfinite(contact.penetration) || contact.penetration <= 0.0f) {
        return;
    }
    const Vec3 normal = Scale(contact.normal, 1.0f / normal_length);
    // Never push out by an absurd distance; keep the solver bounded even
    // if a malformed contact somehow reaches it.
    const float penetration = std::min(contact.penetration, kMaxColliderSize * 2.0f);

    // Positional push-out, split by inverse mass.
    const Vec3 correction = Scale(normal, penetration / inv_sum);
    a.position = Sub(a.position, Scale(correction, inv_a));
    b.position = Add(b.position, Scale(correction, inv_b));

    const Vec3 relative = Sub(b.rigid.velocity, a.rigid.velocity);
    const float normal_speed = Dot(relative, normal);
    if (normal_speed >= 0.0f) return; // already separating

    // Restitution: the bouncier surface wins, but slow impacts rest
    // instead of jittering forever.
    float restitution = std::max(a.rigid.restitution, b.rigid.restitution);
    if (-normal_speed < 1.0f) restitution = 0.0f;
    const float impulse = -(1.0f + restitution) * normal_speed / inv_sum;
    a.rigid.velocity = Sub(a.rigid.velocity, Scale(normal, impulse * inv_a));
    b.rigid.velocity = Add(b.rigid.velocity, Scale(normal, impulse * inv_b));

    // Minimal friction: oppose tangential sliding, clamped by the
    // normal impulse (Coulomb).
    const Vec3 after = Sub(b.rigid.velocity, a.rigid.velocity);
    const Vec3 tangent_velocity =
        Sub(after, Scale(normal, Dot(after, normal)));
    const float tangent_speed = Length(tangent_velocity);
    if (tangent_speed <= 1e-6f) return;
    const Vec3 tangent = Scale(tangent_velocity, 1.0f / tangent_speed);
    const float mu = std::sqrt(a.rigid.friction * b.rigid.friction);
    const float friction_impulse =
        std::min(tangent_speed / inv_sum, mu * impulse);
    a.rigid.velocity = Add(a.rigid.velocity, Scale(tangent, friction_impulse * inv_a));
    b.rigid.velocity = Sub(b.rigid.velocity, Scale(tangent, friction_impulse * inv_b));
}

} // namespace

bool IsValidPhysicsBody(const PhysicsBody& body, std::string& error) {
    const RigidBody& r = body.rigid;
    const Collider& c = body.collider;
    if (!Finite(body.position) || std::fabs(body.position.x) > kMaxPosition ||
        std::fabs(body.position.y) > kMaxPosition ||
        std::fabs(body.position.z) > kMaxPosition) {
        error = "physics position must be finite and within range";
        return false;
    }
    if (!Finite(body.rotation) || std::fabs(body.rotation.x) > kMaxRotation ||
        std::fabs(body.rotation.y) > kMaxRotation ||
        std::fabs(body.rotation.z) > kMaxRotation) {
        error = "physics rotation must be finite and within range";
        return false;
    }
    if (!r.is_static &&
        (!std::isfinite(r.mass) || r.mass < kMinMass || r.mass > kMaxMass)) {
        error = "physics mass must be between 0.001 and 1000000";
        return false;
    }
    if (!std::isfinite(r.restitution) || r.restitution < 0.0f || r.restitution > 1.0f) {
        error = "physics restitution must be in [0, 1]";
        return false;
    }
    if (!std::isfinite(r.friction) || r.friction < 0.0f || r.friction > 4.0f) {
        error = "physics friction must be in [0, 4]";
        return false;
    }
    if (!Finite(r.velocity) || Length(r.velocity) > kMaxSpeed) {
        error = "physics velocity must be finite and within range";
        return false;
    }
    if (!Finite(c.offset) || std::fabs(c.offset.x) > kMaxColliderSize ||
        std::fabs(c.offset.y) > kMaxColliderSize ||
        std::fabs(c.offset.z) > kMaxColliderSize) {
        error = "collider offset must be finite and within range";
        return false;
    }
    if (c.shape == ColliderShape::Sphere) {
        if (!std::isfinite(c.radius) || c.radius <= 0.0f || c.radius > kMaxColliderSize) {
            error = "sphere collider radius must be in (0, 1000]";
            return false;
        }
    } else {
        const Vec3 h = c.half_extents;
        if (!Finite(h) || h.x <= 0.0f || h.y <= 0.0f || h.z <= 0.0f ||
            h.x > kMaxColliderSize || h.y > kMaxColliderSize || h.z > kMaxColliderSize) {
            error = "box collider half extents must be in (0, 1000]";
            return false;
        }
    }
    error.clear();
    return true;
}

bool PhysicsWorld::SetGravity(Vec3 gravity) noexcept {
    if (!Finite(gravity) || Length(gravity) > 1000.0f) return false;
    gravity_ = gravity;
    return true;
}

std::optional<std::size_t> PhysicsWorld::AddBody(const PhysicsBody& body) {
    std::string error;
    if (!IsValidPhysicsBody(body, error)) return std::nullopt;
    PhysicsBody stored = body;
    if (stored.plane2d) {
        stored.plane_z = stored.position.z;
        stored.rigid.velocity.z = 0.0f;
        stored.rotation.x = 0.0f;
        stored.rotation.y = 0.0f;
    }
    bodies_.push_back(stored);
    return bodies_.size() - 1;
}

bool PhysicsWorld::SetVelocity(std::size_t index, Vec3 velocity) noexcept {
    if (index >= bodies_.size() || bodies_[index].rigid.is_static) return false;
    if (!Finite(velocity) || Length(velocity) > kMaxSpeed) return false;
    if (bodies_[index].plane2d) velocity.z = 0.0f;
    bodies_[index].rigid.velocity = velocity;
    return true;
}

bool PhysicsWorld::Teleport(std::size_t index, Vec3 position) noexcept {
    if (index >= bodies_.size() || bodies_[index].rigid.is_static) return false;
    if (!Finite(position) || Length(position) > kMaxPosition) return false;
    if (bodies_[index].plane2d) position.z = bodies_[index].plane_z;
    bodies_[index].position = position;
    return true;
}

bool PhysicsWorld::ApplyImpulse(std::size_t index, Vec3 impulse) noexcept {
    if (index >= bodies_.size() || bodies_[index].rigid.is_static) return false;
    if (!Finite(impulse) || Length(impulse) > kMaxMass * kMaxSpeed) return false;
    PhysicsBody& body = bodies_[index];
    body.rigid.velocity =
        Add(body.rigid.velocity, Scale(impulse, 1.0f / body.rigid.mass));
    if (body.plane2d) body.rigid.velocity.z = 0.0f;
    CapSpeed(body.rigid.velocity);
    return true;
}

bool PhysicsWorld::Step(float dt) noexcept {
    if (!std::isfinite(dt) || dt <= 0.0f || dt > kMaxStepSeconds) return false;
    // Substep so no dynamic body moves more than half its smallest
    // collider feature per substep; that is what stops fast bodies
    // tunneling through thin floors between frames.
    int substeps = static_cast<int>(std::ceil(dt * 240.0f));
    for (const PhysicsBody& body : bodies_) {
        if (body.rigid.is_static) continue;
        const float speed = Length(body.rigid.velocity) + Length(gravity_) * dt;
        const float allowed = 0.5f * MinFeature(body);
        if (allowed > 0.0f && speed > 0.0f) {
            substeps = std::max(substeps,
                                static_cast<int>(std::ceil(speed * dt / allowed)));
        }
    }
    substeps = std::clamp(substeps, 1, 512);
    const float sub_dt = dt / static_cast<float>(substeps);
    for (int i = 0; i < substeps; ++i) Substep(sub_dt);
    return true;
}

void PhysicsWorld::Substep(float dt) noexcept {
    for (PhysicsBody& body : bodies_) {
        if (body.rigid.is_static) continue;
        if (body.rigid.use_gravity) {
            body.rigid.velocity = Add(body.rigid.velocity, Scale(gravity_, dt));
        }
        CapSpeed(body.rigid.velocity);
        body.position = Add(body.position, Scale(body.rigid.velocity, dt));
        if (!Finite(body.position)) { // never let inf/NaN persist
            body.position = {};
            body.rigid.velocity = {};
        }
    }
    for (PhysicsBody& body : bodies_) {
        if (!body.plane2d) continue;
        body.position.z = body.plane_z;
        body.rigid.velocity.z = 0.0f;
        body.rotation.x = 0.0f;
        body.rotation.y = 0.0f;
    }
    std::vector<Basis> bases;
    bases.reserve(bodies_.size());
    for (const PhysicsBody& body : bodies_) bases.push_back(BasisFromRotation(body.rotation));
    for (int iteration = 0; iteration < 2; ++iteration) {
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            for (std::size_t j = i + 1; j < bodies_.size(); ++j) {
                if (bodies_[i].rigid.is_static && bodies_[j].rigid.is_static) continue;
                Contact contact;
                if (FindContact(bodies_[i], bases[i], bodies_[j], bases[j], contact)) {
                    SolveContact(bodies_[i], bodies_[j], contact);
                }
            }
        }
    }
    for (PhysicsBody& body : bodies_) {
        if (body.plane2d) {
            // Contact push-out must not leave the authored 2D plane.
            body.position.z = body.plane_z;
            body.rigid.velocity.z = 0.0f;
            body.rotation.x = 0.0f;
            body.rotation.y = 0.0f;
        }
        if (!body.rigid.is_static) {
            if (!Finite(body.position)) {
                body.position = {};
                body.rigid.velocity = {};
            }
            CapSpeed(body.rigid.velocity);
        }
    }
}

namespace {

// World origin of a document object following the parent chain.
// Parent rotation is not applied to the position chain in this slice, so
// this is a plain sum of local positions; cycles and dangling parents stop
// at the root found. The object's own rotation orients its collider.
Vec3 DocumentWorldPosition(const SceneDocument& document, std::size_t index,
                           const std::unordered_map<std::uint64_t, std::size_t>& by_id) {
    Vec3 world{};
    std::size_t current = index;
    for (int depth = 0; depth < 64; ++depth) {
        const SceneDocumentObject& object = document.objects[current];
        world = Add(world, object.position);
        if (!object.has_parent) break;
        const auto it = by_id.find(object.parent);
        if (it == by_id.end() || it->second == current) break;
        current = it->second;
    }
    return world;
}

} // namespace

bool BuildPhysicsWorldFromDocument(const SceneDocument& document, PhysicsWorld& world,
                                   std::string& error) {
    std::unordered_map<std::uint64_t, std::size_t> by_id;
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        if (document.objects[i].has_id) by_id[document.objects[i].id] = i;
    }
    PhysicsWorld built;
    built.SetGravity(world.Gravity());
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        const SceneDocumentObject& object = document.objects[i];
        if (!object.has_physics) continue;
        const SceneDocumentPhysics& p = object.physics;
        PhysicsBody body;
        body.object_id = object.has_id ? object.id : 0;
        body.document_index = i;
        body.position = DocumentWorldPosition(document, i, by_id);
        body.rotation = object.rotation_radians;
        body.rigid.is_static = p.is_static;
        body.rigid.mass = p.mass;
        body.rigid.restitution = p.restitution;
        body.rigid.friction = p.friction;
        body.rigid.velocity = p.velocity;
        body.rigid.use_gravity = p.use_gravity;
        body.collider.shape =
            p.shape == "sphere" ? ColliderShape::Sphere : ColliderShape::Box;
        const Vec3 s = object.scale;
        body.collider.half_extents = {p.half_extents.x * std::fabs(s.x),
                                      p.half_extents.y * std::fabs(s.y),
                                      p.half_extents.z * std::fabs(s.z)};
        body.collider.radius =
            p.radius * std::max(std::fabs(s.x), std::max(std::fabs(s.y), std::fabs(s.z)));
        body.collider.offset = p.offset;
        // 2D physics: a sprite with physics (or an explicit plane2d flag)
        // stays on its authored plane; the collider box follows the
        // sprite size so authors do not size it twice.
        body.plane2d = p.plane2d || object.has_sprite;
        if (body.plane2d) {
            body.plane_z = body.position.z;
            body.rigid.velocity.z = 0.0f;
            body.rotation.x = 0.0f;
            body.rotation.y = 0.0f;
            if (object.has_sprite && body.collider.shape == ColliderShape::Box) {
                body.collider.half_extents = {
                    object.sprite.width * std::fabs(s.x) * 0.5f,
                    object.sprite.height * std::fabs(s.y) * 0.5f,
                    std::max(body.collider.half_extents.z, 0.05f)};
            }
        }
        std::string body_error;
        if (!IsValidPhysicsBody(body, body_error)) {
            error = "invalid physics on object " + object.name + ": " + body_error;
            return false;
        }
        built.AddBody(body);
    }
    world = std::move(built);
    error.clear();
    return true;
}

void SyncPhysicsWorldToDocument(const PhysicsWorld& world, SceneDocument& document) {
    std::unordered_map<std::uint64_t, std::size_t> by_id;
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        if (document.objects[i].has_id) by_id[document.objects[i].id] = i;
    }
    for (const PhysicsBody& body : world.Bodies()) {
        if (body.document_index >= document.objects.size()) continue;
        SceneDocumentObject& object = document.objects[body.document_index];
        Vec3 local = body.position;
        if (object.has_parent) {
            const auto it = by_id.find(object.parent);
            if (it != by_id.end()) {
                local = Sub(local, DocumentWorldPosition(document, it->second, by_id));
            }
        }
        object.position = local;
        if (object.has_physics) object.physics.velocity = body.rigid.velocity;
    }
}

} // namespace roe
