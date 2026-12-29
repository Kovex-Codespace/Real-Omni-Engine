#pragma once

#include "roe_scene.h"
#include "roe_sprite.h"

#include <cstddef>
#include <string>
#include <vector>

namespace roe {

// 2D sprite flipbook animation component (v0.7 animation foundation,
// optional ECS component drawn by the existing sprite renderer path).
// frames is the ordered list of portable image references inside the
// project Assets/ folder (same rules and PNG/JPEG/BMP/PPM loader as
// Sprite2D); the sprite draws frames[current_frame] instead of its base
// texture. fps is the number of frames shown per second, loop repeats the
// sequence forever, and playing=false holds the current frame until
// PlaySpriteAnimation resumes it. current_frame and elapsed_seconds are
// runtime playback state: they are not stored in scene documents and start
// at frame 0 on load.
struct SpriteAnimation {
    std::vector<std::string> frames;
    float fps = 12.0f;
    bool loop = true;
    bool playing = true;
    std::size_t current_frame = 0;
    double elapsed_seconds = 0.0;
};

// Limits follow the existing sprite caps: frame count <= 1000 (same scale
// as the size/order caps), fps in (0, 1000], a single advance step in
// [0, 1000] seconds, and the in-progress elapsed time in [0, 1000] seconds
// (it is normally a sub-frame remainder; the cap keeps a hand-set huge
// value from making an advance step unbounded). Values outside these
// ranges are rejected with an error.
inline constexpr std::size_t kMaxSpriteAnimationFrames = 1000;
inline constexpr float kMaxSpriteAnimationFps = 1000.0f;
inline constexpr float kMaxSpriteAnimationDeltaSeconds = 1000.0f;
inline constexpr double kMaxSpriteAnimationElapsedSeconds = 1000.0;

// Validates the frame list (at least 1 frame, at most the cap, each frame a
// portable sprite texture reference), fps, current frame index and elapsed
// time. Returns false and a clear message on the first invalid value.
bool IsValidSpriteAnimation(const SpriteAnimation& animation, std::string& error);

// Validates a playback step: finite, non-negative and within the cap.
bool IsValidSpriteAnimationDelta(float delta_seconds, std::string& error);

// Returns the texture reference of the current frame, or nullptr when
// current_frame is out of range.
const std::string* CurrentSpriteAnimationFrame(const SpriteAnimation& animation) noexcept;

// Advances playback by delta_seconds. With loop=true the frame index wraps;
// with loop=false the animation holds the last frame and stops (playing is
// set to false). A paused animation (playing=false) does not change.
// Returns false and changes nothing on invalid animation data or delta.
bool AdvanceSpriteAnimation(SpriteAnimation& animation, float delta_seconds,
                            std::string* error = nullptr);

// Advances every entity that has a SpriteAnimation component. All animations
// are validated first, so a broken component leaves every animation as it
// was. Returns false with a clear error naming the object.
bool AdvanceSceneSpriteAnimations(Scene& scene, float delta_seconds,
                                  std::string* error = nullptr);

// Resumes playback. A non-looping animation that already finished (stopped
// on its last frame) restarts from frame 0; otherwise the current frame and
// elapsed time are kept.
void PlaySpriteAnimation(SpriteAnimation& animation) noexcept;
// Stops playback on the current frame (resume with PlaySpriteAnimation).
void PauseSpriteAnimation(SpriteAnimation& animation) noexcept;
// Moves playback back to frame 0 and clears the frame timer (keeps playing).
void ResetSpriteAnimation(SpriteAnimation& animation) noexcept;
// Jumps to a frame and clears the frame timer. Rejects an out-of-range index.
bool SetSpriteAnimationFrame(SpriteAnimation& animation, std::size_t frame,
                             std::string* error = nullptr);

} // namespace roe
