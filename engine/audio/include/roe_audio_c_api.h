#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// C ABI for the audio foundation (v0.7). One process-wide engine: initialize
// with the project root, load .wav sounds from portable Assets/ references,
// then play/stop voices and set the master volume. When no audio device is
// available the calls still succeed and playback runs silently.
// Functions returning int use 1 for success and 0 for failure.

int RoeAudio_Initialize(const char* project_root);
void RoeAudio_Shutdown(void);
// Loads a sound; writes its id to *out_sound and returns 1 on success.
// On failure writes a NUL-terminated message to error (when non-null).
int RoeAudio_LoadSound(const char* reference, uint32_t* out_sound,
                       char* error, uint32_t error_capacity);
// Returns a voice id (non-zero) on success, 0 on failure.
uint32_t RoeAudio_Play(uint32_t sound, float volume);
int RoeAudio_Stop(uint32_t voice);
void RoeAudio_StopAll(void);
int RoeAudio_SetMasterVolume(float volume);
int RoeAudio_HasAudioDevice(void);
const char* RoeAudio_BackendName(void);

#ifdef __cplusplus
}
#endif
