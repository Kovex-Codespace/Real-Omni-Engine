#include "roe_scene_document.h"
#include "roe_animation.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <system_error>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <utility>

namespace roe {
namespace {

// Minimal JSON reader for the editor scene document. The document format is
// small and owned by this project, so a full JSON dependency is not pulled
// into the engine for it; anything outside plain JSON values is rejected.
struct Json {
    enum class Kind { Null, Bool, Number, String, Array, Object } kind = Kind::Null;
    bool boolean = false;
    double number = 0;
    std::string text;
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> fields;
    const Json* Find(const char* key) const {
        if (kind != Kind::Object) return nullptr;
        for (const auto& field : fields)
            if (field.first == key) return &field.second;
        return nullptr;
    }
};

struct Parser {
    const char* p;
    const char* end;
    std::string error;
    bool Fail(const char* message) {
        if (error.empty()) error = message;
        return false;
    }
    void SkipSpace() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
    }
    bool Consume(char c) {
        SkipSpace();
        if (p < end && *p == c) { ++p; return true; }
        return false;
    }
    bool Literal(const char* word) {
        const std::size_t n = std::char_traits<char>::length(word);
        if (static_cast<std::size_t>(end - p) >= n &&
            std::char_traits<char>::compare(p, word, n) == 0) {
            p += n;
            return true;
        }
        return Fail("invalid JSON literal");
    }
    bool String(std::string& out) {
        if (!Consume('"')) return Fail("expected JSON string");
        out.clear();
        while (p < end && *p != '"') {
            char c = *p++;
            if (c == '\\') {
                if (p >= end) return Fail("unterminated JSON escape");
                const char e = *p++;
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        if (end - p < 4) return Fail("bad JSON unicode escape");
                        unsigned code = 0;
                        for (int i = 0; i < 4; ++i) {
                            const char h = *p++;
                            code <<= 4;
                            if (h >= '0' && h <= '9') code += static_cast<unsigned>(h - '0');
                            else if (h >= 'a' && h <= 'f') code += static_cast<unsigned>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') code += static_cast<unsigned>(h - 'A' + 10);
                            else return Fail("bad JSON unicode escape");
                        }
                        // Encode as UTF-8; surrogate pairs are not combined
                        // (scene names with astral characters degrade, they
                        // do not corrupt the parse).
                        if (code < 0x80) {
                            out += static_cast<char>(code);
                        } else if (code < 0x800) {
                            out += static_cast<char>(0xC0 | (code >> 6));
                            out += static_cast<char>(0x80 | (code & 0x3F));
                        } else {
                            out += static_cast<char>(0xE0 | (code >> 12));
                            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                            out += static_cast<char>(0x80 | (code & 0x3F));
                        }
                        break;
                    }
                    default: return Fail("bad JSON escape");
                }
            } else {
                out += c;
            }
        }
        if (p >= end) return Fail("unterminated JSON string");
        ++p; // closing quote
        return true;
    }
    bool Value(Json& out, int depth) {
        if (depth > 64) return Fail("JSON nesting too deep");
        SkipSpace();
        if (p >= end) return Fail("unexpected end of JSON");
        if (*p == '{') {
            ++p;
            out.kind = Json::Kind::Object;
            if (Consume('}')) return true;
            for (;;) {
                std::string key;
                Json value;
                if (!String(key) || !Consume(':') || !Value(value, depth + 1))
                    return Fail("malformed JSON object");
                out.fields.emplace_back(std::move(key), std::move(value));
                if (Consume('}')) return true;
                if (!Consume(',')) return Fail("malformed JSON object");
            }
        }
        if (*p == '[') {
            ++p;
            out.kind = Json::Kind::Array;
            if (Consume(']')) return true;
            for (;;) {
                Json value;
                if (!Value(value, depth + 1)) return false;
                out.items.push_back(std::move(value));
                if (Consume(']')) return true;
                if (!Consume(',')) return Fail("malformed JSON array");
            }
        }
        if (*p == '"') {
            out.kind = Json::Kind::String;
            return String(out.text);
        }
        if (*p == 't') { out.kind = Json::Kind::Bool; out.boolean = true; return Literal("true"); }
        if (*p == 'f') { out.kind = Json::Kind::Bool; out.boolean = false; return Literal("false"); }
        if (*p == 'n') { out.kind = Json::Kind::Null; return Literal("null"); }
        char* stop = nullptr;
        out.number = std::strtod(p, &stop);
        if (stop == p || !std::isfinite(out.number)) return Fail("invalid JSON number");
        out.kind = Json::Kind::Number;
        p = stop;
        return true;
    }
};

bool ReadVec3(const Json* value, Vec3& out) {
    if (!value) return true; // absent keeps the default
    if (value->kind != Json::Kind::Array || value->items.size() != 3) return false;
    float* parts[3] = {&out.x, &out.y, &out.z};
    for (int i = 0; i < 3; ++i) {
        if (value->items[i].kind != Json::Kind::Number) return false;
        const float narrowed = static_cast<float>(value->items[i].number);
        // 1e300 is a finite double but inf as a float; accepting it would
        // write invalid JSON ("inf") back on save.
        if (!std::isfinite(narrowed)) return false;
        *parts[i] = narrowed;
    }
    return true;
}

std::string ReadString(const Json* value) {
    return value && value->kind == Json::Kind::String ? value->text : std::string{};
}

// Integer fields (version, id, parent) must be whole numbers inside the
// exactly-representable double range; 1.5, 1.9 and 1e30 used to be
// silently truncated into different values.
bool ReadInteger(const Json* value, std::uint64_t& out) {
    if (!value || value->kind != Json::Kind::Number) return false;
    const double n = value->number;
    if (!std::isfinite(n) || n < 0 || n > 9007199254740991.0 ||
        std::floor(n) != n) {
        return false;
    }
    out = static_cast<std::uint64_t>(n);
    return true;
}

// A document reference must stay inside the project: no absolute paths,
// drive prefixes, control characters or ".." segments. Symlink
// containment is checked again when the file is resolved.
bool IsPortableReference(const std::string& reference) {
    if (reference.empty()) return false;
    for (unsigned char c : reference) {
        if (c == '\0' || c < 0x20) return false;
    }
    if (reference.front() == '/' || reference.front() == '\\') return false;
    if (reference.size() >= 2 && reference[1] == ':' &&
        ((reference[0] >= 'A' && reference[0] <= 'Z') ||
         (reference[0] >= 'a' && reference[0] <= 'z'))) {
        return false;
    }
    std::size_t begin = 0;
    while (begin <= reference.size()) {
        const std::size_t slash = reference.find_first_of("/\\", begin);
        const std::string part = reference.substr(
            begin, slash == std::string::npos ? std::string::npos : slash - begin);
        if (part == "..") return false;
        if (slash == std::string::npos) break;
        begin = slash + 1;
    }
    return true;
}

