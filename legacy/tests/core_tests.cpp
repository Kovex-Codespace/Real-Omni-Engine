#include "roe_api.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>

namespace {

bool near(float lhs, float rhs, float epsilon = 0.001f) {
    return std::fabs(lhs - rhs) <= epsilon;
}

void test_lifecycle_and_actor_api() {
    Roe_Initialize();
    assert(Roe_GetActorCount() == 0);
    assert(Roe_ECS_GetEntityCount() == 0);
    assert(Roe_GetEngineVersion() != nullptr);

    const uint32_t actor = Roe_CreateActor("Player", 1.0f, 2.0f, 3.0f);
    assert(actor == 1);
    assert(Roe_GetActorCount() == 1);

    float x = -1.0f;
    float y = -1.0f;
    float z = -1.0f;
    Roe_GetActorPosition(actor, &x, &y, &z);
    assert(near(x, 1.0f) && near(y, 2.0f) && near(z, 3.0f));

    Roe_SetActorPosition(actor, 4.0f, 5.0f, 6.0f);
    Roe_GetActorPosition(actor, &x, &y, &z);
    assert(near(x, 4.0f) && near(y, 5.0f) && near(z, 6.0f));

    Roe_GetActorPosition(999, &x, &y, &z);
    assert(near(x, 0.0f) && near(y, 0.0f) && near(z, 0.0f));
    Roe_GetActorPosition(actor, nullptr, &y, nullptr);
    assert(near(y, 5.0f));

    Roe_Shutdown();
    assert(Roe_GetActorCount() == 0);
}

void test_physics_and_invalid_delta() {
    Roe_Initialize();
    const uint32_t actor = Roe_CreateActor("Physics", 0.0f, 10.0f, 0.0f);
    Roe_EnablePhysics(actor, 1.0f, 0.0f);

    Roe_Tick(std::numeric_limits<float>::quiet_NaN());
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    Roe_GetActorPosition(actor, &x, &y, &z);
    assert(near(y, 10.0f));

    Roe_Tick(0.1f);
    Roe_GetActorPosition(actor, &x, &y, &z);
    assert(y < 10.0f && y > 9.0f);

    Roe_ApplyForce(actor, 10.0f, 0.0f, 0.0f);
    Roe_Tick(0.1f);
    Roe_GetActorPosition(actor, &x, &y, &z);
    assert(x > 0.0f);
    Roe_Shutdown();
}

void test_ecs_compatibility_and_input() {
    Roe_Initialize();
    Roe_ECS_SpawnEntities(3);
    assert(Roe_ECS_GetEntityCount() == 3);
    Roe_ECS_UpdateSystems(1.0f);
    assert(Roe_GetActorCount() == 3);

    assert(!roe_is_key_down(ROE_KEY_W));
    roe_set_key_state(ROE_KEY_W, true);
    assert(roe_is_key_down(ROE_KEY_W));
    roe_set_key_state(ROE_KEY_W, false);
    assert(!roe_is_key_down(ROE_KEY_W));

    Roe_Shutdown();
}

} // namespace

int main() {
    test_lifecycle_and_actor_api();
    test_physics_and_invalid_delta();
    test_ecs_compatibility_and_input();
    return 0;
}
