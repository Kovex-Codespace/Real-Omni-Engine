#include "roe_renderer.h"
#include "roe_sprite_renderer.h"
#include "roe_material.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace roe {
namespace {
bool ValidDesc(const RenderResourceDesc& d) noexcept {
    if (d.kind == RenderResourceKind::Buffer) return d.byte_size > 0;
    return d.width > 0 && d.height > 0 && d.format != TextureFormat::Unknown;
}
bool ValidColor(float v) noexcept { return std::isfinite(v) && v >= 0.0f && v <= 1.0f; }
}

RenderResourceHandle RenderResourceRegistry::Create(const RenderResourceDesc& desc) {
    if (!ValidDesc(desc)) throw std::invalid_argument("Invalid render resource description");
    std::uint32_t index;
    if (!free_.empty()) { index = free_.back(); free_.pop_back(); }
    else {
        if (slots_.size() >= static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()))
            throw std::length_error("Render resource capacity exhausted");
        index = static_cast<std::uint32_t>(slots_.size());
        slots_.emplace_back();
    }
    auto& slot = slots_[index];
    slot.alive = true; slot.desc = desc; ++alive_count_;
    return {index, slot.generation, desc.kind};
}

bool RenderResourceRegistry::Destroy(RenderResourceHandle handle) {
    if (!IsAlive(handle)) return false;
    auto& slot = slots_[handle.index];
    slot.alive = false; slot.desc = {};
    ++slot.generation; if (slot.generation == 0) ++slot.generation;
    free_.push_back(handle.index); --alive_count_;
    return true;
}

bool RenderResourceRegistry::IsAlive(RenderResourceHandle handle) const noexcept {
    return handle.IsValid() && handle.index < slots_.size() &&
           slots_[handle.index].alive && slots_[handle.index].generation == handle.generation &&
           slots_[handle.index].desc.kind == handle.kind;
}

const RenderResourceDesc* RenderResourceRegistry::GetDesc(RenderResourceHandle handle) const noexcept {
    return IsAlive(handle) ? &slots_[handle.index].desc : nullptr;
}

void RenderResourceRegistry::Clear() {
    free_.clear();
    for (std::uint32_t i = 0; i < slots_.size(); ++i) {
        auto& slot = slots_[i];
        if (slot.alive) {
            slot.alive = false; slot.desc = {};
            ++slot.generation; if (slot.generation == 0) ++slot.generation;
        }
        free_.push_back(i);
    }
    alive_count_ = 0;
}

bool RenderCommandList::Begin() noexcept {
    if (recording_) return false;
    commands_.clear(); recording_ = true; return true;
}

bool RenderCommandList::ClearColor(float r, float g, float b, float a) {
    if (!recording_ || !ValidColor(r) || !ValidColor(g) || !ValidColor(b) || !ValidColor(a)) return false;
    RenderCommand command{}; command.type = RenderCommandType::ClearColor;
    command.color = {r, g, b, a}; commands_.push_back(command); return true;
}

bool RenderCommandList::Draw(const RenderResourceRegistry& resources, RenderResourceHandle vertex_buffer,
                             std::uint32_t vertex_count, std::uint32_t first_vertex) {
    if (!recording_ || vertex_count == 0 || !resources.IsAlive(vertex_buffer) ||
        vertex_buffer.kind != RenderResourceKind::Buffer) return false;
    RenderCommand command{}; command.type = RenderCommandType::Draw;
    command.vertex_buffer = vertex_buffer; command.vertex_count = vertex_count;
    command.first_vertex = first_vertex; commands_.push_back(command); return true;
}

bool RenderCommandList::End() noexcept {
    if (!recording_) return false;
    recording_ = false; return true;
}

void RenderCommandList::Reset() noexcept { commands_.clear(); recording_ = false; }

std::array<SpriteQuadVertex, 4> MakeSpriteQuadVertices() noexcept {
    return {{
        {-0.5f, 0.5f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f},   // top-left
        {-0.5f, -0.5f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 1.0f},  // bottom-left
        {0.5f, -0.5f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f},   // bottom-right
        {0.5f, 0.5f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f},    // top-right
    }};
}

std::array<std::uint32_t, 6> MakeSpriteQuadIndices() noexcept {
    return {{0, 1, 2, 0, 2, 3}};
}