std::string EscapeJson(const std::string& text);

void WriteJsonValue(std::ostream& out, const Json& value) {
    switch (value.kind) {
        case Json::Kind::Null: out << "null"; break;
        case Json::Kind::Bool: out << (value.boolean ? "true" : "false"); break;
        case Json::Kind::Number: out << value.number; break;
        case Json::Kind::String: out << '"' << EscapeJson(value.text) << '"'; break;
        case Json::Kind::Array:
            out << '[';
            for (std::size_t i = 0; i < value.items.size(); ++i) {
                if (i) out << ", ";
                WriteJsonValue(out, value.items[i]);
            }
            out << ']';
            break;
        case Json::Kind::Object:
            out << '{';
            for (std::size_t i = 0; i < value.fields.size(); ++i) {
                if (i) out << ", ";
                out << '"' << EscapeJson(value.fields[i].first) << "\": ";
                WriteJsonValue(out, value.fields[i].second);
            }
            out << '}';
            break;
    }
}

// Collect fields outside the known set so they survive a load -> save
// round-trip instead of being silently erased.
std::vector<SceneDocumentExtraField> CollectExtraFields(
    const Json& object, const std::set<std::string>& known) {
    std::vector<SceneDocumentExtraField> extras;
    if (object.kind != Json::Kind::Object) return extras;
    for (const auto& field : object.fields) {
        if (known.count(field.first)) continue;
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream << std::setprecision(17);
        WriteJsonValue(stream, field.second);
        extras.push_back({field.first, stream.str()});
    }
    return extras;
}

bool ReadMaterial(const Json* value, Material& out, bool& has_material, std::string& error,
                  std::vector<SceneDocumentExtraField>* extra_fields = nullptr) {
    has_material = false;
    out = Material{};
    if (!value || value->kind == Json::Kind::Null) return true;
    if (value->kind != Json::Kind::Object) {
        error = "scene object material must be an object or null";
        return false;
    }
    if (const Json* color = value->Find("baseColor"); color && color->kind != Json::Kind::Null) {
        if (color->kind != Json::Kind::Array ||
            (color->items.size() != 3 && color->items.size() != 4)) {
            error = "material baseColor must be an array of 3 or 4 numbers";
            return false;
        }
        std::array<float, 4> rgba{1.0f, 1.0f, 1.0f, 1.0f};
        for (std::size_t i = 0; i < color->items.size(); ++i) {
            if (color->items[i].kind != Json::Kind::Number) {
                error = "material baseColor entries must be numbers";
                return false;
            }
            rgba[i] = static_cast<float>(color->items[i].number);
        }
        if (!IsValidMaterialColor(rgba)) {
            error = "material baseColor values must be finite and in [0, 1]";
            return false;
        }
        out.base_color = rgba;
    }
    if (const Json* texture = value->Find("baseColorTexture");
        texture && texture->kind != Json::Kind::Null) {
        if (texture->kind != Json::Kind::String) {
            error = "material baseColorTexture must be a string or null";
            return false;
        }
        std::string ref_error;
        if (!texture->text.empty() &&
            !IsPortableTextureReference(texture->text, ref_error)) {
            error = "material baseColorTexture " + ref_error;
            return false;
        }
        out.base_color_texture = texture->text;
    }
    if (const Json* roughness = value->Find("roughness");
        roughness && roughness->kind != Json::Kind::Null) {
        if (roughness->kind != Json::Kind::Number) {
            error = "material roughness must be a number";
            return false;
        }
        const float r = static_cast<float>(roughness->number);
        if (!IsValidMaterialRoughness(r)) {
            error = "material roughness must be finite and in [0, 1]";
            return false;
        }
        out.roughness = r;
    }
    if (extra_fields) {
        *extra_fields =
            CollectExtraFields(*value, {"baseColor", "baseColorTexture", "roughness"});
    }
    has_material = true;
    return true;
}


// Physics values are range-checked on load and on save, mirroring
// IsValidPhysicsBody in the physics module: a tiny mass or a huge
// velocity must be rejected here instead of producing infinite motion.
bool IsValidDocumentPhysics(const SceneDocumentPhysics& p, std::string& error) {
    auto finite = [](float v) { return std::isfinite(v); };
    if (!p.is_static && (!finite(p.mass) || p.mass < 0.001f || p.mass > 1.0e6f)) {
        error = "physics mass must be between 0.001 and 1000000";
        return false;
    }
    if (!finite(p.restitution) || p.restitution < 0.0f || p.restitution > 1.0f) {
        error = "physics restitution must be in [0, 1]";
        return false;
    }
    if (!finite(p.friction) || p.friction < 0.0f || p.friction > 4.0f) {
        error = "physics friction must be in [0, 4]";
        return false;
    }
    const float speed2 = p.velocity.x * p.velocity.x + p.velocity.y * p.velocity.y +
                         p.velocity.z * p.velocity.z;
    if (!finite(p.velocity.x) || !finite(p.velocity.y) || !finite(p.velocity.z) ||
        speed2 > 1000.0f * 1000.0f) {
        error = "physics velocity must be finite and within range";
        return false;
    }
    if (p.shape != "box" && p.shape != "sphere") {
        error = "physics shape must be \"box\" or \"sphere\"";
        return false;
    }
    if (p.shape == "sphere") {
        if (!finite(p.radius) || p.radius <= 0.0f || p.radius > 1000.0f) {
            error = "physics radius must be in (0, 1000]";
            return false;
        }
    } else {
        const Vec3 h = p.half_extents;
        if (!finite(h.x) || !finite(h.y) || !finite(h.z) || h.x <= 0.0f ||
            h.y <= 0.0f || h.z <= 0.0f || h.x > 1000.0f || h.y > 1000.0f ||
            h.z > 1000.0f) {
            error = "physics halfExtents must be in (0, 1000]";
            return false;
        }
    }
    if (!finite(p.offset.x) || !finite(p.offset.y) || !finite(p.offset.z) ||
        std::fabs(p.offset.x) > 1000.0f || std::fabs(p.offset.y) > 1000.0f ||
        std::fabs(p.offset.z) > 1000.0f) {
        error = "physics offset must be finite and within range";
        return false;
    }
    return true;
}

