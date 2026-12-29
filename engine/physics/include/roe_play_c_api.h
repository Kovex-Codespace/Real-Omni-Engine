#pragma once
// C ABI over PlaySession for the Tauri editor shell, mirroring the scene
// bridge style: opaque handle, 1/0 results, caller-owned buffers.
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void* RoePlay_Create(void);
void RoePlay_Destroy(void* session);
int RoePlay_Start(void* session, const char* scene_json, uint64_t target_id,
                  char* error_out, uint32_t error_capacity);
// Play with a project folder: attached .omni scripts are transpiled,
// compiled and run; sounds resolve inside <project>/Assets/.
int RoePlay_StartProject(void* session, const char* scene_json,
                         uint64_t target_id, const char* project_root,
                         char* error_out, uint32_t error_capacity);
// Drains script log lines (newline-joined) into out; returns bytes
// needed including the NUL terminator.
uint32_t RoePlay_DrainScriptLogs(void* session, char* out, uint32_t capacity);
// Current script-written text of a named object; returns bytes needed.
uint32_t RoePlay_GetScriptText(void* session, const char* name, char* out,
                               uint32_t capacity);
int RoePlay_Step(void* session, float dt, uint32_t input_mask);
void RoePlay_Stop(void* session);
int RoePlay_IsPlaying(void* session);
uint32_t RoePlay_GetPositions(void* session, uint64_t* ids_out,
                              float* xyz_out, uint32_t capacity);
#ifdef __cplusplus
}
#endif
