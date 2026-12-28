#pragma once

#include <stdbool.h>
#include <stdint.h>

/* roe_core is a shared library: on Windows its C ABI must be explicitly
   exported from the DLL and imported by consumers, or nothing is visible
   outside it (MSVC exports nothing by default). Other platforms export
   by default and need no decoration. */
#if defined(_WIN32)
#  if defined(ROE_CORE_BUILDING)
#    define ROE_API __declspec(dllexport)
#  else
#    define ROE_API __declspec(dllimport)
#  endif
#else
#  define ROE_API
#endif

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
ROE_API void Roe_Initialize(void);
ROE_API void Roe_Shutdown(void);
// Resets all platform-provided input states. Called automatically on initialize/shutdown.
ROE_API void roe_reset_key_states(void);
ROE_API const char* Roe_GetEngineVersion(void);

// Actor management. Actor IDs are stable for the lifetime of the current world.
ROE_API uint32_t Roe_CreateActor(const char* name, float x, float y, float z);
ROE_API void Roe_SetActorPosition(uint32_t id, float x, float y, float z);
ROE_API void Roe_GetActorPosition(uint32_t id, float* x, float* y, float* z);
ROE_API uint32_t Roe_GetActorCount(void);

// Basic rigid-body simulation.
ROE_API void Roe_EnablePhysics(uint32_t id, float mass, float bounciness);
ROE_API void Roe_ApplyForce(uint32_t id, float fx, float fy, float fz);
ROE_API void Roe_Tick(float deltaTime);

// Compatibility ECS entry points.
ROE_API void Roe_ECS_SpawnEntities(uint32_t count);
ROE_API void Roe_ECS_UpdateSystems(float delta_time);
ROE_API uint32_t Roe_ECS_GetEntityCount(void);

// Platform input state. Platform backends update key state; scripts query it.
ROE_API bool roe_is_key_down(RoeKey key);
ROE_API void roe_set_key_state(RoeKey key, bool is_pressed);

#ifdef __cplusplus
}
#endif