bool ReadPhysics(const Json* value, SceneDocumentPhysics& out, bool& has_physics,
                 std::string& error,
                 std::vector<SceneDocumentExtraField>* extra_fields = nullptr) {
    has_physics = false;
    out = SceneDocumentPhysics{};
    if (!value || value->kind == Json::Kind::Null) return true;
    if (value->kind != Json::Kind::Object) {
        error = "scene object physics must be an object or null";
        return false;
    }
    auto read_bool = [&](const char* key, bool& target) {
        const Json* field = value->Find(key);
        if (!field || field->kind == Json::Kind::Null) return true;
        if (field->kind != Json::Kind::Bool) {
            error = std::string("physics ") + key + " must be true or false";
            return false;
        }
        target = field->boolean;
        return true;
    };
    auto read_number = [&](const char* key, float& target) {
        const Json* field = value->Find(key);
        if (!field || field->kind == Json::Kind::Null) return true;
        if (field->kind != Json::Kind::Number ||
            !std::isfinite(static_cast<float>(field->number))) {
            error = std::string("physics ") + key + " must be a finite number";
            return false;
        }
        target = static_cast<float>(field->number);
        return true;
    };
    if (!read_bool("static", out.is_static) || !read_bool("useGravity", out.use_gravity) ||
        !read_bool("plane2d", out.plane2d) ||
        !read_number("mass", out.mass) || !read_number("restitution", out.restitution) ||
        !read_number("friction", out.friction) || !read_number("radius", out.radius)) {
        return false;
    }
    if (const Json* shape = value->Find("shape");
        shape && shape->kind != Json::Kind::Null) {
        if (shape->kind != Json::Kind::String) {
            error = "physics shape must be a string";
            return false;
        }
        out.shape = shape->text;
    }
    if (!ReadVec3(value->Find("velocity"), out.velocity) ||
        !ReadVec3(value->Find("halfExtents"), out.half_extents) ||
        !ReadVec3(value->Find("offset"), out.offset)) {
        error = "physics velocity/halfExtents/offset must be arrays of 3 numbers";
        return false;
    }
    if (!IsValidDocumentPhysics(out, error)) return false;
    if (extra_fields) {
        *extra_fields = CollectExtraFields(
            *value, {"static", "useGravity", "plane2d", "mass", "restitution",
                     "friction", "radius", "shape", "velocity", "halfExtents",
                     "offset"});
    }
    has_physics = true;
    return true;
}

// --- 2D sprite data (v0.7) ---
// Mirrors IsValidSprite2D in roe_sprite.h and the sprite transform caps; the
// same checks run on load and on save so a bad value is never written back.
bool ValidateDocumentSpriteObject(const SceneDocumentObject& object, std::string& error) {
    if (!object.has_sprite && !object.has_sprite_animation) return true;
    if (object.has_sprite_animation && !object.has_sprite) {
        error = "sprite animation requires a sprite component";
        return false;
    }
    if (!object.has_sprite) return true;
    Sprite2D sprite;
    sprite.texture = object.sprite.texture;
    sprite.width = object.sprite.width;
    sprite.height = object.sprite.height;
    sprite.sort_order = object.sprite.sort_order;
    if (!IsValidSprite2D(sprite, error)) return false;
    auto finite_in_range = [](float value, float limit) {
        return std::isfinite(value) && std::fabs(value) <= limit;
    };
    if (!finite_in_range(object.position.x, kMaxSpritePosition) ||
        !finite_in_range(object.position.y, kMaxSpritePosition) ||
        !finite_in_range(object.position.z, kMaxSpritePosition)) {
        error = "sprite position must be finite and within range";
        return false;
    }
    if (!finite_in_range(object.rotation_radians.x, kMaxSpriteRotationRadians) ||
        !finite_in_range(object.rotation_radians.y, kMaxSpriteRotationRadians) ||
        !finite_in_range(object.rotation_radians.z, kMaxSpriteRotationRadians)) {
        error = "sprite rotation must be finite and within range";
        return false;
    }
    if (!finite_in_range(object.scale.x, kMaxSpriteScale) ||
        !finite_in_range(object.scale.y, kMaxSpriteScale) ||
        !finite_in_range(object.scale.z, kMaxSpriteScale)) {
        error = "sprite scale must be finite and within range";
        return false;
    }
    if (object.has_sprite_animation) {
        SpriteAnimation animation;
        animation.frames = object.sprite_animation.frames;
        animation.fps = object.sprite_animation.fps;
        animation.loop = object.sprite_animation.loop;
        animation.playing = object.sprite_animation.playing;
        if (!IsValidSpriteAnimation(animation, error)) return false;
    }
    return true;
}

bool ReadSprite(const Json* value, SceneDocumentSprite& out, bool& has_sprite,
                std::string& error,
                std::vector<SceneDocumentExtraField>* extra_fields = nullptr) {
    has_sprite = false;
    out = SceneDocumentSprite{};
    if (!value || value->kind == Json::Kind::Null) return true;
    if (value->kind != Json::Kind::Object) {
        error = "scene object sprite must be an object or null";
        return false;
    }
    const Json* texture = value->Find("texture");
    if (!texture || texture->kind != Json::Kind::String || texture->text.empty()) {
        error = "sprite texture must be a non-empty string";
        return false;
    }
    out.texture = texture->text;
    if (!IsPortableSpriteTextureReference(out.texture, error)) return false;
    if (const Json* size = value->Find("size"); size && size->kind != Json::Kind::Null) {
        if (size->kind != Json::Kind::Array || size->items.size() != 2) {
            error = "sprite size must be an array of 2 numbers";
            return false;
        }
        float dims[2] = {out.width, out.height};
        for (int i = 0; i < 2; ++i) {
            if (size->items[i].kind != Json::Kind::Number) {
                error = "sprite size must be an array of 2 numbers";
                return false;
            }
            const float narrowed = static_cast<float>(size->items[i].number);
            if (!std::isfinite(narrowed) || narrowed <= 0.0f ||
                narrowed > kMaxSpriteSize) {
                error = "sprite size must be finite and in (0, 1000]";
                return false;
            }
            dims[i] = narrowed;
        }
        out.width = dims[0];
        out.height = dims[1];
    }
    if (const Json* order = value->Find("order"); order && order->kind != Json::Kind::Null) {
        if (order->kind != Json::Kind::Number) {
            error = "sprite order must be a whole number between -1000000 and 1000000";
            return false;
        }
        const double n = order->number;
        if (!std::isfinite(n) || std::floor(n) != n ||
            n < -static_cast<double>(kMaxSpriteOrder) ||
            n > static_cast<double>(kMaxSpriteOrder)) {
            error = "sprite order must be a whole number between -1000000 and 1000000";
            return false;
        }
        out.sort_order = static_cast<std::int32_t>(n);
    }
    if (extra_fields) {
        *extra_fields = CollectExtraFields(*value, {"texture", "size", "order"});
    }
    has_sprite = true;
    return true;
}

