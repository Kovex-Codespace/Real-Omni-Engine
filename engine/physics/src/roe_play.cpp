#include "roe_play.h"

#include <algorithm>
#include <cmath>

namespace roe {
namespace {
constexpr float kMoveSpeed = 6.0f;
constexpr float kMoveAccel = 40.0f;
constexpr float kJumpSpeed = 5.5f;
constexpr float kJumpCooldown = 0.35f;
} // namespace

bool PlaySession::Start(const SceneDocument& document,
                        std::uint64_t input_target_id, std::string& error) {
    Stop();
    document_ = document;
    if (!BuildPhysicsWorldFromDocument(document_, world_, error)) {
        document_ = SceneDocument{};
        return false;
    }
    input_index_.reset();
    input_target_id_ = 0;
    const auto& bodies = world_.Bodies();
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        if (bodies[i].rigid.is_static) continue;
        if (input_target_id != 0 && bodies[i].object_id == input_target_id) {
            input_index_ = i;
            break;
        }
        if (!input_index_.has_value()) input_index_ = i;
    }
    if (input_index_.has_value())
        input_target_id_ = bodies[*input_index_].object_id;
    jump_cooldown_ = 0.0f;
    playing_ = true;
    return true;
}

bool PlaySession::Step(float dt, const PlayInput& input) noexcept {
    if (!playing_) return false;
    if (jump_cooldown_ > 0.0f) jump_cooldown_ -= dt;
    if (input_index_.has_value() && dt > 0.0f && std::isfinite(dt)) {
        const PhysicsBody& body = world_.Bodies()[*input_index_];
        Vec3 wish{};
        // 2D target: A/D + Space only; W/S must not move it in depth.
        if (!body.plane2d && input.forward) wish.z -= 1.0f;
        if (!body.plane2d && input.back) wish.z += 1.0f;
        if (input.left) wish.x -= 1.0f;
        if (input.right) wish.x += 1.0f;
        const float length = std::sqrt(wish.x * wish.x + wish.z * wish.z);
        if (length > 0.0f) {
            wish.x = wish.x / length * kMoveSpeed;
            wish.z = wish.z / length * kMoveSpeed;
            const float max_delta = kMoveAccel * dt;
            const float dvx = std::clamp(wish.x - body.rigid.velocity.x,
                                         -max_delta, max_delta);
            const float dvz = std::clamp(wish.z - body.rigid.velocity.z,
                                         -max_delta, max_delta);
            world_.ApplyImpulse(*input_index_,
                                {dvx * body.rigid.mass, 0.0f,
                                 dvz * body.rigid.mass});
        }
        if (input.jump && jump_cooldown_ <= 0.0f &&
            std::fabs(body.rigid.velocity.y) < 0.5f) {
            world_.ApplyImpulse(
                *input_index_,
                {0.0f, (kJumpSpeed - body.rigid.velocity.y) * body.rigid.mass,
                 0.0f});
            jump_cooldown_ = kJumpCooldown;
        }
    }
    if (!world_.Step(dt)) return false;
    SyncPhysicsWorldToDocument(world_, document_);
    return true;
}

void PlaySession::Stop() noexcept {
    playing_ = false;
    world_.Clear();
    document_ = SceneDocument{};
    input_index_.reset();
    input_target_id_ = 0;
    jump_cooldown_ = 0.0f;
}

std::vector<PlayBodyPosition> PlaySession::Positions() const {
    std::vector<PlayBodyPosition> out;
    for (const PhysicsBody& body : world_.Bodies()) {
        if (body.document_index >= document_.objects.size()) continue;
        out.push_back({body.object_id,
                       document_.objects[body.document_index].position});
    }
    return out;
}

} // namespace roe