bool BuildSpriteModelMatrix(const Vec3& position, float width, float height,
                            float rotation_z_degrees, std::array<float, 16>& out,
                            std::string* error) {
    Transform transform;
    transform.position = position;
    transform.rotation = {0.0f, 0.0f, rotation_z_degrees};
    std::string local_error;
    if (!IsValidSpriteTransform(transform, local_error)) {
        if (error) *error = local_error;
        return false;
    }
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.0f ||
        height <= 0.0f || width > kMaxSpriteSize || height > kMaxSpriteSize) {
        if (error) *error = "sprite size must be finite and in (0, 1000]";
        return false;
    }
    constexpr float kDegToRad = 0.017453292519943295f;
    const float radians = rotation_z_degrees * kDegToRad;
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    out = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    // Column-major: column 0 = rotated X * width, column 1 = rotated Y * height.
    out[0] = c * width;
    out[1] = s * width;
    out[4] = -s * height;
    out[5] = c * height;
    out[12] = position.x;
    out[13] = position.y;
    out[14] = position.z;
    for (float value : out) {
        if (!std::isfinite(value)) {
            if (error) *error = "sprite transform produced a non-finite matrix";
            return false;
        }
    }
    if (error) error->clear();
    return true;
}

bool CollectSpriteDraws(const std::vector<Entity>& entities,
                        std::vector<SpriteDrawItem>& out,
                        std::string* error) {
    out.clear();
    try {
        for (std::uint32_t index = 0; index < entities.size(); ++index) {
            const Entity& entity = entities[index];
            const Sprite2D* sprite = entity.GetComponent<Sprite2D>();
            const SpriteAnimation* animation = entity.GetComponent<SpriteAnimation>();
            if (!sprite) {
                if (animation) {
                    if (error) {
                        *error = "sprite animation requires a sprite component on object " +
                                 std::string(entity.IsValid() ? entity.Name()
                                                              : "(invalid entity)");
                    }
                    return false;
                }
                continue;
            }
            std::string local_error;
            if (!IsValidSprite2D(*sprite, local_error)) {
                if (error) {
                    *error = local_error + " on object " +
                             std::string(entity.IsValid() ? entity.Name() : "(invalid entity)");
                }
                return false;
            }
            if (animation && !IsValidSpriteAnimation(*animation, local_error)) {
                if (error) {
                    *error = local_error + " on object " +
                             std::string(entity.IsValid() ? entity.Name() : "(invalid entity)");
                }
                return false;
            }
            if (const Transform* transform = entity.LocalTransform();
                !transform || !IsValidSpriteTransform(*transform, local_error)) {
                if (error) {
                    *error = (local_error.empty() ? "sprite transform is invalid" : local_error) +
                             " on object " +
                             std::string(entity.IsValid() ? entity.Name() : "(invalid entity)");
                }
                return false;
            }
            // World matrix carries position, hierarchy and rotation (rotation.z
            // is the 2D rotation); the sprite width/height scale the unit quad.
            Mat4 size = Mat4::Identity();
            size.values[0] = sprite->width;
            size.values[5] = sprite->height;
            const Mat4 model = entity.WorldMatrix() * size;
            SpriteDrawItem item;
            item.entity = entity.Id();
            // A flipbook animation overrides the base texture with its current
            // frame; without one the sprite keeps its static texture.
            item.texture_reference =
                animation ? *CurrentSpriteAnimationFrame(*animation) : sprite->texture;
            item.sort_order = sprite->sort_order;
            item.source_index = index;
            for (int i = 0; i < 16; ++i) {
                if (!std::isfinite(model.values[i])) {
                    if (error) {
                        *error = "sprite transform produced a non-finite matrix on object " +
                                 std::string(entity.Name());
                    }
                    return false;
                }
                item.model[static_cast<std::size_t>(i)] = model.values[i];
            }
            out.push_back(std::move(item));
        }
    } catch (...) {
        if (error) *error = "sprite collection failed unexpectedly";
        out.clear();
        return false;
    }
    // Back-to-front: ascending sort_order, scene order breaks ties.
    std::stable_sort(out.begin(), out.end(),
                     [](const SpriteDrawItem& a, const SpriteDrawItem& b) {
                         return a.sort_order < b.sort_order;
                     });
    if (error) error->clear();
    return true;
}

bool CollectSpriteDraws(const Scene& scene, std::vector<SpriteDrawItem>& out,
                        std::string* error) {
    return CollectSpriteDraws(scene.Entities(), out, error);
}

bool LoadSpriteImage(const std::string& project_root, const std::string& reference,
                     ImageData& out, std::string* error) {
    out.Clear();
    const TextureRefCheck check = ResolveTextureAssetPath(project_root, reference);
    if (!check.Ok()) {
        if (error) *error = check.error.empty() ? "invalid sprite texture: " + reference
                                               : check.error;
        return false;
    }
    std::string load_error;
    if (!LoadImageFile(check.resolved_path, out, load_error)) {
        if (error) {
            *error = "could not decode sprite texture " + reference + ": " +
                     (load_error.empty() ? "image decode failed" : load_error);
        }
        out.Clear();
        return false;
    }
    if (error) error->clear();
    return true;
}

} // namespace roe