// --- 2D sprite flipbook animation data (v0.7) ---
// Mirrors IsValidSpriteAnimation in roe_animation.h: at least 1 frame, at
// most kMaxSpriteAnimationFrames, every frame a portable sprite texture
// reference inside Assets/, finite fps in (0, 1000], booleans for loop and
// playing. Runs on load and on save so a bad value is never written back.
bool ReadSpriteAnimation(const Json* value, SceneDocumentSpriteAnimation& out,
                         bool& has_animation, std::string& error,
                         std::vector<SceneDocumentExtraField>* extra_fields = nullptr) {
    has_animation = false;
    out = SceneDocumentSpriteAnimation{};
    if (!value || value->kind == Json::Kind::Null) return true;
    if (value->kind != Json::Kind::Object) {
        error = "scene object spriteAnimation must be an object or null";
        return false;
    }
    const Json* frames = value->Find("frames");
    if (!frames || frames->kind != Json::Kind::Array || frames->items.empty()) {
        error = "sprite animation frames must be a non-empty array of texture references";
        return false;
    }
    if (frames->items.size() > kMaxSpriteAnimationFrames) {
        error = "sprite animation has too many frames (maximum 1000)";
        return false;
    }
    out.frames.reserve(frames->items.size());
    for (std::size_t i = 0; i < frames->items.size(); ++i) {
        const Json& item = frames->items[i];
        if (item.kind != Json::Kind::String || item.text.empty()) {
            error = "sprite animation frame " + std::to_string(i) +
                    " must be a non-empty string";
            return false;
        }
        std::string frame_error;
        if (!IsPortableSpriteTextureReference(item.text, frame_error)) {
            error = "sprite animation frame " + std::to_string(i) + ": " + frame_error;
            return false;
        }
        out.frames.push_back(item.text);
    }
    if (const Json* fps = value->Find("fps"); fps && fps->kind != Json::Kind::Null) {
        if (fps->kind != Json::Kind::Number) {
            error = "sprite animation fps must be a finite number in (0, 1000]";
            return false;
        }
        const float narrowed = static_cast<float>(fps->number);
        if (!std::isfinite(narrowed) || narrowed <= 0.0f ||
            narrowed > kMaxSpriteAnimationFps) {
            error = "sprite animation fps must be finite and in (0, 1000]";
            return false;
        }
        out.fps = narrowed;
    }
    auto read_bool = [&](const char* key, bool& target) {
        const Json* field = value->Find(key);
        if (!field || field->kind == Json::Kind::Null) return true;
        if (field->kind != Json::Kind::Bool) {
            error = std::string("sprite animation ") + key + " must be true or false";
            return false;
        }
        target = field->boolean;
        return true;
    };
    if (!read_bool("loop", out.loop) || !read_bool("playing", out.playing)) return false;
    if (extra_fields) {
        *extra_fields = CollectExtraFields(*value, {"frames", "fps", "loop", "playing"});
    }
    has_animation = true;
    return true;
}

bool ValidateDocumentTextObject(const SceneDocumentObject& object, std::string& error) {
    if (!object.has_text) return true;
    Text2D text;
    text.text = object.text.text;
    text.size = object.text.size;
    text.sort_order = object.text.sort_order;
    text.color = object.text.color;
    if (!IsValidText2D(text, error)) return false;
    // Same transform caps as sprites: text shares the 2D overlay path.
    SceneDocumentObject probe = object;
    probe.has_sprite = true;
    probe.sprite.texture = "Assets/text.png";
    probe.sprite.width = 1.0f;
    probe.sprite.height = 1.0f;
    if (!ValidateDocumentSpriteObject(probe, error)) {
        error = "text " + error.substr(error.find(' ') + 1);
        return false;
    }
    return true;
}

bool ReadText(const Json* value, SceneDocumentText& out, bool& has_text,
              std::string& error,
              std::vector<SceneDocumentExtraField>* extra_fields = nullptr) {
    has_text = false;
    out = SceneDocumentText{};
    if (!value || value->kind == Json::Kind::Null) return true;
    if (value->kind != Json::Kind::Object) {
        error = "scene object text must be an object or null";
        return false;
    }
    const Json* text = value->Find("text");
    if (!text || text->kind != Json::Kind::String || text->text.empty()) {
        error = "text text must be a non-empty string";
        return false;
    }
    out.text = text->text;
    if (const Json* size = value->Find("size"); size && size->kind != Json::Kind::Null) {
        if (size->kind != Json::Kind::Number ||
            !std::isfinite(static_cast<float>(size->number)) ||
            static_cast<float>(size->number) <= 0.0f ||
            static_cast<float>(size->number) > kMaxSpriteSize) {
            error = "text size must be finite and in (0, 1000]";
            return false;
        }
        out.size = static_cast<float>(size->number);
    }
    if (const Json* order = value->Find("order"); order && order->kind != Json::Kind::Null) {
        if (order->kind != Json::Kind::Number || !std::isfinite(order->number) ||
            std::floor(order->number) != order->number ||
            order->number < -static_cast<double>(kMaxSpriteOrder) ||
            order->number > static_cast<double>(kMaxSpriteOrder)) {
            error = "text order must be a whole number between -1000000 and 1000000";
            return false;
        }
        out.sort_order = static_cast<std::int32_t>(order->number);
    }
    if (const Json* color = value->Find("color"); color && color->kind != Json::Kind::Null) {
        if (color->kind != Json::Kind::Array ||
            (color->items.size() != 3 && color->items.size() != 4)) {
            error = "text color must be an array of 3 or 4 numbers";
            return false;
        }
        for (std::size_t i = 0; i < color->items.size(); ++i) {
            if (color->items[i].kind != Json::Kind::Number ||
                !std::isfinite(color->items[i].number) ||
                color->items[i].number < 0.0 || color->items[i].number > 1.0) {
                error = "text color values must be finite and in [0, 1]";
                return false;
            }
            out.color[i] = static_cast<float>(color->items[i].number);
        }
    }
    Text2D probe;
    probe.text = out.text; probe.size = out.size;
    probe.sort_order = out.sort_order; probe.color = out.color;
    if (!IsValidText2D(probe, error)) return false;
    if (extra_fields) {
        *extra_fields = CollectExtraFields(*value, {"text", "size", "order", "color"});
    }
    has_text = true;
    return true;
}

std::string EscapeJson(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
                break;
        }
    }
    return out;
}

void WriteVec3(std::ostream& out, const Vec3& v) {
    out << '[' << v.x << ", " << v.y << ", " << v.z << ']';
}


