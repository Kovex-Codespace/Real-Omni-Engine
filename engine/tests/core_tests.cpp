#include "roe_api.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::abort();
    }
}

bool near(float lhs, float rhs, float epsilon = 0.001f) {
    return std::fabs(lhs - rhs) <= epsilon;
}

void test_lifecycle_and_actor_api() {
    Roe_Initialize();
    require(Roe_GetActorCount() == 0, "world starts empty");
    require(Roe_ECS_GetEntityCount() == 0, "ECS count starts empty");
    require(Roe_GetEngineVersion() != nullptr, "engine version is available");
    require(std::string(Roe_GetEngineVersion()) == "0.1.0-dev", "engine version matches the v0.1 development build");

    const uint32_t actor = Roe_CreateActor("Player", 1.0f, 2.0f, 3.0f);
    require(actor == 1, "first actor receives ID 1");
    require(Roe_GetActorCount() == 1, "actor count increments");

    float x = -1.0f;
    float y = -1.0f;
    float z = -1.0f;
    Roe_GetActorPosition(actor, &x, &y, &z);
    require(near(x, 1.0f) && near(y, 2.0f) && near(z, 3.0f),
            "actor position can be read");

    Roe_SetActorPosition(actor, 4.0f, 5.0f, 6.0f);
    Roe_GetActorPosition(actor, &x, &y, &z);
    require(near(x, 4.0f) && near(y, 5.0f) && near(z, 6.0f),
            "actor position can be changed");

    Roe_GetActorPosition(999, &x, &y, &z);
    require(near(x, 0.0f) && near(y, 0.0f) && near(z, 0.0f),
            "invalid actor reads return zeroes");

    Roe_GetActorPosition(actor, nullptr, &y, nullptr);
    require(near(y, 5.0f), "nullable position outputs are accepted");

    Roe_SetActorPosition(actor, std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f);
    Roe_GetActorPosition(actor, &x, &y, &z);
    require(near(x, 4.0f), "non-finite positions are ignored");

    require(Roe_CreateActor("Invalid", std::numeric_limits<float>::infinity(),
                            0.0f, 0.0f) == 0,
            "non-finite actor creation is rejected");

    Roe_Shutdown();
    require(Roe_GetActorCount() == 0, "shutdown clears the world");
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
    require(near(y, 10.0f), "NaN delta time is ignored");

    Roe_Tick(-0.1f);
    Roe_GetActorPosition(actor, &x, &y, &z);
    require(near(y, 10.0f), "negative delta time is ignored");

    Roe_Tick(0.1f);
    Roe_GetActorPosition(actor, &x, &y, &z);
    require(y < 10.0f && y > 9.0f, "gravity updates enabled bodies");

    Roe_ApplyForce(actor, 10.0f, 0.0f, 0.0f);
    Roe_Tick(0.1f);
    Roe_GetActorPosition(actor, &x, &y, &z);
    require(x > 0.0f, "applied force changes actor motion");
    Roe_Shutdown();
}

void test_ecs_compatibility_and_input() {
    Roe_Initialize();
    Roe_ECS_SpawnEntities(3);
    require(Roe_ECS_GetEntityCount() == 3, "ECS spawn creates requested actors");
    Roe_ECS_UpdateSystems(1.0f);
    require(Roe_GetActorCount() == 3, "ECS update preserves actor collection");

    require(!roe_is_key_down(ROE_KEY_W), "keys start released");
    roe_set_key_state(ROE_KEY_W, true);
    require(roe_is_key_down(ROE_KEY_W), "key press state is readable");
    roe_set_key_state(ROE_KEY_W, false);
    require(!roe_is_key_down(ROE_KEY_W), "key release state is readable");
    require(!roe_is_key_down(static_cast<RoeKey>(100)), "invalid key query is safe");
    roe_set_key_state(static_cast<RoeKey>(100), true);

    Roe_Shutdown();
    require(!roe_is_key_down(ROE_KEY_W), "shutdown resets all key states");
    roe_set_key_state(ROE_KEY_A, true);
    Roe_Initialize();
    require(!roe_is_key_down(ROE_KEY_A), "initialize resets all key states");
    Roe_Shutdown();
}

} // namespace

int main() {
    test_lifecycle_and_actor_api();
    test_physics_and_invalid_delta();
    test_ecs_compatibility_and_input();
    std::cout << "All ROE core tests passed.\n";
    return 0;
}
