#include "roe_renderer.h"
#include "roe_sprite_renderer.h"
#include "roe_material.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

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


void SpriteBounds2D::Include(float x, float y, float half_width,
                             float half_height,
                             float rotation_z_radians) noexcept {
    if (!std::isfinite(x) || !std::isfinite(y) ||
        !std::isfinite(half_width) || !std::isfinite(half_height) ||
        !std::isfinite(rotation_z_radians)) {
        return;
    }
    const float c = std::fabs(std::cos(rotation_z_radians));
    const float s = std::fabs(std::sin(rotation_z_radians));
    const float hx = c * std::fabs(half_width) + s * std::fabs(half_height);
    const float hy = s * std::fabs(half_width) + c * std::fabs(half_height);
    if (empty) {
        min_x = x - hx; max_x = x + hx;
        min_y = y - hy; max_y = y + hy;
        empty = false;
    } else {
        min_x = std::min(min_x, x - hx); max_x = std::max(max_x, x + hx);
        min_y = std::min(min_y, y - hy); max_y = std::max(max_y, y + hy);
    }
}

float OrthographicHeightForBounds(const SpriteBounds2D& bounds, float aspect,
                                  float margin) noexcept {
    float height = bounds.Height();
    if (std::isfinite(aspect) && aspect > 0.0f) {
        height = std::max(height, bounds.Width() / aspect);
    }
    if (!std::isfinite(height) || height < 1.0f) height = 1.0f;
    if (!std::isfinite(margin) || margin < 1.0f) margin = 1.0f;
    return height * margin;
}

namespace {
// 3x5 glyphs, rows top to bottom, '1' = filled. Lowercase maps to the
// uppercase glyph. Unknown printable characters render as '?'.
const char* GlyphRows(char raw) noexcept {
    char c = raw;
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    switch (c) {
        case ' ': return "000000000000000";
        case 'A': return "010101111101101";
        case 'B': return "110101110101110";
        case 'C': return "011100100100011";
        case 'D': return "110101101101110";
        case 'E': return "111100110100111";
        case 'F': return "111100110100100";
        case 'G': return "011100101101011";
        case 'H': return "101101111101101";
        case 'I': return "111010010010111";
        case 'J': return "001001001101010";
        case 'K': return "101101110101101";
        case 'L': return "100100100100111";
        case 'M': return "101111111101101";
        case 'N': return "101111111111101";
        case 'O': return "010101101101010";
        case 'P': return "110101110100100";
        case 'Q': return "010101101110011";
        case 'R': return "110101110101101";
        case 'S': return "011100010001110";
        case 'T': return "111010010010010";
        case 'U': return "101101101101111";
        case 'V': return "101101101101010";
        case 'W': return "101101111111101";
        case 'X': return "101101010101101";
        case 'Y': return "101101010010010";
        case 'Z': return "111001010100111";
        case '0': return "111101101101111";
        case '1': return "010110010010111";
        case '2': return "110001010100111";
        case '3': return "110001010001110";
        case '4': return "101101111001001";
        case '5': return "111100110001110";
        case '6': return "011100110101010";
        case '7': return "111001010010010";
        case '8': return "010101010101010";
        case '9': return "010101011001110";
        case '.': return "000000000000010";
        case ',': return "000000000010100";
        case ':': return "000010000010000";
        case ';': return "000010000010100";
        case '!': return "010010010000010";
        case '?': return "110001010000010";
        case '-': return "000000111000000";
        case '+': return "000010111010000";
        case '*': return "101010101000000";
        case '/': return "001001010100100";
        case '\\': return "100100010001001";
        case '=': return "000111000111000";
        case '(': return "001010010010001";
        case ')': return "100010010010100";
        case '[': return "011010010010011";
        case ']': return "110010010010110";
        case '{': return "001010110010001";
        case '}': return "100010011010100";
        case '%': return "101001010100101";
        case '\'': return "010010100000000";
        case '"': return "101101000000000";
        case '_': return "000000000000111";
        case '<': return "001010100010001";
        case '>': return "100010001010100";
        case '#': return "101111101111101";
        case '@': return "010101111100011";
        case '$': return "011110010011110";
        case '&': return "010101010101011";
        case '|': return "010010010010010";
        case '~': return "000011110000000";
        case '`': return "100010000000000";
        case '^': return "010101000000000";
        default: return "110001010000010";
    }
}
} // namespace