// --- Legacy world-space migration (document version 1/2 -> 3) ---
// Version 3 stores each object's transform in its parent's space (local),
// matching the native Scene, imported-model nodes and the editor viewport
// hierarchy. The editor used to save world-space transforms while the
// native scene read them as local, so a child of a non-origin parent
// shifted in the native view. Version 1/2 documents are therefore
// converted on load: local = inverse(parent world) * child world, which
// keeps every object's world placement exactly as saved. Shear from a
// non-uniformly scaled, rotated parent cannot be represented as
// position/rotation/scale and is approximated, as in other engines.
struct Mat4d { double v[16]{}; };
Mat4d ComposeWorld(const SceneDocumentObject& o) {
    const double sx = std::sin(o.rotation_radians.x), cx = std::cos(o.rotation_radians.x);
    const double sy = std::sin(o.rotation_radians.y), cy = std::cos(o.rotation_radians.y);
    const double sz = std::sin(o.rotation_radians.z), cz = std::cos(o.rotation_radians.z);
    Mat4d m{};
    m.v[0] = cz * cy * o.scale.x;  m.v[1] = sz * cy * o.scale.x;  m.v[2] = -sy * o.scale.x;
    m.v[4] = (cz * sy * sx - sz * cx) * o.scale.y;
    m.v[5] = (sz * sy * sx + cz * cx) * o.scale.y;
    m.v[6] = cy * sx * o.scale.y;
    m.v[8] = (cz * sy * cx + sz * sx) * o.scale.z;
    m.v[9] = (sz * sy * cx - cz * sx) * o.scale.z;
    m.v[10] = cy * cx * o.scale.z;
    m.v[12] = o.position.x; m.v[13] = o.position.y; m.v[14] = o.position.z;
    m.v[15] = 1.0;
    return m;
}
Mat4d Multiply(const Mat4d& a, const Mat4d& b) {
    Mat4d r{};
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row)
            for (int k = 0; k < 4; ++k) r.v[c * 4 + row] += a.v[k * 4 + row] * b.v[c * 4 + k];
    return r;
}
bool InvertAffine(const Mat4d& m, Mat4d& out) {
    const double a = m.v[0], b = m.v[4], c = m.v[8];
    const double d = m.v[1], e = m.v[5], f = m.v[9];
    const double g = m.v[2], h = m.v[6], i = m.v[10];
    const double det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!std::isfinite(det) || std::fabs(det) < 1e-12) return false;
    const double inv = 1.0 / det;
    out = Mat4d{};
    out.v[0] = (e * i - f * h) * inv;  out.v[4] = (c * h - b * i) * inv;
    out.v[8] = (b * f - c * e) * inv;  out.v[1] = (f * g - d * i) * inv;
    out.v[5] = (a * i - c * g) * inv;  out.v[9] = (c * d - a * f) * inv;
    out.v[2] = (d * h - e * g) * inv;  out.v[6] = (b * g - a * h) * inv;
    out.v[10] = (a * e - b * d) * inv;
    out.v[12] = -(out.v[0] * m.v[12] + out.v[4] * m.v[13] + out.v[8] * m.v[14]);
    out.v[13] = -(out.v[1] * m.v[12] + out.v[5] * m.v[13] + out.v[9] * m.v[14]);
    out.v[14] = -(out.v[2] * m.v[12] + out.v[6] * m.v[13] + out.v[10] * m.v[14]);
    out.v[15] = 1.0;
    return true;
}
void DecomposeLocal(const Mat4d& m, SceneDocumentObject& o) {
    o.position = {static_cast<float>(m.v[12]), static_cast<float>(m.v[13]),
                  static_cast<float>(m.v[14])};
    double scale[3];
    double r[3][3]; // r[row][col]
    for (int col = 0; col < 3; ++col) {
        scale[col] = std::sqrt(m.v[col * 4] * m.v[col * 4] +
                               m.v[col * 4 + 1] * m.v[col * 4 + 1] +
                               m.v[col * 4 + 2] * m.v[col * 4 + 2]);
        const double inv = scale[col] > 0 ? 1.0 / scale[col] : 0.0;
        for (int row = 0; row < 3; ++row) r[row][col] = m.v[col * 4 + row] * inv;
    }
    const double det =
        r[0][0] * (r[1][1] * r[2][2] - r[1][2] * r[2][1]) -
        r[0][1] * (r[1][0] * r[2][2] - r[1][2] * r[2][0]) +
        r[0][2] * (r[1][0] * r[2][1] - r[1][1] * r[2][0]);
    if (det < 0) {
        scale[0] = -scale[0];
        for (int row = 0; row < 3; ++row) r[row][0] = -r[row][0];
    }
    o.scale = {static_cast<float>(scale[0]), static_cast<float>(scale[1]),
               static_cast<float>(scale[2])};
    const double sy = std::clamp(-r[2][0], -1.0, 1.0);
    const double y = std::asin(sy);
    double x = 0, z = 0;
    if (std::fabs(std::cos(y)) > 1e-6) {
        x = std::atan2(r[2][1], r[2][2]);
        z = std::atan2(r[1][0], r[0][0]);
    } else {
        x = std::atan2(r[1][1], r[1][2]);
    }
    o.rotation_radians = {static_cast<float>(x), static_cast<float>(y),
                          static_cast<float>(z)};
}
void MigrateWorldTransformsToLocal(SceneDocument& document) {
    std::map<std::uint64_t, std::size_t> by_id;
    for (std::size_t i = 0; i < document.objects.size(); ++i)
        if (document.objects[i].has_id) by_id[document.objects[i].id] = i;
    std::vector<Mat4d> world;
    world.reserve(document.objects.size());
    for (const auto& object : document.objects) world.push_back(ComposeWorld(object));
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        SceneDocumentObject& object = document.objects[i];
        if (!object.has_parent) continue;
        const auto parent = by_id.find(object.parent);
        // Unknown parents and cycles are rejected later at instantiate;
        // leave those transforms untouched here.
        if (parent == by_id.end() || parent->second == i) continue;
        Mat4d inverse;
        if (!InvertAffine(world[parent->second], inverse)) continue;
        DecomposeLocal(Multiply(inverse, world[i]), object);
    }
}

} // namespace

