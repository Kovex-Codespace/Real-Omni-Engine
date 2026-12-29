#include "roe_audio_c_api.h"

#include "roe_audio.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>

namespace {
std::string g_project_root;
std::unique_ptr<roe::AudioEngine> g_audio;
}

extern "C" {

int RoeAudio_Initialize(const char* project_root) {
    try {
        RoeAudio_Shutdown();
        g_project_root = project_root ? project_root : "";
        g_audio = std::make_unique<roe::AudioEngine>(true);
        return 1;
    } catch (...) {
        g_audio.reset();
        return 0;
    }
}

void RoeAudio_Shutdown(void) {
    g_audio.reset();
    g_project_root.clear();
}

int RoeAudio_LoadSound(const char* reference, uint32_t* out_sound,
                       char* error, uint32_t error_capacity) {
    if (out_sound) *out_sound = 0;
    auto write_error = [&](const std::string& message) {
        if (!error || error_capacity == 0) return;
        const std::size_t length = std::min<std::size_t>(
            message.size(), static_cast<std::size_t>(error_capacity - 1));
        std::memcpy(error, message.data(), length);
        error[length] = '\0';
    };
    if (!g_audio || !out_sound) {
        write_error("audio is not initialized or the sound output is null");
        return 0;
    }
    if (!reference) {
        write_error("audio reference is empty");
        return 0;
    }
    roe::SoundId id = 0;
    std::string message;
    if (!g_audio->LoadSound(g_project_root, reference, id, message)) {
        write_error(message);
        return 0;
    }
    *out_sound = id;
    return 1;
}

uint32_t RoeAudio_Play(uint32_t sound, float volume) {
    if (!g_audio) return 0;
    return g_audio->Play(sound, volume);
}

int RoeAudio_Stop(uint32_t voice) {
    if (!g_audio) return 0;
    return g_audio->Stop(voice) ? 1 : 0;
}

void RoeAudio_StopAll(void) {
    if (g_audio) g_audio->StopAll();
}

int RoeAudio_SetMasterVolume(float volume) {
    if (!g_audio) return 0;
    return g_audio->SetMasterVolume(volume) ? 1 : 0;
}

int RoeAudio_HasAudioDevice(void) {
    if (!g_audio) return 0;
    return g_audio->HasAudioDevice() ? 1 : 0;
}

const char* RoeAudio_BackendName(void) {
    if (!g_audio) return "uninitialized";
    // Backend name is fixed for the engine's lifetime except when a device
    // is lost; keep a small static copy so the returned pointer stays valid.
    static thread_local std::string name;
    name = g_audio->BackendName();
    return name.c_str();
}

} // extern "C"
