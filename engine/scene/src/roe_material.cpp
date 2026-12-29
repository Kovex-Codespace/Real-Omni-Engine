#include "roe_material.h"
#include "roe_sprite.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <vector>

namespace roe {
namespace {

namespace fs = std::filesystem;

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::vector<std::string> SplitComponents(const std::string& path) {
    std::vector<std::string> parts;
    std::string current;
    for (char c : path) {
        if (c == '/' || c == '\\') {
            if (!current.empty()) {
                parts.push_back(current);
                current.clear();
            }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty()) parts.push_back(current);
    return parts;
}

bool HasDrivePrefix(const std::string& path) noexcept {
    return path.size() >= 2 && path[1] == ':' &&
           std::isalpha(static_cast<unsigned char>(path[0])) != 0;
}

bool IsPathWithin(const fs::path& base, const fs::path& target) {
    auto b = base.begin();
    auto t = target.begin();
    for (; b != base.end(); ++b, ++t) {
        if (t == target.end() || *b != *t) return false;
    }
    return true;
}

} // namespace

bool IsValidMaterialColor(const std::array<float, 4>& color) noexcept {
    for (float c : color) {
        if (!std::isfinite(c) || c < 0.0f || c > 1.0f) return false;
    }
    return true;
}

bool IsValidMaterialRoughness(float roughness) noexcept {
    return std::isfinite(roughness) && roughness >= 0.0f && roughness <= 1.0f;
}

bool IsSupportedTextureExtension(const std::string& path) noexcept {
    const auto dot = path.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= path.size()) return false;
    const std::string ext = Lower(path.substr(dot + 1));
    return ext == "png" || ext == "bmp" || ext == "ppm" || ext == "jpg" ||
           ext == "jpeg";
}

bool IsPortableTextureReference(const std::string& reference, std::string& error_out) {
    if (reference.empty()) {
        error_out = "texture reference is empty";
        return false;
    }
    for (unsigned char c : reference) {
        if (c == '\0' || c < 0x20) {
            error_out = "texture reference contains invalid control characters: " + reference;
            return false;
        }
    }
    if (reference.front() == '/' || reference.front() == '\\' || HasDrivePrefix(reference)) {
        error_out = "texture reference points outside the project (absolute path): " + reference;
        return false;
    }
    const auto parts = SplitComponents(reference);
    if (parts.empty()) {
        error_out = "texture reference is empty";
        return false;
    }
    for (const auto& part : parts) {
        if (part == "..") {
            error_out =
                "texture reference points outside the project (parent traversal): " + reference;
            return false;
        }
    }
    error_out.clear();
    return true;
}

TextureRefCheck ResolveTextureAssetPath(const std::string& project_root,
                                        const std::string& reference) {
    TextureRefCheck result;
    if (reference.empty()) {
        result.status = TextureRefStatus::Empty;
        result.error = "texture reference is empty";
        return result;
    }
    if (!IsPortableTextureReference(reference, result.error)) {
        result.status = TextureRefStatus::OutsideProject;
        return result;
    }
    if (!IsSupportedTextureExtension(reference)) {
        result.status = TextureRefStatus::UnsupportedFormat;
        result.error =
            "unsupported texture format (supported: .png, .jpg, .jpeg, .bmp, .ppm): " + reference;
        return result;
    }
    if (project_root.empty()) {
        result.status = TextureRefStatus::InvalidProjectRoot;
        result.error = "project directory is not specified for texture: " + reference;
        return result;
    }

    std::error_code ec;
    const fs::path root_path(project_root);
    if (!fs::is_directory(root_path, ec) || ec) {
        result.status = TextureRefStatus::InvalidProjectRoot;
        result.error = "project directory does not exist: " + project_root;
        return result;
    }

    const fs::path canonical_root = fs::canonical(root_path, ec);
    if (ec) {
        result.status = TextureRefStatus::InvalidProjectRoot;
        result.error = "cannot resolve project directory: " + project_root;
        return result;
    }
    const fs::path assets_dir = canonical_root / "Assets";

    const auto parts = SplitComponents(reference);
    fs::path candidate = canonical_root;
    if (parts.size() >= 2 && parts[0] == "Assets") {
        for (const auto& part : parts) candidate /= part;
    } else {
        candidate /= "Assets";
        for (const auto& part : parts) candidate /= part;
    }

    // Check symlink containment against Assets/ (and therefore the project root)
    // before reporting missing vs outside-project.
    const fs::path canonical_assets = fs::weakly_canonical(assets_dir, ec);
    if (ec) {
        result.status = TextureRefStatus::InvalidProjectRoot;
        result.error = "cannot resolve project Assets directory: " + assets_dir.string();
        return result;
    }
    // Assets itself may be a symlink: its resolved target must stay inside
    // the project, otherwise every reference under it escapes with it.
    if (!IsPathWithin(canonical_root, canonical_assets) ||
        canonical_assets == canonical_root) {
        result.status = TextureRefStatus::OutsideProject;
        result.error =
            "project Assets/ directory resolves outside the project: " + reference;
        return result;
    }
    const fs::path canonical_candidate = fs::weakly_canonical(candidate, ec);
    if (ec) {
        result.status = TextureRefStatus::OutsideProject;
        result.error = "texture reference cannot be resolved safely inside project: " + reference;
        return result;
    }
    if (!IsPathWithin(canonical_assets, canonical_candidate) ||
        canonical_candidate == canonical_assets) {
        result.status = TextureRefStatus::OutsideProject;
        result.error =
            "texture reference resolves outside project Assets/ directory: " + reference;
        return result;
    }
    if (!fs::is_regular_file(canonical_candidate, ec) || ec) {
        result.status = TextureRefStatus::MissingFile;
        result.error = "missing texture image: " + reference + " (looked for " +
                       candidate.string() + ")";
        return result;
    }

    result.status = TextureRefStatus::Valid;
    result.resolved_path = canonical_candidate.string();
    result.error.clear();
    return result;
}

bool IsPortableSpriteTextureReference(const std::string& reference, std::string& error_out) {
    if (reference.empty()) {
        error_out = "sprite texture reference is empty";
        return false;
    }
    std::string ref_error;
    if (!IsPortableTextureReference(reference, ref_error)) {
        // IsPortableTextureReference prefixes its message with "texture"; make
        // it clear the failure belongs to the sprite component.
        error_out = "sprite " + ref_error;
        return false;
    }
    if (!IsSupportedTextureExtension(reference)) {
        error_out = "sprite texture has unsupported format (supported: .png, .jpg, "
                    ".jpeg, .bmp, .ppm): " + reference;
        return false;
    }
    error_out.clear();
    return true;
}

bool IsValidSprite2D(const Sprite2D& sprite, std::string& error) {
    if (!std::isfinite(sprite.width) || !std::isfinite(sprite.height) ||
        sprite.width <= 0.0f || sprite.height <= 0.0f ||
        sprite.width > kMaxSpriteSize || sprite.height > kMaxSpriteSize) {
        error = "sprite size must be finite and in (0, 1000]";
        return false;
    }
    if (sprite.sort_order < -kMaxSpriteOrder || sprite.sort_order > kMaxSpriteOrder) {
        error = "sprite order must be between -1000000 and 1000000";
        return false;
    }
    if (!IsPortableSpriteTextureReference(sprite.texture, error)) return false;
    error.clear();
    return true;
}

bool IsValidSpriteTransform(const Transform& transform, std::string& error) {
    auto finite_in_range = [](float value, float limit) {
        return std::isfinite(value) && std::fabs(value) <= limit;
    };
    if (!finite_in_range(transform.position.x, kMaxSpritePosition) ||
        !finite_in_range(transform.position.y, kMaxSpritePosition) ||
        !finite_in_range(transform.position.z, kMaxSpritePosition)) {
        error = "sprite position must be finite and within range";
        return false;
    }
    if (!finite_in_range(transform.rotation.x, kMaxSpriteRotationDegrees) ||
        !finite_in_range(transform.rotation.y, kMaxSpriteRotationDegrees) ||
        !finite_in_range(transform.rotation.z, kMaxSpriteRotationDegrees)) {
        error = "sprite rotation must be finite and within range";
        return false;
    }
    if (!finite_in_range(transform.scale.x, kMaxSpriteScale) ||
        !finite_in_range(transform.scale.y, kMaxSpriteScale) ||
        !finite_in_range(transform.scale.z, kMaxSpriteScale)) {
        error = "sprite scale must be finite and within range";
        return false;
    }
    error.clear();
    return true;
}

bool IsValidText2D(const Text2D& text, std::string& error) {
    if (text.text.empty() || text.text.size() > kMaxTextLength) {
        error = "text must be between 1 and 256 characters";
        return false;
    }
    for (unsigned char c : text.text) {
        if (c < 0x20 || c > 0x7e) {
            error = "text supports printable ASCII only for now "
                    "(Japanese text is not supported yet)";
            return false;
        }
    }
    if (!std::isfinite(text.size) || text.size <= 0.0f ||
        text.size > kMaxSpriteSize) {
        error = "text size must be finite and in (0, 1000]";
        return false;
    }
    if (text.sort_order < -kMaxSpriteOrder || text.sort_order > kMaxSpriteOrder) {
        error = "text order must be between -1000000 and 1000000";
        return false;
    }
    if (!IsValidMaterialColor(text.color)) {
        error = "text color values must be finite and in [0, 1]";
        return false;
    }
    error.clear();
    return true;
}

} // namespace roe
