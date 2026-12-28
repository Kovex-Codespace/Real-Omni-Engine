#include "roe_assets_c_api.h"
#include <cstring>

// Stub linked by the Tauri editor build when Assimp is not available at
// build time. Same symbols as roe_assets_c_api.cpp so the editor shell
// links either way; the editor checks RoeAssets_IsAvailable and keeps
// its plain-entity fallback when this stub is in place. The CMake
// roe_assets target only exists with Assimp, so it never uses this file.

extern "C" {

int RoeAssets_IsAvailable(void) { return 0; }

uint32_t RoeAssets_InstantiateModelFromSource(RoeSceneHandle,
    const char*, const char*, const char*, RoeSceneEntity*, RoeSceneEntity*,
    uint32_t, char* error, uint32_t error_capacity) {
    const char* message =
        "Native model import is unavailable: this editor build was made "
        "without Assimp.";
    if (error && error_capacity > 0) {
        const size_t length = std::strlen(message);
        const size_t count = length < error_capacity - 1
            ? length
            : static_cast<size_t>(error_capacity - 1);
        std::memcpy(error, message, count);
        error[count] = '\0';
    }
    return 0;
}

} // extern "C"
