#include "roe_scene_document.h"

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

bool ReadMaterial(const Json* value, Material& out, bool& has_material, std::string& error) {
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
        out.base_color_texture = texture->text;
    }
    has_material = true;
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
        if (!ReadMaterial(item.Find("material"), object.material, object.has_material,
                          result.error)) {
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

bool SerializeSceneDocument(const SceneDocument& document, std::string& out,
                            std::string& error) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(9);
    // Material is a version 2 field: never write it into a version 1
    // document, where older readers would silently drop it.
    bool has_material = false;
    for (const auto& obj : document.objects) has_material = has_material || obj.has_material;
    const int version = document.version == 1 && !has_material ? 1 : 2;
    stream << "{\n"
           << "  \"format\": \"roe-scene-preview\",\n"
           << "  \"version\": " << version << ",\n";
    if (document.has_camera) {
        stream << "  \"viewport\": {\n"
               << "    \"cameraPosition\": ";
        WriteVec3(stream, document.camera_position);
        stream << ",\n    \"orbitTarget\": ";
        WriteVec3(stream, document.camera_target);
        stream << "\n  },\n";
    }
    stream << "  \"objects\": [";
    if (!document.objects.empty()) stream << '\n';
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        const SceneDocumentObject& obj = document.objects[i];
        if (obj.has_material && !IsValidMaterialColor(obj.material.base_color)) {
            error = "material baseColor values must be finite and in [0, 1] on object " + obj.name;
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
            stream << "\n      }";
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
        if (object.has_material) {
            if (!IsValidMaterialColor(object.material.base_color)) {
                error = "invalid material baseColor on object " + object.name;
                return {};
            }
            entity.AddComponent<Material>(object.material);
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
