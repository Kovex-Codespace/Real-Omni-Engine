#pragma once

#include "roe_scene.h"

#include <array>
#include <cstdint>
#include <string>

namespace roe {

// 2D sprite component (v0.7 2D foundation, optional ECS component).
// The entity Transform supplies position and the 2D rotation (rotation.z in
// degrees, same convention as Transform); width/height are the sprite size in
// world units (scaled by the entity scale), and sort_order decides draw order:
// ascending order draws back to front, so a higher sort_order is in front.
// texture is a portable reference inside the project Assets/ folder
// (for example "Assets/player.png"); PNG/JPEG/BMP/PPM are decoded by the
// existing image loader.
struct Sprite2D {
    std::string texture;
    float width = 1.0f;
    float height = 1.0f;
    std::int32_t sort_order = 0;

    bool HasTexture() const noexcept { return !texture.empty(); }
};

// Shared limits, following the existing physics/document caps: sizes are
// bounded (<= 1000), rotation is capped at 10000 radians like the physics
// colliders, positions and scales are bounded, and sort_order is a bounded
// whole number. Values outside these ranges are rejected with an error.
inline constexpr float kMaxSpriteSize = 1000.0f;
inline constexpr float kMaxSpriteScale = 1000.0f;
inline constexpr float kMaxSpritePosition = 1000000.0f;
inline constexpr float kMaxSpriteRotationRadians = 10000.0f;
inline constexpr float kMaxSpriteRotationDegrees = kMaxSpriteRotationRadians * 57.29577951308232f;
inline constexpr std::int32_t kMaxSpriteOrder = 1000000;

// Portable texture reference check for sprites: relative path, no absolute
// path or drive prefix, no control characters, no ".." segments, and a
// supported image extension (png/jpg/jpeg/bmp/ppm). Resolution against the
// project's Assets/ folder happens in ResolveTextureAssetPath (which also
// rejects symlink escapes) and in the renderer's sprite image loader.
bool IsPortableSpriteTextureReference(const std::string& reference, std::string& error_out);

// Validates sprite size, order and texture reference. Returns false and a
// clear message on the first invalid value.
bool IsValidSprite2D(const Sprite2D& sprite, std::string& error);

// Validates the entity Transform used by a sprite: finite values within the
// sprite position/rotation/scale caps.
bool IsValidSpriteTransform(const Transform& transform, std::string& error);

// Minimal 2D text component (v0.7): score / "WIN" style labels drawn through
// the same overlay path as sprites. size is the glyph height in world units;
// color is RGBA in [0, 1]. The built-in glyph table covers printable ASCII
// (letters, digits, symbols) only -- Japanese text is not supported yet and
// is rejected with a clear error instead of rendering as garbage.
struct Text2D {
    std::string text;
    float size = 1.0f;
    std::int32_t sort_order = 0;
    std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};
};
inline constexpr std::size_t kMaxTextLength = 256;
bool IsValidText2D(const Text2D& text, std::string& error);

} // namespace roe
