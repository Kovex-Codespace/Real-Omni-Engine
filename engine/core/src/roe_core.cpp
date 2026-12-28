#include "../include/roe_api.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#ifndef ROE_ENGINE_VERSION
#define ROE_ENGINE_VERSION "0.1.0-dev"
#endif

namespace {

struct PhysicsBody {
    bool enabled = false;
    float mass = 1.0f;
    float bounciness = 0.5f;
    float vx = 0.0f;
    float vy = 0.0f;
    float vz = 0.0f;
};

struct Actor {
    uint32_t id = 0;
    std::string name;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    PhysicsBody physics;
};

std::vector<Actor> g_actors;
constexpr float kGravity = -9.81f;
constexpr float kGroundRestSpeed = 0.5f;
// Same input ranges as the physics module: a tiny mass with a huge
// force used to produce infinite velocity that never recovered.
constexpr float kMinMass = 0.001f;
constexpr float kMaxMass = 1.0e6f;
constexpr float kMaxSpeed = 1000.0f;
constexpr float kMaxTickSeconds = 0.25f;

void cap_speed(PhysicsBody& body) {
    const float speed = std::sqrt(body.vx * body.vx + body.vy * body.vy +
                                  body.vz * body.vz);
    if (!std::isfinite(speed)) {
        body.vx = body.vy = body.vz = 0.0f;
    } else if (speed > kMaxSpeed) {
        const float scale = kMaxSpeed / speed;
        body.vx *= scale;
        body.vy *= scale;
        body.vz *= scale;
    }
}

bool is_finite(float value) {
    return std::isfinite(value);
}

Actor* find_actor(uint32_t id) {
    if (id == 0 || static_cast<std::size_t>(id) > g_actors.size()) {
        return nullptr;
    }
    Actor& actor = g_actors[static_cast<std::size_t>(id - 1)];
    return actor.id == id ? &actor : nullptr;
}

} // namespace

extern "C" {

void Roe_Initialize(void) {
    g_actors.clear();
    roe_reset_key_states();
}

void Roe_Shutdown(void) {
    g_actors.clear();
    roe_reset_key_states();
}

const char* Roe_GetEngineVersion(void) {
    return ROE_ENGINE_VERSION;
}

uint32_t Roe_CreateActor(const char* name, float x, float y, float z) {
    if (!is_finite(x) || !is_finite(y) || !is_finite(z) ||
        g_actors.size() >= static_cast<std::size_t>(std::numeric_limits<uint32_t>::max())) {
        return 0;
    }

    Actor actor;
    actor.id = static_cast<uint32_t>(g_actors.size() + 1);
    actor.name = (name != nullptr && name[0] != '\0') ? name : "Actor";
    actor.x = x;
    actor.y = y;
    actor.z = z;
    g_actors.push_back(std::move(actor));
    return g_actors.back().id;
}

void Roe_SetActorPosition(uint32_t id, float x, float y, float z) {
    Actor* actor = find_actor(id);
    if (actor == nullptr || !is_finite(x) || !is_finite(y) || !is_finite(z)) {
        return;
    }

    actor->x = x;
    actor->y = y;
    actor->z = z;
}

void Roe_GetActorPosition(uint32_t id, float* x, float* y, float* z) {
    const Actor* actor = find_actor(id);
    if (actor == nullptr) {
        if (x != nullptr) *x = 0.0f;
        if (y != nullptr) *y = 0.0f;
        if (z != nullptr) *z = 0.0f;
        return;
    }

    if (x != nullptr) *x = actor->x;
    if (y != nullptr) *y = actor->y;
    if (z != nullptr) *z = actor->z;
}

uint32_t Roe_GetActorCount(void) {
    return static_cast<uint32_t>(g_actors.size());
}

void Roe_EnablePhysics(uint32_t id, float mass, float bounciness) {
    Actor* actor = find_actor(id);
    if (actor == nullptr) {
        return;
    }

    actor->physics.enabled = true;
    actor->physics.mass =
        is_finite(mass) ? std::clamp(mass, kMinMass, kMaxMass) : 1.0f;
    actor->physics.bounciness =
        is_finite(bounciness) ? std::clamp(bounciness, 0.0f, 1.0f) : 0.5f;
}

void Roe_ApplyForce(uint32_t id, float fx, float fy, float fz) {
    Actor* actor = find_actor(id);
    if (actor == nullptr || !actor->physics.enabled ||
        !is_finite(fx) || !is_finite(fy) || !is_finite(fz)) {
        return;
    }

    PhysicsBody& body = actor->physics;
    body.vx += fx / body.mass;
    body.vy += fy / body.mass;
    body.vz += fz / body.mass;
    cap_speed(body);
}

void Roe_Tick(float deltaTime) {
    if (!is_finite(deltaTime) || deltaTime <= 0.0f) {
        return;
    }
    deltaTime = std::min(deltaTime, kMaxTickSeconds);

    for (Actor& actor : g_actors) {
        PhysicsBody& body = actor.physics;
        if (!body.enabled) {
            continue;
        }

        body.vy += kGravity * deltaTime;
        cap_speed(body);
        actor.x += body.vx * deltaTime;
        actor.y += body.vy * deltaTime;
        actor.z += body.vz * deltaTime;

        // The initial core uses a simple y=0 ground plane.
        if (actor.y < 0.0f) {
            actor.y = 0.0f;
            if (body.vy < -kGroundRestSpeed) {
                body.vy = -body.vy * body.bounciness;
            } else {
                body.vy = 0.0f;
            }
        }
    }
}

void Roe_ECS_SpawnEntities(uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        if (Roe_CreateActor("Entity", 0.0f, 0.0f, 0.0f) == 0) {
            break;
        }
    }
}

void Roe_ECS_UpdateSystems(float delta_time) {
    Roe_Tick(delta_time);
}

uint32_t Roe_ECS_GetEntityCount(void) {
    return Roe_GetActorCount();
}

} // extern "C"