SceneDocumentResult ParseSceneDocument(const std::string& text) {
    SceneDocumentResult result;
    Parser parser{text.data(), text.data() + text.size(), {}};
    Json root;
    if (!parser.Value(root, 0)) {
        result.error = parser.error.empty() ? "invalid scene JSON" : parser.error;
        return result;
    }
    parser.SkipSpace();
    if (parser.p != parser.end) {
        result.error = "trailing data after scene JSON";
        return result;
    }
    if (ReadString(root.Find("format")) != "roe-scene-preview") {
        result.error = "unsupported scene document format";
        return result;
    }
    std::uint64_t version_value = 0;
    const int version_number =
        ReadInteger(root.Find("version"), version_value)
            ? static_cast<int>(version_value)
            : 0;
    if (version_number < 1 || version_number > 3) {
        result.error = "unsupported scene document version";
        return result;
    }
    const Json* objects = root.Find("objects");
    if (!objects || objects->kind != Json::Kind::Array) {
        result.error = "scene document has no objects array";
        return result;
    }
    SceneDocument& document = result.document;
    document.version = version_number;
    document.extra_fields =
        CollectExtraFields(root, {"format", "version", "viewport", "objects"});
    if (const Json* viewport = root.Find("viewport")) {
        if (viewport->kind != Json::Kind::Object) {
            result.error = "scene viewport is malformed";
            return result;
        }
        document.viewport_extra_fields =
            CollectExtraFields(*viewport, {"cameraPosition", "orbitTarget"});
        Vec3 position{}, target{};
        const bool has_position = viewport->Find("cameraPosition") != nullptr;
        const bool has_target = viewport->Find("orbitTarget") != nullptr;
        if ((has_position && !ReadVec3(viewport->Find("cameraPosition"), position)) ||
            (has_target && !ReadVec3(viewport->Find("orbitTarget"), target))) {
            result.error = "scene viewport camera is malformed";
            return result;
        }
        if (has_position && has_target) {
            document.has_camera = true;
            document.camera_position = position;
            document.camera_target = target;
        }
    }
    std::set<std::uint64_t> seen_ids;
    for (const Json& item : objects->items) {
        if (item.kind != Json::Kind::Object) {
            result.error = "scene object is not a JSON object";
            return result;
        }
        SceneDocumentObject object;
        object.name = ReadString(item.Find("name"));
        if (object.name.empty()) object.name = "Entity";
        object.type = ReadString(item.Find("type"));
        object.primitive_type = ReadString(item.Find("primitiveType"));
        object.source = ReadString(item.Find("source"));
        if (!object.source.empty() && !IsPortableReference(object.source)) {
            result.error =
                "scene object source points outside the project: " + object.source;
            return result;
        }
        if (const Json* id = item.Find("id");
            id && id->kind != Json::Kind::Null) {
            if (!ReadInteger(id, object.id)) {
                result.error = "scene object id must be a whole number";
                return result;
            }
            object.has_id = true;
            if (!seen_ids.insert(object.id).second) {
                result.error =
                    "scene document has duplicate object id " + std::to_string(object.id);
                return result;
            }
        }
        if (const Json* parent = item.Find("parent");
            parent && parent->kind != Json::Kind::Null) {
            if (!ReadInteger(parent, object.parent)) {
                result.error = "scene object parent must be a whole number";
                return result;
            }
            object.has_parent = true;
        }
        object.extra_fields = CollectExtraFields(
            item, {"name", "type", "primitiveType", "position", "rotation",
                   "scale", "source", "parent", "id", "material", "physics",
                   "sprite", "spriteAnimation", "text"});
        if (!ReadVec3(item.Find("position"), object.position) ||
            !ReadVec3(item.Find("rotation"), object.rotation_radians) ||
            !ReadVec3(item.Find("scale"), object.scale)) {
            result.error = "scene object transform is malformed";
            return result;
        }
        if (!ReadMaterial(item.Find("material"), object.material, object.has_material,
                          result.error, &object.material_extra_fields)) {
            return result;
        }
        if (!ReadPhysics(item.Find("physics"), object.physics, object.has_physics,
                         result.error, &object.physics_extra_fields)) {
            return result;
        }
        if (!ReadSprite(item.Find("sprite"), object.sprite, object.has_sprite,
                        result.error, &object.sprite_extra_fields)) {
            return result;
        }
        if (!ReadSpriteAnimation(item.Find("spriteAnimation"), object.sprite_animation,
                                 object.has_sprite_animation, result.error,
                                 &object.sprite_animation_extra_fields)) {
            return result;
        }
        if (!ValidateDocumentSpriteObject(object, result.error)) {
            result.error += " on object " + object.name;
            return result;
        }
        if (!ReadText(item.Find("text"), object.text, object.has_text,
                      result.error, &object.text_extra_fields)) {
            return result;
        }
        if (!ValidateDocumentTextObject(object, result.error)) {
            result.error += " on object " + object.name;
            return result;
        }
        document.objects.push_back(std::move(object));
    }
    if (version_number < 3) {
        MigrateWorldTransformsToLocal(document);
        document.version = 3;
    }
    result.success = true;
    return result;
}

SceneDocumentResult LoadSceneDocumentFile(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        SceneDocumentResult result;
        result.error = "could not open scene file: " + path;
        return result;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return ParseSceneDocument(buffer.str());
}

