#include "roe_animation.h"

#include <cmath>
#include <string>

namespace roe {
namespace {

bool ValidateFrames(const std::vector<std::string>& frames, std::string& error) {
    if (frames.empty()) {
        error = "sprite animation must have at least 1 frame";
        return false;
    }
    if (frames.size() > kMaxSpriteAnimationFrames) {
        error = "sprite animation has too many frames (maximum 1000)";
        return false;
    }
    for (std::size_t i = 0; i < frames.size(); ++i) {
        std::string frame_error;
        if (!IsPortableSpriteTextureReference(frames[i], frame_error)) {
            error = "sprite animation frame " + std::to_string(i) + ": " + frame_error;
            return false;
        }
    }
    return true;
}

} // namespace

bool IsValidSpriteAnimation(const SpriteAnimation& animation, std::string& error) {
    if (!ValidateFrames(animation.frames, error)) return false;
    if (!std::isfinite(animation.fps) || animation.fps <= 0.0f ||
        animation.fps > kMaxSpriteAnimationFps) {
        error = "sprite animation fps must be finite and in (0, 1000]";
        return false;
    }
    if (animation.current_frame >= animation.frames.size()) {
        error = "sprite animation current frame is out of range";
        return false;
    }
    if (!std::isfinite(animation.elapsed_seconds) || animation.elapsed_seconds < 0.0 ||
        animation.elapsed_seconds > kMaxSpriteAnimationElapsedSeconds) {
        error = "sprite animation elapsed time must be finite and in [0, 1000]";
        return false;
    }
    error.clear();
    return true;
}

bool IsValidSpriteAnimationDelta(float delta_seconds, std::string& error) {
    if (!std::isfinite(delta_seconds) || delta_seconds < 0.0f ||
        delta_seconds > kMaxSpriteAnimationDeltaSeconds) {
        error = "sprite animation delta must be finite and in [0, 1000]";
        return false;
    }
    error.clear();
    return true;
}

const std::string* CurrentSpriteAnimationFrame(const SpriteAnimation& animation) noexcept {
    if (animation.current_frame >= animation.frames.size()) return nullptr;
    return &animation.frames[animation.current_frame];
}

bool AdvanceSpriteAnimation(SpriteAnimation& animation, float delta_seconds,
                            std::string* error) {
    std::string local_error;
    if (!IsValidSpriteAnimation(animation, local_error)) {
        if (error) *error = local_error;
        return false;
    }
    if (!IsValidSpriteAnimationDelta(delta_seconds, local_error)) {
        if (error) *error = local_error;
        return false;
    }
    if (!animation.playing || delta_seconds == 0.0f) {
        if (error) error->clear();
        return true;
    }
    const double frame_duration = 1.0 / static_cast<double>(animation.fps);
    const double total = animation.elapsed_seconds + static_cast<double>(delta_seconds);
    // Elapsed and delta are each capped at 1000 s and fps at 1000, so the
    // step count stays <= 2e6. Compute it by division and take the
    // remainder with fmod: no subtraction loop, so the cost never depends
    // on how large the (capped) values are.
    const double steps_value = std::floor(total / frame_duration);
    double remaining = std::fmod(total, frame_duration);
    if (!(remaining >= 0.0)) remaining = 0.0;
    if (remaining >= frame_duration) remaining = 0.0;

    const std::size_t frame_count = animation.frames.size();
    if (animation.loop) {
        const std::size_t advance = static_cast<std::size_t>(
            std::fmod(steps_value, static_cast<double>(frame_count)));
        animation.current_frame = (animation.current_frame + advance) % frame_count;
        animation.elapsed_seconds = remaining;
    } else {
        const std::size_t last = frame_count - 1;
        if (steps_value >= static_cast<double>(last - animation.current_frame)) {
            animation.current_frame = last;
            animation.playing = false;
            animation.elapsed_seconds = 0.0;
        } else {
            animation.current_frame += static_cast<std::size_t>(steps_value);
            animation.elapsed_seconds = remaining;
        }
    }
    if (error) error->clear();
    return true;
}

bool AdvanceSceneSpriteAnimations(Scene& scene, float delta_seconds,
                                  std::string* error) {
    std::string local_error;
    if (!IsValidSpriteAnimationDelta(delta_seconds, local_error)) {
        if (error) *error = local_error;
        return false;
    }
    std::vector<Entity> animated;
    for (Entity entity : scene.Entities()) {
        const SpriteAnimation* animation = entity.GetComponent<SpriteAnimation>();
        if (!animation) continue;
        if (!IsValidSpriteAnimation(*animation, local_error)) {
            if (error) {
                *error = local_error + " on object " +
                         std::string(entity.IsValid() ? entity.Name() : "(invalid entity)");
            }
            return false;
        }
        animated.push_back(entity);
    }
    for (Entity entity : animated) {
        AdvanceSpriteAnimation(*entity.GetComponent<SpriteAnimation>(), delta_seconds, nullptr);
    }
    if (error) error->clear();
    return true;
}

void PlaySpriteAnimation(SpriteAnimation& animation) noexcept {
    if (!animation.loop && !animation.frames.empty() &&
        animation.current_frame + 1 >= animation.frames.size()) {
        animation.current_frame = 0;
        animation.elapsed_seconds = 0.0;
    }
    animation.playing = true;
}

void PauseSpriteAnimation(SpriteAnimation& animation) noexcept {
    animation.playing = false;
}

void ResetSpriteAnimation(SpriteAnimation& animation) noexcept {
    animation.current_frame = 0;
    animation.elapsed_seconds = 0.0;
}

bool SetSpriteAnimationFrame(SpriteAnimation& animation, std::size_t frame,
                             std::string* error) {
    if (frame >= animation.frames.size()) {
        if (error) *error = "sprite animation frame index is out of range";
        return false;
    }
    animation.current_frame = frame;
    animation.elapsed_seconds = 0.0;
    if (error) error->clear();
    return true;
}

} // namespace roe
