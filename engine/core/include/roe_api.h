#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum RoeKey {
    ROE_KEY_W = 0,
    ROE_KEY_S = 1,
    ROE_KEY_A = 2,
    ROE_KEY_D = 3,
    ROE_KEY_SPACE = 4,
    ROE_KEY_SHIFT = 5,
    ROE_KEY_CTRL = 6,
    ROE_KEY_E = 7,
    ROE_KEY_Q = 8,
    ROE_KEY_ESCAPE = 9
} RoeKey;

// Engine lifecycle
void Roe_Initialize(void);
void Roe_Shutdown(void);
// Resets all platform-provided input states. Called automatically on initialize/shutdown.
void roe_reset_key_states(void);
const char* Roe_GetEngineVersion(void);

// Actor management. Actor IDs are stable for the lifetime of the current world.
uint32_t Roe_CreateActor(const char* name, float x, float y, float z);
void Roe_SetActorPosition(uint32_t id, float x, float y, float z);
void Roe_GetActorPosition(uint32_t id, float* x, float* y, float* z);
uint32_t Roe_GetActorCount(void);

// Basic rigid-body simulation.
void Roe_EnablePhysics(uint32_t id, float mass, float bounciness);
void Roe_ApplyForce(uint32_t id, float fx, float fy, float fz);
void Roe_Tick(float deltaTime);

// Compatibility ECS entry points.
void Roe_ECS_SpawnEntities(uint32_t count);
void Roe_ECS_UpdateSystems(float delta_time);
uint32_t Roe_ECS_GetEntityCount(void);

// Platform input state. Platform backends update key state; scripts query it.
bool roe_is_key_down(RoeKey key);
void roe_set_key_state(RoeKey key, bool is_pressed);

#ifdef __cplusplus
}
#endif
