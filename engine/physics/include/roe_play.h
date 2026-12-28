#pragma once
// Play session (spec v0.6, slice 2): Play/Stop on top of the physics
// core. Starting builds a PhysicsWorld from a copy of the scene
// document; stepping advances it and writes positions back into that
// copy; stopping discards the copy, so the editor's document is never
// mutated by play. Input drives one target body (the editor's selected
// dynamic object when given, otherwise the first dynamic body).
#include "roe_physics.h"

#include <array>
#include <cstddef>
#include <cstdint>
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

struct PlayBodyPosition {
    std::uint64_t object_id = 0;
    Vec3 local_position{}; // parent-local, as stored in the document
};

class PlaySession {
public:
    bool Start(const SceneDocument& document, std::uint64_t input_target_id,
               std::string& error);
    bool Step(float dt, const PlayInput& input) noexcept;
    void Stop() noexcept;
    bool IsPlaying() const noexcept { return playing_; }
    std::size_t BodyCount() const noexcept { return world_.BodyCount(); }
    std::uint64_t InputTargetId() const noexcept { return input_target_id_; }
    const SceneDocument& Document() const noexcept { return document_; }
    std::vector<PlayBodyPosition> Positions() const;

private:
    SceneDocument document_{};
    PhysicsWorld world_{};
    bool playing_ = false;
    std::optional<std::size_t> input_index_;
    std::uint64_t input_target_id_ = 0;
    float jump_cooldown_ = 0.0f;
};

} // namespace roe