namespace {
bool FiniteVec3(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
void WriteExtraFields(std::ostream& stream,
                      const std::vector<SceneDocumentExtraField>& extras,
                      const char* indent, bool& first) {
    for (const auto& extra : extras) {
        if (!first) stream << ",\n";
        first = false;
        stream << indent << '"' << EscapeJson(extra.key) << "\": " << extra.json_value;
    }
}
} // namespace

bool SerializeSceneDocument(const SceneDocument& document, std::string& out,
                            std::string& error) {
    // Never write a document this reader would reject or that contains
    // invalid JSON numbers: non-finite transforms, duplicate ids and
    // references escaping the project are refused up front.
    if (document.has_camera &&
        (!FiniteVec3(document.camera_position) || !FiniteVec3(document.camera_target))) {
        error = "scene camera values must be finite";
        return false;
    }
    {
        std::set<std::uint64_t> seen_ids;
        for (const auto& obj : document.objects) {
            if (!FiniteVec3(obj.position) || !FiniteVec3(obj.rotation_radians) ||
                !FiniteVec3(obj.scale)) {
                error = "scene object transform values must be finite on object " + obj.name;
                return false;
            }
            if (obj.has_id && !seen_ids.insert(obj.id).second) {
                error = "scene document has duplicate object id " + std::to_string(obj.id);
                return false;
            }
            if (!obj.source.empty() && !IsPortableReference(obj.source)) {
                error = "scene object source points outside the project: " + obj.source;
                return false;
            }
            if (obj.has_physics) {
                std::string physics_error;
                if (!IsValidDocumentPhysics(obj.physics, physics_error)) {
                    error = physics_error + " on object " + obj.name;
                    return false;
                }
            }
            if (obj.has_material && !obj.material.base_color_texture.empty()) {
                std::string ref_error;
                if (!IsPortableTextureReference(obj.material.base_color_texture,
                                                ref_error)) {
                    error = "material baseColorTexture " + ref_error;
                    return false;
                }
            }
            if (obj.has_sprite || obj.has_sprite_animation) {
                std::string sprite_error;
                if (!ValidateDocumentSpriteObject(obj, sprite_error)) {
                    error = sprite_error + " on object " + obj.name;
                    return false;
                }
            }
            if (obj.has_text) {
                std::string text_error;
                if (!ValidateDocumentTextObject(obj, text_error)) {
                    error = text_error + " on object " + obj.name;
                    return false;
                }
            }
        }
    }
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(9);
    // Always write version 3: transforms are parent-local there (and
    // material is included). Older readers reject version 3 instead of
    // silently misreading local transforms as world-space.
    const int version = 3;
    stream << "{\n"
           << "  \"format\": \"roe-scene-preview\",\n"
           << "  \"version\": " << version << ",\n";
    if (document.has_camera || !document.viewport_extra_fields.empty()) {
        stream << "  \"viewport\": {\n";
        bool first = true;
        if (document.has_camera) {
            stream << "    \"cameraPosition\": ";
            WriteVec3(stream, document.camera_position);
            stream << ",\n    \"orbitTarget\": ";
            WriteVec3(stream, document.camera_target);
            first = false;
        }
        WriteExtraFields(stream, document.viewport_extra_fields, "    ", first);
        stream << "\n  },\n";
    }
    {
        bool first = true;
        // Unknown top-level fields ride along after version/viewport.
        std::ostringstream extras;
        WriteExtraFields(extras, document.extra_fields, "  ", first);
        if (!first) stream << extras.str() << ",\n";
    }
    stream << "  \"objects\": [";
    if (!document.objects.empty()) stream << '\n';
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        const SceneDocumentObject& obj = document.objects[i];
        if (obj.has_material && !IsValidMaterialColor(obj.material.base_color)) {
            error = "material baseColor values must be finite and in [0, 1] on object " + obj.name;
            return false;
        }
        if (obj.has_material && !IsValidMaterialRoughness(obj.material.roughness)) {
            error = "material roughness must be finite and in [0, 1] on object " + obj.name;
            return false;
        }
        stream << "    {\n"
               << "      \"name\": \"" << EscapeJson(obj.name.empty() ? "Entity" : obj.name)
               << "\",\n"
               << "      \"type\": \"" << EscapeJson(obj.type) << "\",\n"
               << "      \"primitiveType\": ";
        if (obj.primitive_type.empty()) stream << "null";
        else stream << '"' << EscapeJson(obj.primitive_type) << '"';
        stream << ",\n      \"position\": ";
        WriteVec3(stream, obj.position);
        stream << ",\n      \"rotation\": ";
        WriteVec3(stream, obj.rotation_radians);
        stream << ",\n      \"scale\": ";
        WriteVec3(stream, obj.scale);
        stream << ",\n      \"source\": ";
        if (obj.source.empty()) stream << "null";
        else stream << '"' << EscapeJson(obj.source) << '"';
        stream << ",\n      \"parent\": ";
        if (obj.has_parent) stream << obj.parent;
        else stream << "null";
        stream << ",\n      \"id\": ";
        if (obj.has_id) stream << obj.id;
        else stream << "null";
        if (obj.has_material) {
            const auto& c = obj.material.base_color;
            stream << ",\n      \"material\": {\n"
                   << "        \"baseColor\": [" << c[0] << ", " << c[1] << ", " << c[2] << ", "
                   << c[3] << "],\n"
                   << "        \"baseColorTexture\": ";
            if (obj.material.base_color_texture.empty()) stream << "null";
            else stream << '"' << EscapeJson(obj.material.base_color_texture) << '"';
            stream << ",\n        \"roughness\": " << obj.material.roughness;
            bool material_first = false;
            WriteExtraFields(stream, obj.material_extra_fields, "        ",
                             material_first);
            stream << "\n      }";
        }
        if (obj.has_physics) {
            const SceneDocumentPhysics& p = obj.physics;
            stream << ",\n      \"physics\": {\n"
                   << "        \"static\": " << (p.is_static ? "true" : "false")
                   << ",\n        \"mass\": " << p.mass
                   << ",\n        \"restitution\": " << p.restitution
                   << ",\n        \"friction\": " << p.friction
                   << ",\n        \"velocity\": ";
            WriteVec3(stream, p.velocity);
            stream << ",\n        \"useGravity\": " << (p.use_gravity ? "true" : "false")
                   << ",\n        \"plane2d\": " << (p.plane2d ? "true" : "false")
                   << ",\n        \"shape\": \"" << EscapeJson(p.shape) << "\""
                   << ",\n        \"halfExtents\": ";
            WriteVec3(stream, p.half_extents);
            stream << ",\n        \"radius\": " << p.radius
                   << ",\n        \"offset\": ";
            WriteVec3(stream, p.offset);
            bool physics_first = false;
            WriteExtraFields(stream, obj.physics_extra_fields, "        ",
                             physics_first);
            stream << "\n      }";
        }
        if (obj.has_sprite) {
            stream << ",\n      \"sprite\": {\n"
                   << "        \"texture\": \"" << EscapeJson(obj.sprite.texture)
                   << "\",\n        \"size\": [" << obj.sprite.width << ", "
                   << obj.sprite.height << "],\n"
                   << "        \"order\": " << obj.sprite.sort_order;
            bool sprite_first = false;
            WriteExtraFields(stream, obj.sprite_extra_fields, "        ",
                             sprite_first);
            stream << "\n      }";
        }
        if (obj.has_sprite_animation) {
            stream << ",\n      \"spriteAnimation\": {\n"
                   << "        \"frames\": [";
            for (std::size_t f = 0; f < obj.sprite_animation.frames.size(); ++f) {
                if (f) stream << ", ";
                stream << '"' << EscapeJson(obj.sprite_animation.frames[f]) << '"';
            }
            stream << "],\n        \"fps\": " << obj.sprite_animation.fps
                   << ",\n        \"loop\": "
                   << (obj.sprite_animation.loop ? "true" : "false")
                   << ",\n        \"playing\": "
                   << (obj.sprite_animation.playing ? "true" : "false");
            bool animation_first = false;
            WriteExtraFields(stream, obj.sprite_animation_extra_fields, "        ",
                             animation_first);
            stream << "\n      }";
        }
        if (obj.has_text) {
            const auto& c = obj.text.color;
            stream << ",\n      \"text\": {\n"
                   << "        \"text\": \"" << EscapeJson(obj.text.text)
                   << "\",\n        \"size\": " << obj.text.size
                   << ",\n        \"order\": " << obj.text.sort_order
                   << ",\n        \"color\": [" << c[0] << ", " << c[1] << ", "
                   << c[2] << ", " << c[3] << "]";
            bool text_first = false;
            WriteExtraFields(stream, obj.text_extra_fields, "        ",
                             text_first);
            stream << "\n      }";
        }
        {
            bool object_first = false;
            WriteExtraFields(stream, obj.extra_fields, "      ", object_first);
        }
        stream << "\n    }";
        if (i + 1 < document.objects.size()) stream << ',';
        stream << '\n';
    }
    if (!document.objects.empty()) stream << "  ";
    stream << "]\n}\n";
    out = stream.str();
    error.clear();
    return true;
}

