#pragma once
// Play session (spec v0.6, slice 2): Play/Stop on top of the physics
// core. Starting builds a PhysicsWorld from a copy of the scene
// document; stepping advances it and writes positions back into that
// copy; stopping discards the copy, so the editor's document is never
// mutated by play. Input drives one target body (the editor's selected
// dynamic object when given, otherwise the first dynamic body).
//
// v0.7 finishing slice: objects carrying a "script" field
// (Scripts/<name>.omni) are transpiled to C++ at Play start, compiled
// into a shared library with the system C++ compiler, loaded, and run
// each Step against the physics document. Script errors carry the
// original .omni line. `play sound "hit.wav"` resolves inside the
// project Assets/ folder through the audio foundation; no audio
// device means silent playback, not a crash. Stop destroys the
// scripts, stops all sound, and unloads the library. Dynamic script
// compilation currently needs a POSIX host (Linux/macOS) with a C++
// compiler and the engine scripting header reachable (ROE_OMNI_INCLUDE,
// or an engine/ tree above the project or working directory); other
// hosts get a clear Play-start error instead of a silent no-op.
#include "roe_audio.h"
#include "roe_omni.h"
#include "roe_physics.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace roe {

// Held-key state for one frame. Field order matches RoeKey in
// roe_api.h (W=0,S=1,A=2,D=3,Space=4,...) via FromKeyStates below, so
// platform backends can pass their RoeKey array straight through.
struct PlayInput {
    bool forward = false;  // W, -Z
    bool back = false;     // S, +Z
    bool left = false;     // A, -X
    bool right = false;    // D, +X
    bool jump = false;     // Space (held; re-jumps only after landing)
    static PlayInput FromKeyStates(const std::array<bool, 10>& keys) noexcept {
        PlayInput input;
        input.forward = keys[0];
        input.back = keys[1];
        input.left = keys[2];
        input.right = keys[3];
        input.jump = keys[4];
        return input;
    }
    // Bitmask form for bridges (Tauri): bit0 W,1 S,2 A,3 D,4 Space.
    static PlayInput FromMask(std::uint32_t mask) noexcept {
        PlayInput input;
        input.forward = (mask & 1u) != 0;
        input.back = (mask & 2u) != 0;
        input.left = (mask & 4u) != 0;
        input.right = (mask & 8u) != 0;
        input.jump = (mask & 16u) != 0;
        return input;
    }
};

// Register entry generated for a transpiled .omni script
// (RoeOmniRegister_<stem> in the generated C++): host is the
// omni::Host to attach to, owner is the scene object carrying it.
using PlayScriptRegisterFn = void (*)(void* host, const char* owner);
// Statically compiled-in script for a project-relative reference such
// as "Scripts/game.omni". Registered scripts win over dynamic
// compilation, so an exported player runs exactly the script it was
// built with. Register before PlaySession::Start.
void RegisterStaticPlayScript(const std::string& reference,
                              PlayScriptRegisterFn register_fn);

struct PlayBodyPosition {
    std::uint64_t object_id = 0;
    Vec3 local_position{}; // parent-local, as stored in the document
};

class PlaySession {
public:
    bool Start(const SceneDocument& document, std::uint64_t input_target_id,
               std::string& error);
    // project_root is the folder holding Scenes/, Scripts/ and Assets/.
    // Required when the scene attaches .omni scripts or plays sounds.
    bool Start(const SceneDocument& document, std::uint64_t input_target_id,
               const std::string& project_root, std::string& error);
    bool Step(float dt, const PlayInput& input) noexcept;
    // Paused: Step is a no-op (physics, scripts and time all freeze)
    // but still reports success, so callers keep their frame loop.
    void SetPaused(bool paused) noexcept { paused_ = paused; }
    bool IsPaused() const noexcept { return paused_; }
    void Stop() noexcept;
    bool IsPlaying() const noexcept { return playing_; }
    std::size_t BodyCount() const noexcept { return world_.BodyCount(); }
    std::uint64_t InputTargetId() const noexcept { return input_target_id_; }
    const SceneDocument& Document() const noexcept { return document_; }
    std::vector<PlayBodyPosition> Positions() const;
    bool HasScripts() const noexcept { return has_scripts_; }
    // Script log lines since the last drain (editor console).
    std::vector<std::string> DrainScriptLogs();
    // Last script runtime error ("Scripts/game.omni line 12: ..."), or
    // empty. Step keeps returning true after a script error so physics
    // play does not freeze; the script host stops updating.
    const std::string& ScriptError() const noexcept { return script_error_; }
    // Current text of a named object as scripts left it (ScoreText).
    std::string ScriptTextOf(const std::string& name) const;
    std::size_t ActiveSoundVoices() const;
    // Sounds actually started since Play began. A very short clip can
    // finish before ActiveSoundVoices is polled, so this is the stable
    // signal that `play sound` reached the audio foundation.
    std::size_t SoundPlayCount() const { return sound_play_count_; }

private:
    bool LoadScripts(const std::string& project_root, std::string& error);
    void SyncDocumentToHost();
    void SyncHostToDocumentAndPhysics();
    void ReleaseScripts() noexcept;

    SceneDocument document_{};
    omni::Host host_{};
    std::unique_ptr<AudioEngine> audio_;
    std::map<std::string, SoundId> sounds_;
    std::size_t sound_play_count_ = 0;
    std::string project_root_;
    std::string script_error_;
    std::string script_temp_dir_;
    std::vector<void*> script_libraries_;
    bool has_scripts_ = false;
    bool scripts_failed_ = false;
    PlayInput previous_input_{};
    PhysicsWorld world_{};
    bool playing_ = false;
    bool paused_ = false;
    std::optional<std::size_t> input_index_;
    std::uint64_t input_target_id_ = 0;
    float jump_cooldown_ = 0.0f;
};

} // namespace roe
