#include "roe_scene_document.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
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
        *parts[i] = static_cast<float>(value->items[i].number);
    }
    return true;
}

std::string ReadString(const Json* value) {
    return value && value->kind == Json::Kind::String ? value->text : std::string{};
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
    const Json* version = root.Find("version");
    const int version_number =
        version && version->kind == Json::Kind::Number ? static_cast<int>(version->number) : 0;
    if (version_number != 1 && version_number != 2) {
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
    if (const Json* viewport = root.Find("viewport")) {
        Vec3 position{}, target{};
        if (ReadVec3(viewport->Find("cameraPosition"), position) &&
            ReadVec3(viewport->Find("orbitTarget"), target) &&
            viewport->Find("cameraPosition") && viewport->Find("orbitTarget")) {
            document.has_camera = true;
            document.camera_position = position;
            document.camera_target = target;
        }
    }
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
        if (const Json* id = item.Find("id");
            id && id->kind == Json::Kind::Number && id->number >= 0) {
            object.id = static_cast<std::uint64_t>(id->number);
            object.has_id = true;
        }
        if (const Json* parent = item.Find("parent");
            parent && parent->kind == Json::Kind::Number && parent->number >= 0) {
            object.parent = static_cast<std::uint64_t>(parent->number);
            object.has_parent = true;
        }
        if (!ReadVec3(item.Find("position"), object.position) ||
            !ReadVec3(item.Find("rotation"), object.rotation_radians) ||
            !ReadVec3(item.Find("scale"), object.scale)) {
            result.error = "scene object transform is malformed";
            return result;
        }
        document.objects.push_back(std::move(object));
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

std::vector<Entity> InstantiateSceneDocument(Scene& scene, const SceneDocument& document,
                                             std::string& error) {
    constexpr float kRadiansToDegrees = 57.29577951308232f;
    std::vector<Entity> entities;
    entities.reserve(document.objects.size());
    std::map<std::uint64_t, std::size_t> by_id;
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
        if (object.has_id) by_id[object.id] = i;
        entities.push_back(entity);
    }
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        const SceneDocumentObject& object = document.objects[i];
        if (!object.has_parent) continue;
        const auto parent = by_id.find(object.parent);
        if (parent == by_id.end()) {
            error = "scene object references unknown parent id " +
                    std::to_string(object.parent);
            return {};
        }
        if (!entities[i].SetParent(entities[parent->second])) {
            error = "scene hierarchy contains a cycle at object " + object.name;
            return {};
        }
    }
    error.clear();
    return entities;
}

} // namespace roe
