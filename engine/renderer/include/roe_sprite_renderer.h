#pragma once

#include "roe_animation.h"
#include "roe_image.h"
#include "roe_renderer.h"
#include "roe_scene.h"
#include "roe_sprite.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace roe {

// 2D sprite renderer foundation (v0.7).
//
// Sprites reuse the existing image loader (PNG/JPEG/BMP/PPM) and the existing
// renderer entry point: sprite geometry is a textured unit quad and each
// sprite becomes a MeshDraw-like quad model matrix submitted through the
// existing indexed-mesh path. No new third-party library is used.

// Vertex layout matches the renderer's MeshVertex (x,y,z, r,g,b, u,v).
struct SpriteQuadVertex {
    float x, y, z;
    float r, g, b;
    float u, v;
};

// Unit quad centered on the origin in the XY plane, 1x1 world units.
// UV (0,0) is the top-left corner, matching the top-to-bottom image rows.
std::array<SpriteQuadVertex, 4> MakeSpriteQuadVertices() noexcept;
std::array<std::uint32_t, 6> MakeSpriteQuadIndices() noexcept;

// Model matrix (column-major, same convention as Mat4) for a 2D sprite:
// translate(position) * rotateZ(rotation_z_degrees) * scale(width, height, 1).
// Returns false with a clear error for non-finite or out-of-range values.
bool BuildSpriteModelMatrix(const Vec3& position, float width, float height,
                            float rotation_z_degrees, std::array<float, 16>& out,
                            std::string* error = nullptr);

// A collected 2D sprite ready to draw. model maps the unit quad onto the
// sprite (position, 2D rotation and scale from the entity transform, width
// and height from Sprite2D). sort_order is ascending: lower orders draw first
// (behind), higher orders draw last (in front).
struct SpriteDrawItem {
    EntityId entity{};
    std::string texture_reference;
    std::int32_t sort_order = 0;
    std::array<float, 16> model{};
    std::uint32_t source_index = 0;
};

// Collects every Sprite2D entity, validates its component and transform, and
// returns draws sorted back-to-front (ascending sort_order; equal orders keep
// scene order). Returns false and a clear error on invalid sprite data.
bool CollectSpriteDraws(const std::vector<Entity>& entities,
                        std::vector<SpriteDrawItem>& out,
                        std::string* error = nullptr);
bool CollectSpriteDraws(const Scene& scene, std::vector<SpriteDrawItem>& out,
                        std::string* error = nullptr);

// Loads a sprite texture through the existing image loader. The reference
// must resolve inside <project_root>/Assets/; absolute paths, ".." traversal,
// symlink escapes, unsupported formats, missing files and undecodable images
// are rejected with a clear error.
bool LoadSpriteImage(const std::string& project_root, const std::string& reference,
                     ImageData& out, std::string* error = nullptr);

} // namespace roe