bool WriteTextFileAtomically(const std::string& path, const std::string& content,
                             std::string& error) {
    namespace fs = std::filesystem;
    static std::atomic<unsigned long long> counter{0};
    const long long pid =
#ifdef _WIN32
        static_cast<long long>(_getpid());
#else
        static_cast<long long>(getpid());
#endif
    const fs::path target(path);
    {
        // Writing through a symlink would replace a file outside the
        // project; refuse instead of following it.
        std::error_code link_ec;
        if (fs::is_symlink(target, link_ec)) {
            error = "refusing to write through a symbolic link: " + path;
            return false;
        }
    }
    const fs::path temp = target.parent_path() /
        (target.filename().string() + ".tmp-" + std::to_string(pid) + "-" +
         std::to_string(counter.fetch_add(1)));
    {
        std::ofstream output(temp, std::ios::binary | std::ios::trunc);
        if (!output) {
            error = "could not write file: " + path;
            return false;
        }
        output << content;
        output.flush();
        if (!output) {
            error = "failed while writing file: " + path;
            std::error_code ec;
            fs::remove(temp, ec);
            return false;
        }
        output.close();
        if (!output) {
            error = "failed while closing file: " + path;
            std::error_code ec;
            fs::remove(temp, ec);
            return false;
        }
    }
    std::error_code ec;
#ifdef _WIN32
    // std::filesystem::rename does not replace an existing file on
    // Windows, so swap through a backup name and restore on failure.
    const fs::path backup = target.parent_path() /
        (target.filename().string() + ".bak-" + std::to_string(pid) + "-" +
         std::to_string(counter.fetch_add(1)));
    const bool had_target = fs::exists(target, ec);
    if (had_target) {
        fs::rename(target, backup, ec);
        if (ec) {
            error = "could not replace file: " + path;
            std::error_code remove_ec;
            fs::remove(temp, remove_ec);
            return false;
        }
    }
    fs::rename(temp, target, ec);
    if (ec) {
        if (had_target) {
            std::error_code restore_ec;
            fs::rename(backup, target, restore_ec);
        }
        error = "could not replace file: " + path;
        std::error_code remove_ec;
        fs::remove(temp, remove_ec);
        return false;
    }
    if (had_target) {
        std::error_code remove_ec;
        fs::remove(backup, remove_ec);
    }
#else
    fs::rename(temp, target, ec);
    if (ec) {
        error = "could not replace file: " + path;
        std::error_code remove_ec;
        fs::remove(temp, remove_ec);
        return false;
    }
#endif
    error.clear();
    return true;
}

bool SaveSceneDocumentFile(const std::string& path, const SceneDocument& document,
                           std::string& error) {
    std::string text;
    if (!SerializeSceneDocument(document, text, error)) return false;
    if (!WriteTextFileAtomically(path, text, error)) {
        error = "could not save scene file: " + path + " (" + error + ")";
        return false;
    }
    error.clear();
    return true;
}

std::vector<Entity> InstantiateSceneDocument(Scene& scene, const SceneDocument& document,
                                             std::string& error) {
    constexpr float kRadiansToDegrees = 57.29577951308232f;
    std::vector<Entity> entities;
    entities.reserve(document.objects.size());
    std::map<std::uint64_t, std::size_t> by_id;
    // A failed instantiation must leave the scene as it was: retries
    // would otherwise accumulate ghost entities.
    const auto cleanup = [&scene, &entities]() {
        for (auto it = entities.rbegin(); it != entities.rend(); ++it) {
            scene.DestroyEntity(*it);
        }
        entities.clear();
    };
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        const SceneDocumentObject& object = document.objects[i];
        Entity entity = scene.CreateEntity(object.name.c_str());
        if (Transform* transform = entity.LocalTransform()) {
            transform->position = object.position;
            transform->rotation = {object.rotation_radians.x * kRadiansToDegrees,
                                   object.rotation_radians.y * kRadiansToDegrees,
                                   object.rotation_radians.z * kRadiansToDegrees};
            transform->scale = object.scale;
        }
        entities.push_back(entity);
        if (object.has_material) {
            if (!IsValidMaterialColor(object.material.base_color)) {
                error = "invalid material baseColor on object " + object.name;
                cleanup();
                return {};
            }
            if (!IsValidMaterialRoughness(object.material.roughness)) {
                error = "invalid material roughness on object " + object.name;
                cleanup();
                return {};
            }
            entity.AddComponent<Material>(object.material);
        }
        if (object.has_sprite || object.has_sprite_animation) {
            std::string sprite_error;
            if (!ValidateDocumentSpriteObject(object, sprite_error)) {
                error = sprite_error + " on object " + object.name;
                cleanup();
                return {};
            }
            if (object.has_sprite) {
                Sprite2D sprite;
                sprite.texture = object.sprite.texture;
                sprite.width = object.sprite.width;
                sprite.height = object.sprite.height;
                sprite.sort_order = object.sprite.sort_order;
                entity.AddComponent<Sprite2D>(sprite);
            }
            if (object.has_sprite_animation) {
                SpriteAnimation animation;
                animation.frames = object.sprite_animation.frames;
                animation.fps = object.sprite_animation.fps;
                animation.loop = object.sprite_animation.loop;
                animation.playing = object.sprite_animation.playing;
                entity.AddComponent<SpriteAnimation>(animation);
            }
        }
        if (object.has_text) {
            std::string text_error;
            if (!ValidateDocumentTextObject(object, text_error)) {
                error = text_error + " on object " + object.name;
                cleanup();
                return {};
            }
            Text2D text;
            text.text = object.text.text;
            text.size = object.text.size;
            text.sort_order = object.text.sort_order;
            text.color = object.text.color;
            entity.AddComponent<Text2D>(text);
        }
        if (object.has_id) by_id[object.id] = i;
    }
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        const SceneDocumentObject& object = document.objects[i];
        if (!object.has_parent) continue;
        const auto parent = by_id.find(object.parent);
        if (parent == by_id.end()) {
            error = "scene object references unknown parent id " +
                    std::to_string(object.parent);
            cleanup();
            return {};
        }
        if (!entities[i].SetParent(entities[parent->second])) {
            error = "scene hierarchy contains a cycle at object " + object.name;
            cleanup();
            return {};
        }
    }
    error.clear();
    return entities;
}

} // namespace roe
