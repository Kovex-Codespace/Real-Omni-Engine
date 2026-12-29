#include "roe_play_c_api.h"

#include "roe_play.h"
#include "roe_scene_document.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace {
roe::PlaySession* Session(void* handle) {
    return static_cast<roe::PlaySession*>(handle);
}
void WriteError(char* out, std::uint32_t capacity, const std::string& text) {
    if (!out || capacity == 0) return;
    const std::size_t count = std::min<std::size_t>(text.size(), capacity - 1);
    std::memcpy(out, text.data(), count);
    out[count] = '\0';
}
} // namespace

extern "C" {
void* RoePlay_Create(void) { return new roe::PlaySession(); }
void RoePlay_Destroy(void* session) { delete Session(session); }
int RoePlay_Start(void* session, const char* scene_json, uint64_t target_id,
                  char* error_out, uint32_t error_capacity) {
    if (!session || !scene_json) {
        WriteError(error_out, error_capacity, "play session or scene missing");
        return 0;
    }
    const roe::SceneDocumentResult parsed = roe::ParseSceneDocument(scene_json);
    if (!parsed.success) {
        WriteError(error_out, error_capacity, parsed.error);
        return 0;
    }
    std::string error;
    if (!Session(session)->Start(parsed.document, target_id, error)) {
        WriteError(error_out, error_capacity, error);
        return 0;
    }
    return 1;
}
int RoePlay_StartProject(void* session, const char* scene_json,
                         uint64_t target_id, const char* project_root,
                         char* error_out, uint32_t error_capacity) {
    if (!session || !scene_json) {
        WriteError(error_out, error_capacity, "play session or scene missing");
        return 0;
    }
    const roe::SceneDocumentResult parsed = roe::ParseSceneDocument(scene_json);
    if (!parsed.success) {
        WriteError(error_out, error_capacity, parsed.error);
        return 0;
    }
    std::string error;
    if (!Session(session)->Start(parsed.document, target_id,
                                 project_root ? project_root : "", error)) {
        WriteError(error_out, error_capacity, error);
        return 0;
    }
    return 1;
}
uint32_t RoePlay_DrainScriptLogs(void* session, char* out, uint32_t capacity) {
    if (!session) return 0;
    std::string joined;
    for (const auto& line : Session(session)->DrainScriptLogs()) {
        if (!joined.empty()) joined += "\n";
        joined += line;
    }
    WriteError(out, capacity, joined);
    return static_cast<uint32_t>(joined.size() + 1);
}
uint32_t RoePlay_GetScriptText(void* session, const char* name, char* out,
                               uint32_t capacity) {
    if (!session || !name) return 0;
    const std::string text = Session(session)->ScriptTextOf(name);
    WriteError(out, capacity, text);
    return static_cast<uint32_t>(text.size() + 1);
}
int RoePlay_Step(void* session, float dt, uint32_t input_mask) {
    if (!session) return 0;
    return Session(session)->Step(dt, roe::PlayInput::FromMask(input_mask)) ? 1 : 0;
}
void RoePlay_Stop(void* session) {
    if (session) Session(session)->Stop();
}
int RoePlay_IsPlaying(void* session) {
    return session && Session(session)->IsPlaying() ? 1 : 0;
}
uint32_t RoePlay_GetPositions(void* session, uint64_t* ids_out,
                              float* xyz_out, uint32_t capacity) {
    if (!session) return 0;
    const auto positions = Session(session)->Positions();
    const std::uint32_t count = static_cast<std::uint32_t>(positions.size());
    if (ids_out && xyz_out) {
        const std::uint32_t writable = std::min(count, capacity);
        for (std::uint32_t i = 0; i < writable; ++i) {
            ids_out[i] = positions[i].object_id;
            xyz_out[i * 3 + 0] = positions[i].local_position.x;
            xyz_out[i * 3 + 1] = positions[i].local_position.y;
            xyz_out[i * 3 + 2] = positions[i].local_position.z;
        }
    }
    return count;
}
} // extern "C"