float TextWorldWidth(const std::string& text, float size) noexcept {
    if (text.empty() || !std::isfinite(size) || size <= 0.0f) return 0.0f;
    // Cell is 4 wide (3 glyph + 1 gap), glyph height 5: width per char
    // is size * 4/5, minus the trailing gap.
    const float cells = static_cast<float>(text.size()) * 4.0f - 1.0f;
    return size * cells / 5.0f;
}

bool RenderTextImage(const std::string& text, ImageData& out,
                     std::string* error) {
    out.Clear();
    Text2D probe;
    probe.text = text;
    std::string local_error;
    if (!IsValidText2D(probe, local_error)) {
        if (error) *error = local_error;
        return false;
    }
    constexpr std::uint32_t kScale = 4; // pixels per glyph cell
    const std::uint32_t width =
        static_cast<std::uint32_t>(text.size() * 4 - 1) * kScale;
    const std::uint32_t height = kTextGlyphPixelHeight * kScale;
    out.width = width;
    out.height = height;
    out.pixels.assign(static_cast<std::size_t>(width) * height * 4, 0);
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char* rows = GlyphRows(text[i]);
        for (std::uint32_t gy = 0; gy < 5; ++gy) {
            for (std::uint32_t gx = 0; gx < 3; ++gx) {
                if (rows[gy * 3 + gx] != '1') continue;
                for (std::uint32_t py = 0; py < kScale; ++py) {
                    for (std::uint32_t px = 0; px < kScale; ++px) {
                        const std::uint32_t x =
                            (static_cast<std::uint32_t>(i) * 4 + gx) * kScale + px;
                        const std::uint32_t y = gy * kScale + py;
                        std::uint8_t* pixel =
                            &out.pixels[(static_cast<std::size_t>(y) * width + x) * 4];
                        pixel[0] = pixel[1] = pixel[2] = pixel[3] = 255;
                    }
                }
            }
        }
    }
    if (error) error->clear();
    return out.IsValid();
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
            const Text2D* text = entity.GetComponent<Text2D>();
            // An animation draws through a sprite, so animation without a
            // sprite is an error even when the object also has text; a
            // text-only object still draws through the text path below.
            if (!sprite && animation) {
                if (error) {
                    *error = "sprite animation requires a sprite component on object " +
                             std::string(entity.IsValid() ? entity.Name()
                                                          : "(invalid entity)");
                }
                return false;
            }
            if (!sprite && !text) continue;
            if (text && !sprite) {
                std::string local_error;
                if (!IsValidText2D(*text, local_error)) {
                    if (error) {
                        *error = local_error + " on object " +
                                 std::string(entity.IsValid() ? entity.Name()
                                                              : "(invalid entity)");
                    }
                    return false;
                }
                if (const Transform* transform = entity.LocalTransform();
                    !transform || !IsValidSpriteTransform(*transform, local_error)) {
                    if (error) {
                        *error = (local_error.empty() ? "text transform is invalid"
                                                      : local_error) +
                                 " on object " +
                                 std::string(entity.IsValid() ? entity.Name()
                                                              : "(invalid entity)");
                    }
                    return false;
                }
                Mat4 size = Mat4::Identity();
                size.values[0] = TextWorldWidth(text->text, text->size);
                size.values[5] = text->size;
                const Mat4 model = entity.WorldMatrix() * size;
                SpriteDrawItem item;
                item.entity = entity.Id();
                item.sort_order = text->sort_order;
                item.source_index = index;
                item.is_text = true;
                item.base_color = text->color;
                item.text_content = text->text;
                std::string image_error;
                if (!RenderTextImage(text->text, item.generated_image,
                                     &image_error)) {
                    if (error) *error = image_error;
                    return false;
                }
                for (int i = 0; i < 16; ++i) {
                    if (!std::isfinite(model.values[i])) {
                        if (error) {
                            *error = "text transform produced a non-finite "
                                     "matrix on object " +
                                     std::string(entity.Name());
                        }
                        return false;
                    }
                    item.model[static_cast<std::size_t>(i)] = model.values[i];
                }
                out.push_back(std::move(item));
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
