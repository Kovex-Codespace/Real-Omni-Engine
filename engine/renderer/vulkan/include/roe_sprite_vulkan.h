#pragma once

#include "roe_image.h"
#include "roe_material.h"
#include "roe_sprite_renderer.h"
#include "roe_vulkan_backend.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace roe {

// 2D sprite draw bridge into the existing Vulkan backend entry
// (CreateMesh/CreateTexture/RenderIndexedMeshes/PresentMeshes).
// Sprites are textured unit quads drawn back-to-front with the backend's
// overlay pipeline (depth test off, alpha blending), so sort_order decides
// which sprite appears in front. All code is in-house; the image decoder and
// Texture2D upload are the existing ones.

inline MeshHandle CreateSpriteQuadMesh(VulkanBackend& backend) noexcept {
    const auto quad = MakeSpriteQuadVertices();
    const auto indices = MakeSpriteQuadIndices();
    MeshVertex vertices[4]{};
    for (std::size_t i = 0; i < 4; ++i) {
        vertices[i] = {quad[i].x, quad[i].y, quad[i].z,
                       quad[i].r, quad[i].g, quad[i].b,
                       quad[i].u, quad[i].v};
    }
    return backend.CreateMesh(vertices, 4, indices.data(), 6);
}

// Loads a sprite texture through the existing image decoder, restricted to
// <project_root>/Assets/. Cache entries are keyed by the resolved file path.
inline TextureHandle LoadSpriteTexture(
    VulkanBackend& backend, const std::string& project_root,
    const std::string& reference,
    std::unordered_map<std::string, TextureHandle>& cache,
    std::string* error = nullptr) {
    const TextureRefCheck check = ResolveTextureAssetPath(project_root, reference);
    if (!check.Ok()) {
        if (error) *error = check.error.empty() ? "invalid sprite texture: " + reference
                                               : check.error;
        return {};
    }
    const auto existing = cache.find(check.resolved_path);
    if (existing != cache.end()) return existing->second;
    ImageData image;
    std::string load_error;
    if (!LoadImageFile(check.resolved_path, image, load_error)) {
        if (error) {
            *error = "could not decode sprite texture " + reference + ": " +
                     (load_error.empty() ? "image decode failed" : load_error);
        }
        return {};
    }
    const TextureHandle handle =
        backend.CreateTexture(image.pixels.data(), image.width, image.height);
    if (!handle.IsValid()) {
        if (error) *error = "GPU texture upload failed for sprite texture " + reference;
        return {};
    }
    cache.emplace(check.resolved_path, handle);
    return handle;
}

// Appends sprite draws to an existing MeshDraw list in back-to-front order
// (the SpriteDrawItem list must already be sorted by CollectSpriteDraws).
// Sprites are flagged overlay2d so the backend draws them with alpha blending
// over the current frame. Returns false with an error when a texture cannot
// be resolved/decoded/uploaded; draws appended before the failure stay in the
// list, callers normally treat any error as fatal for the scene.
inline bool AppendSpriteDraws(
    VulkanBackend& backend, const std::vector<SpriteDrawItem>& sprites,
    const std::string& project_root, MeshHandle sprite_quad,
    std::unordered_map<std::string, TextureHandle>& texture_cache,
    std::vector<MeshDraw>& draws,
    std::vector<std::size_t>* draw_object_index = nullptr,
    std::string* error = nullptr) {
    if (!sprite_quad.IsValid()) {
        if (error) *error = "sprite quad mesh is not valid";
        return false;
    }
    for (const SpriteDrawItem& sprite : sprites) {
        MeshDraw draw;
        draw.mesh = sprite_quad;
        draw.model = sprite.model;
        draw.base_color = sprite.base_color;
        draw.overlay2d = true;
        std::string texture_error;
        if (sprite.is_text) {
            // Generated glyph image, cached by content so repeated labels
            // share one upload.
            const std::string key = "roe-text:" + sprite.text_content;
            const auto existing = texture_cache.find(key);
            if (existing != texture_cache.end()) {
                draw.texture = existing->second;
            } else if (sprite.generated_image.IsValid()) {
                draw.texture = backend.CreateTexture(
                    sprite.generated_image.pixels.data(),
                    sprite.generated_image.width,
                    sprite.generated_image.height);
                if (draw.texture.IsValid())
                    texture_cache.emplace(key, draw.texture);
                else
                    texture_error = "GPU texture upload failed for text";
            } else {
                texture_error = "text image was not generated";
            }
        } else {
            draw.texture = LoadSpriteTexture(backend, project_root,
                                             sprite.texture_reference,
                                             texture_cache, &texture_error);
        }
        if (!draw.texture.IsValid()) {
            if (error) *error = texture_error;
            return false;
        }
        draws.push_back(draw);
        if (draw_object_index) draw_object_index->push_back(sprite.source_index);
    }
    if (error) error->clear();
    return true;
}

inline bool AppendSceneSpriteDraws(
    VulkanBackend& backend, const std::vector<Entity>& entities,
    const std::string& project_root, MeshHandle sprite_quad,
    std::unordered_map<std::string, TextureHandle>& texture_cache,
    std::vector<MeshDraw>& draws,
    std::vector<std::size_t>* draw_object_index = nullptr,
    std::string* error = nullptr) {
    std::vector<SpriteDrawItem> sprites;
    std::string collect_error;
    if (!CollectSpriteDraws(entities, sprites, &collect_error)) {
        if (error) *error = collect_error;
        return false;
    }
    return AppendSpriteDraws(backend, sprites, project_root, sprite_quad,
                             texture_cache, draws, draw_object_index, error);
}

} // namespace roe
