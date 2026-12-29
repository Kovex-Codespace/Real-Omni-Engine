#pragma once

#include <array>
#include <string>

namespace roe {

// Material attached to a scene entity (optional ECS component).
// base_color is linear/normalized RGBA in [0, 1].
// roughness is in [0, 1] (default 1.0, matching glTF 2.0 / asset importer).
// base_color_texture is an optional portable reference inside the project's
// Assets/ folder (for example "Assets/checker.ppm", "Assets/brick.bmp" or
// "Assets/photo.jpg").
struct Material {
    std::array<float, 4> base_color{1.0f, 1.0f, 1.0f, 1.0f};
    std::string base_color_texture;
    float roughness = 1.0f;

    bool HasTexture() const noexcept { return !base_color_texture.empty(); }
};

enum class TextureRefStatus {
    Valid,
    Empty,
    OutsideProject,
    UnsupportedFormat,
    MissingFile,
    InvalidProjectRoot,
};

struct TextureRefCheck {
    TextureRefStatus status = TextureRefStatus::Empty;
    std::string resolved_path;
    std::string error;

    bool Ok() const noexcept { return status == TextureRefStatus::Valid; }
};

bool IsValidMaterialColor(const std::array<float, 4>& color) noexcept;
bool IsValidMaterialRoughness(float roughness) noexcept;
bool IsSupportedTextureExtension(const std::string& path) noexcept;
bool IsPortableTextureReference(const std::string& reference, std::string& error_out);

// Resolves a portable texture reference against <project_root>/Assets/.
// Rejects absolute paths, ".." traversal, symlinks that escape Assets/ or the
// project root, unsupported image extensions, and missing/non-regular files.
TextureRefCheck ResolveTextureAssetPath(const std::string& project_root,
                                        const std::string& reference);

} // namespace roe
