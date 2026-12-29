#pragma once

// Physics core (spec v0.6): rigid bodies with box/sphere colliders,
// gravity, push-out, restitution and minimal friction. Written in-house
// with no external dependency; bodies are plain data in one vector and
// pair checks are O(n^2) for now (a broadphase is a later slice, once
// body counts justify it). Box colliders are oriented boxes (OBB):
// rotation orients the collider, but rotation is fixed (angular motion
// and torque are not simulated yet). Collisions cover rotated box/box,
// rotated box/sphere and rotated box/axis-aligned box through the same
// path. This module only simulates and converts to/from the scene
// document.

#include "roe_scene.h"
#include "roe_scene_document.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace roe {

enum class ColliderShape { Box, Sphere };

struct RigidBody {
    bool is_static = false; // floors/walls: never moves, infinite mass
    float mass = 1.0f;
    float restitution = 0.0f; // bounciness, [0, 1]
    float friction = 0.5f;    // [0, 4]
    Vec3 velocity{};
    bool use_gravity = true;
};

struct Collider {
    ColliderShape shape = ColliderShape::Box;
    Vec3 half_extents{0.5f, 0.5f, 0.5f}; // box only
    float radius = 0.5f;                  // sphere only
    Vec3 offset{};                        // collider center vs body origin
};

struct PhysicsBody {
    std::uint64_t object_id = 0;   // scene document id, 0 when none
    std::size_t document_index = static_cast<std::size_t>(-1);
    Vec3 position{};               // world-space body origin
    Vec3 rotation{};               // Euler orientation in radians (fixed)
    // 2D plane constraint (v0.7): Z position/velocity stay fixed at the
    // authored plane, rotation is Z only. Sprite physics opts in
    // automatically in BuildPhysicsWorldFromDocument.
    bool plane2d = false;
    float plane_z = 0.0f;
    RigidBody rigid{};
    Collider collider{};
};

// Input ranges. Values outside them are rejected instead of simulated:
// a tiny mass with a huge force used to produce infinite velocity that
// never recovered (2026-12-28 inspection).
inline constexpr float kMinMass = 0.001f;
inline constexpr float kMaxMass = 1.0e6f;
inline constexpr float kMaxSpeed = 1000.0f;
inline constexpr float kMaxColliderSize = 1000.0f;
inline constexpr float kMaxPosition = 1.0e6f;
inline constexpr float kMaxRotation = 1.0e4f; // radians; larger angles are rejected
inline constexpr float kMaxStepSeconds = 0.25f;

bool IsValidPhysicsBody(const PhysicsBody& body, std::string& error);

class PhysicsWorld {
public:
    Vec3 Gravity() const noexcept { return gravity_; }
    bool SetGravity(Vec3 gravity) noexcept;

    // Returns the body index, or nullopt when the body is invalid.
    std::optional<std::size_t> AddBody(const PhysicsBody& body);
    const std::vector<PhysicsBody>& Bodies() const noexcept { return bodies_; }
    std::size_t BodyCount() const noexcept { return bodies_.size(); }
    void Clear() noexcept { bodies_.clear(); }

    bool SetVelocity(std::size_t index, Vec3 velocity) noexcept;
    // Moves a dynamic body to a world position (script move/push in
    // Play). Rejected for static bodies and non-finite/huge positions.
    bool Teleport(std::size_t index, Vec3 position) noexcept;
    // Impulse is mass * velocity change. Rejected when non-finite, huge,
    // or aimed at a static body; the resulting speed is capped.
    bool ApplyImpulse(std::size_t index, Vec3 impulse) noexcept;

    // Advances the simulation. dt must be finite and in (0, 0.25].
    // Internally substepped so fast bodies do not tunnel through thin
    // colliders at normal frame rates.
    bool Step(float dt) noexcept;

private:
    void Substep(float dt) noexcept;
    Vec3 gravity_{0.0f, -9.81f, 0.0f};
    std::vector<PhysicsBody> bodies_;
};

// Builds a world from the document objects that carry physics data.
// World positions follow the parent chain (parent rotation is not applied
// to the position chain in this slice); the object's own rotation orients
// its collider, and object scale sizes the collider.
bool BuildPhysicsWorldFromDocument(const SceneDocument& document, PhysicsWorld& world,
                                   std::string& error);
// Writes simulated origins back into the document as parent-local
// positions. Dynamic children of moving parents are approximate in this
// slice; root objects (the normal case) are exact.
void SyncPhysicsWorldToDocument(const PhysicsWorld& world, SceneDocument& document);

} // namespace roe
