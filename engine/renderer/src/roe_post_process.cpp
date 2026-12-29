#include "roe_post_process.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <locale>
#include <sstream>
#include <vector>

namespace roe {
namespace {

bool Finite(float v) noexcept { return std::isfinite(v); }

// Minimal JSON reader for the settings object. The format is small and owned
// by this module, matching the scene document's in-house parser approach.
struct Json {
    enum class Kind { Null, Bool, Number, String, Array, Object } kind = Kind::Null;
    bool boolean = false;
    double number = 0.0;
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
                        if (end - p < 4) return Fail("bad JSON escape");
                        for (int i = 0; i < 4; ++i) {
                            const char h = *p++;
                            if (!((h >= '0' && h <= '9') ||
                                  (h >= 'a' && h <= 'f') ||
                                  (h >= 'A' && h <= 'F')))
                                return Fail("bad JSON escape");
                        }
                        out += '?';
                        break;
                    }
                    default: return Fail("bad JSON escape");
                }
            } else {
                out += c;
            }
        }
        if (p >= end) return Fail("unterminated JSON string");
        ++p;
        return true;
    }
    bool Value(Json& out, int depth) {
        if (depth > 32) return Fail("JSON nesting too deep");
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

bool ReadBool(const Json* value, bool& out, const char* name, std::string& error) {
    if (!value) return true; // absent keeps the default
    if (value->kind != Json::Kind::Bool) {
        error = std::string("post-process ") + name + " must be a boolean";
        return false;
    }
    out = value->boolean;
    return true;
}

bool ReadFloat(const Json* value, float& out, const char* name, std::string& error) {
    if (!value) return true;
    if (value->kind != Json::Kind::Number) {
        error = std::string("post-process ") + name + " must be a number";
        return false;
    }
    const float narrowed = static_cast<float>(value->number);
    if (!std::isfinite(narrowed)) {
        error = std::string("post-process ") + name + " must be finite";
        return false;
    }
    out = narrowed;
    return true;
}

bool ReadInt(const Json* value, int& out, const char* name, std::string& error) {
    if (!value) return true;
    if (value->kind != Json::Kind::Number || !std::isfinite(value->number) ||
        std::floor(value->number) != value->number || value->number < -100000.0 ||
        value->number > 100000.0) {
        error = std::string("post-process ") + name + " must be an integer";
        return false;
    }
    out = static_cast<int>(value->number);
    return true;
}

std::string FormatFloat(float v) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream.precision(9);
    stream << v;
    return stream.str();
}

} // namespace

PostProcessSettings DefaultPostProcessSettings(RuntimeProfile profile) noexcept {
    PostProcessSettings settings{};
    if (profile == RuntimeProfile::Recommended) {
        settings.bloom.enabled = true;
        settings.bloom.intensity = 0.7f;
        settings.bloom.threshold = 0.75f;
        settings.bloom.radius = 6.0f;
        // Height fog stays off in Recommended: volumetric fog replaces it,
        // so the two fogs never stack (double fog). Values remain as the
        // starting point if a caller explicitly enables height fog instead.
        settings.height_fog.enabled = false;
        settings.height_fog.color = {0.62f, 0.70f, 0.80f};
        settings.height_fog.density = 0.015f;
        settings.height_fog.height_falloff = 0.35f;
        settings.height_fog.base_height = 0.0f;
        settings.height_fog.start_distance = 5.0f;
        settings.height_fog.max_opacity = 0.8f;
        // Volumetric fog on with conservative values: visible air and light
        // shafts, capped so the frame is not washed white.
        settings.volumetric_fog.enabled = true;
        settings.volumetric_fog.color = {0.62f, 0.70f, 0.80f};
        settings.volumetric_fog.density = 0.02f;
        settings.volumetric_fog.height_falloff = 0.35f;
        settings.volumetric_fog.base_height = 0.0f;
        settings.volumetric_fog.anisotropy = 0.6f;
        settings.volumetric_fog.intensity = 0.35f;
        settings.volumetric_fog.start_distance = 2.0f;
        settings.volumetric_fog.max_distance = 80.0f;
        settings.volumetric_fog.max_opacity = 0.75f;
        settings.volumetric_fog.steps = 16;
        settings.volumetric_fog.light_direction = {0.4f, 0.8f, 0.3f};
        // Shadow occlusion on: shafts break behind geometry. Strength
        // below 1 keeps a little ambient inscatter in shadowed air.
        settings.volumetric_fog.shadow_strength = 0.85f;
        settings.volumetric_fog.shadow_length = 12.0f;
        settings.volumetric_fog.shadow_steps = 6;
        settings.volumetric_fog.shadow_bias = 0.25f;
        settings.gtao.enabled = true;
        settings.gtao.radius = 0.5f;
        settings.gtao.intensity = 1.0f;
        settings.gtao.bias = 0.02f;
        settings.gtao.samples = 8;
        settings.contact_shadow.enabled = true;
        settings.contact_shadow.strength = 0.6f;
        settings.contact_shadow.length = 0.35f;
        settings.contact_shadow.thickness = 0.08f;
        settings.contact_shadow.bias = 0.02f;
        settings.contact_shadow.direction = {0.4f, 0.8f, 0.3f};
    } else {
        // Fast Test is the minimum-spec baseline: bloom, GTAO and contact
        // shadows stay off.
        settings.bloom.enabled = false;
        settings.height_fog.enabled = false;
        settings.volumetric_fog.enabled = false;
        settings.gtao.enabled = false;
        settings.contact_shadow.enabled = false;
    }
    return settings;
}

bool ValidatePostProcessSettings(const PostProcessSettings& settings,
                                 std::string* error) noexcept {
    auto fail = [&](const char* message) {
        if (error) *error = message;
        return false;
    };
    const BloomSettings& b = settings.bloom;
    if (!Finite(b.intensity) || b.intensity < 0.0f || b.intensity > 4.0f)
        return fail("bloom intensity must be finite and in [0, 4]");
    if (!Finite(b.threshold) || b.threshold < 0.0f || b.threshold > 1.0f)
        return fail("bloom threshold must be finite and in [0, 1]");
    if (!Finite(b.radius) || b.radius < 0.0f || b.radius > 16.0f)
        return fail("bloom radius must be finite and in [0, 16]");
    const HeightFogSettings& f = settings.height_fog;
    for (float channel : f.color) {
        if (!Finite(channel) || channel < 0.0f || channel > 1.0f)
            return fail("height fog color channels must be finite and in [0, 1]");
    }
    if (!Finite(f.density) || f.density < 0.0f || f.density > 1.0f)
        return fail("height fog density must be finite and in [0, 1]");
    if (!Finite(f.height_falloff) || f.height_falloff < 0.0f || f.height_falloff > 10.0f)
        return fail("height fog height falloff must be finite and in [0, 10]");
    if (!Finite(f.base_height) || f.base_height < -10000.0f || f.base_height > 10000.0f)
        return fail("height fog base height must be finite and in [-10000, 10000]");
    if (!Finite(f.start_distance) || f.start_distance < 0.0f || f.start_distance > 100000.0f)
        return fail("height fog start distance must be finite and in [0, 100000]");
    if (!Finite(f.max_opacity) || f.max_opacity < 0.0f || f.max_opacity > 1.0f)
        return fail("height fog max opacity must be finite and in [0, 1]");
    const VolumetricFogSettings& v = settings.volumetric_fog;
    for (float channel : v.color) {
        if (!Finite(channel) || channel < 0.0f || channel > 1.0f)
            return fail("volumetric fog color channels must be finite and in [0, 1]");
    }
    if (!Finite(v.density) || v.density < 0.0f || v.density > 1.0f)
        return fail("volumetric fog density must be finite and in [0, 1]");
    if (!Finite(v.height_falloff) || v.height_falloff < 0.0f || v.height_falloff > 10.0f)
        return fail("volumetric fog height falloff must be finite and in [0, 10]");
    if (!Finite(v.base_height) || v.base_height < -10000.0f || v.base_height > 10000.0f)
        return fail("volumetric fog base height must be finite and in [-10000, 10000]");
    if (!Finite(v.anisotropy) || v.anisotropy < -0.9f || v.anisotropy > 0.9f)
        return fail("volumetric fog anisotropy must be finite and in [-0.9, 0.9]");
    if (!Finite(v.intensity) || v.intensity < 0.0f || v.intensity > 4.0f)
        return fail("volumetric fog intensity must be finite and in [0, 4]");
    if (!Finite(v.start_distance) || v.start_distance < 0.0f || v.start_distance > 100000.0f)
        return fail("volumetric fog start distance must be finite and in [0, 100000]");
    if (!Finite(v.max_distance) || v.max_distance < 1.0f || v.max_distance > 100000.0f)
        return fail("volumetric fog max distance must be finite and in [1, 100000]");
    if (!Finite(v.max_opacity) || v.max_opacity < 0.0f || v.max_opacity > 1.0f)
        return fail("volumetric fog max opacity must be finite and in [0, 1]");
    if (v.steps < 4 || v.steps > 32)
        return fail("volumetric fog steps must be in [4, 32]");
    double light_length_sq = 0.0;
    for (float channel : v.light_direction) {
        if (!Finite(channel) || channel < -1.0f || channel > 1.0f)
            return fail("volumetric fog light direction channels must be finite and in [-1, 1]");
        light_length_sq += static_cast<double>(channel) * channel;
    }
    if (light_length_sq <= 1e-6)
        return fail("volumetric fog light direction must be non-zero");
    if (!Finite(v.shadow_strength) || v.shadow_strength < 0.0f ||
        v.shadow_strength > 1.0f)
        return fail("volumetric fog shadow strength must be finite and in [0, 1]");
    if (!Finite(v.shadow_length) || v.shadow_length < 0.0f ||
        v.shadow_length > 1000.0f)
        return fail("volumetric fog shadow length must be finite and in [0, 1000]");
    if (v.shadow_steps < 1 || v.shadow_steps > 16)
        return fail("volumetric fog shadow steps must be in [1, 16]");
    if (!Finite(v.shadow_bias) || v.shadow_bias < 0.0f || v.shadow_bias > 4.0f)
        return fail("volumetric fog shadow bias must be finite and in [0, 4]");
    const GtaoSettings& g = settings.gtao;
    if (!Finite(g.radius) || g.radius < 0.01f || g.radius > 10.0f)
        return fail("GTAO radius must be finite and in [0.01, 10]");
    if (!Finite(g.intensity) || g.intensity < 0.0f || g.intensity > 4.0f)
        return fail("GTAO intensity must be finite and in [0, 4]");
    if (!Finite(g.bias) || g.bias < 0.0f || g.bias > 0.5f)
        return fail("GTAO bias must be finite and in [0, 0.5]");
    if (g.samples < 1 || g.samples > 32)
        return fail("GTAO samples must be in [1, 32]");
    const ContactShadowSettings& c = settings.contact_shadow;
    if (!Finite(c.strength) || c.strength < 0.0f || c.strength > 1.0f)
        return fail("contact shadow strength must be finite and in [0, 1]");
    if (!Finite(c.length) || c.length < 0.0f || c.length > 4.0f)
        return fail("contact shadow length must be finite and in [0, 4]");
    if (!Finite(c.thickness) || c.thickness < 0.0f || c.thickness > 1.0f)
        return fail("contact shadow thickness must be finite and in [0, 1]");
    if (!Finite(c.bias) || c.bias < 0.0f || c.bias > 1.0f)
        return fail("contact shadow bias must be finite and in [0, 1]");
    double direction_length_sq = 0.0;
    for (float channel : c.direction) {
        if (!Finite(channel) || channel < -1.0f || channel > 1.0f)
            return fail("contact shadow direction channels must be finite and in [-1, 1]");
        direction_length_sq += static_cast<double>(channel) * channel;
    }
    if (direction_length_sq <= 1e-6)
        return fail("contact shadow direction must be non-zero");
    if (error) error->clear();
    return true;
}

bool ResolvePostProcessSettings(const PostProcessSettings& requested,
                                RuntimeProfile profile,
                                PostProcessSettings& resolved,
                                std::string* error) noexcept {
    std::string validation_error;
    if (!ValidatePostProcessSettings(requested, &validation_error)) {
        if (error) *error = validation_error;
        return false;
    }
    resolved = requested;
    if (profile == RuntimeProfile::FastTest) {
        resolved.bloom.enabled = false;
        resolved.volumetric_fog.enabled = false;
        resolved.gtao.enabled = false;
        resolved.contact_shadow.enabled = false;
    }
    if (error) error->clear();
    return true;
}

bool SerializePostProcessSettings(const PostProcessSettings& settings,
                                  std::string& out,
                                  std::string* error) {
    std::string validation_error;
    if (!ValidatePostProcessSettings(settings, &validation_error)) {
        if (error) *error = validation_error;
        return false;
    }
    const BloomSettings& b = settings.bloom;
    const HeightFogSettings& f = settings.height_fog;
    out.clear();
    out += "{\n";
    out += "  \"bloom\": {\"enabled\": ";
    out += b.enabled ? "true" : "false";
    out += ", \"intensity\": " + FormatFloat(b.intensity);
    out += ", \"threshold\": " + FormatFloat(b.threshold);
    out += ", \"radius\": " + FormatFloat(b.radius) + "},\n";
    out += "  \"heightFog\": {\"enabled\": ";
    out += f.enabled ? "true" : "false";
    out += ", \"color\": [" + FormatFloat(f.color[0]) + ", " +
           FormatFloat(f.color[1]) + ", " + FormatFloat(f.color[2]) + "]";
    out += ", \"density\": " + FormatFloat(f.density);
    out += ", \"heightFalloff\": " + FormatFloat(f.height_falloff);
    out += ", \"baseHeight\": " + FormatFloat(f.base_height);
    out += ", \"startDistance\": " + FormatFloat(f.start_distance);
    out += ", \"maxOpacity\": " + FormatFloat(f.max_opacity);
    out += "},\n";
    const VolumetricFogSettings& v = settings.volumetric_fog;
    out += "  \"volumetricFog\": {\"enabled\": ";
    out += v.enabled ? "true" : "false";
    out += ", \"color\": [" + FormatFloat(v.color[0]) + ", " +
           FormatFloat(v.color[1]) + ", " + FormatFloat(v.color[2]) + "]";
    out += ", \"density\": " + FormatFloat(v.density);
    out += ", \"heightFalloff\": " + FormatFloat(v.height_falloff);
    out += ", \"baseHeight\": " + FormatFloat(v.base_height);
    out += ", \"anisotropy\": " + FormatFloat(v.anisotropy);
    out += ", \"intensity\": " + FormatFloat(v.intensity);
    out += ", \"startDistance\": " + FormatFloat(v.start_distance);
    out += ", \"maxDistance\": " + FormatFloat(v.max_distance);
    out += ", \"maxOpacity\": " + FormatFloat(v.max_opacity);
    out += ", \"steps\": " + std::to_string(v.steps);
    out += ", \"lightDirection\": [" + FormatFloat(v.light_direction[0]) + ", " +
           FormatFloat(v.light_direction[1]) + ", " +
           FormatFloat(v.light_direction[2]) + "]";
    out += ", \"shadowStrength\": " + FormatFloat(v.shadow_strength);
    out += ", \"shadowLength\": " + FormatFloat(v.shadow_length);
    out += ", \"shadowSteps\": " + std::to_string(v.shadow_steps);
    out += ", \"shadowBias\": " + FormatFloat(v.shadow_bias) + "},\n";
    const GtaoSettings& g = settings.gtao;
    out += "  \"gtao\": {\"enabled\": ";
    out += g.enabled ? "true" : "false";
    out += ", \"radius\": " + FormatFloat(g.radius);
    out += ", \"intensity\": " + FormatFloat(g.intensity);
    out += ", \"bias\": " + FormatFloat(g.bias);
    out += ", \"samples\": " + std::to_string(g.samples);
    out += "},\n";
    const ContactShadowSettings& c = settings.contact_shadow;
    out += "  \"contactShadows\": {\"enabled\": ";
    out += c.enabled ? "true" : "false";
    out += ", \"strength\": " + FormatFloat(c.strength);
    out += ", \"length\": " + FormatFloat(c.length);
    out += ", \"thickness\": " + FormatFloat(c.thickness);
    out += ", \"bias\": " + FormatFloat(c.bias);
    out += ", \"direction\": [" + FormatFloat(c.direction[0]) + ", " +
           FormatFloat(c.direction[1]) + ", " + FormatFloat(c.direction[2]) + "]}\n";
    out += "}\n";
    if (error) error->clear();
    return true;
}

bool ParsePostProcessSettings(const std::string& text,
                              PostProcessSettings& out,
                              std::string* error) {
    Parser parser{text.data(), text.data() + text.size(), {}};
    Json root;
    if (!parser.Value(root, 0)) {
        if (error) *error = "invalid post-process settings JSON: " + parser.error;
        return false;
    }
    parser.SkipSpace();
    if (parser.p != parser.end) {
        if (error) *error = "invalid post-process settings JSON: trailing data";
        return false;
    }
    if (root.kind != Json::Kind::Object) {
        if (error) *error = "post-process settings must be a JSON object";
        return false;
    }
    PostProcessSettings parsed{};
    std::string read_error;
    if (const Json* bloom = root.Find("bloom")) {
        if (bloom->kind != Json::Kind::Object && bloom->kind != Json::Kind::Null) {
            if (error) *error = "post-process bloom must be an object";
            return false;
        }
        if (bloom->kind == Json::Kind::Object) {
            if (!ReadBool(bloom->Find("enabled"), parsed.bloom.enabled, "bloom.enabled", read_error) ||
                !ReadFloat(bloom->Find("intensity"), parsed.bloom.intensity, "bloom.intensity", read_error) ||
                !ReadFloat(bloom->Find("threshold"), parsed.bloom.threshold, "bloom.threshold", read_error) ||
                !ReadFloat(bloom->Find("radius"), parsed.bloom.radius, "bloom.radius", read_error)) {
                if (error) *error = read_error;
                return false;
            }
        }
    }
    if (const Json* fog = root.Find("heightFog")) {
        if (fog->kind != Json::Kind::Object && fog->kind != Json::Kind::Null) {
            if (error) *error = "post-process heightFog must be an object";
            return false;
        }
        if (fog->kind == Json::Kind::Object) {
            if (!ReadBool(fog->Find("enabled"), parsed.height_fog.enabled,
                          "heightFog.enabled", read_error) ||
                !ReadFloat(fog->Find("density"), parsed.height_fog.density,
                           "heightFog.density", read_error) ||
                !ReadFloat(fog->Find("heightFalloff"), parsed.height_fog.height_falloff,
                           "heightFog.heightFalloff", read_error) ||
                !ReadFloat(fog->Find("baseHeight"), parsed.height_fog.base_height,
                           "heightFog.baseHeight", read_error) ||
                !ReadFloat(fog->Find("startDistance"), parsed.height_fog.start_distance,
                           "heightFog.startDistance", read_error) ||
                !ReadFloat(fog->Find("maxOpacity"), parsed.height_fog.max_opacity,
                           "heightFog.maxOpacity", read_error)) {
                if (error) *error = read_error;
                return false;
            }
            if (const Json* color = fog->Find("color")) {
                if (color->kind != Json::Kind::Array || color->items.size() != 3) {
                    if (error) *error = "heightFog.color must be an array of 3 numbers";
                    return false;
                }
                for (std::size_t i = 0; i < 3; ++i) {
                    if (color->items[i].kind != Json::Kind::Number ||
                        !std::isfinite(color->items[i].number)) {
                        if (error) *error = "heightFog.color entries must be finite numbers";
                        return false;
                    }
                    parsed.height_fog.color[i] =
                        static_cast<float>(color->items[i].number);
                }
            }
        }
    }
    if (const Json* fog = root.Find("volumetricFog")) {
        if (fog->kind != Json::Kind::Object && fog->kind != Json::Kind::Null) {
            if (error) *error = "post-process volumetricFog must be an object";
            return false;
        }
        if (fog->kind == Json::Kind::Object) {
            auto& v = parsed.volumetric_fog;
            if (!ReadBool(fog->Find("enabled"), v.enabled,
                          "volumetricFog.enabled", read_error) ||
                !ReadFloat(fog->Find("density"), v.density,
                           "volumetricFog.density", read_error) ||
                !ReadFloat(fog->Find("heightFalloff"), v.height_falloff,
                           "volumetricFog.heightFalloff", read_error) ||
                !ReadFloat(fog->Find("baseHeight"), v.base_height,
                           "volumetricFog.baseHeight", read_error) ||
                !ReadFloat(fog->Find("anisotropy"), v.anisotropy,
                           "volumetricFog.anisotropy", read_error) ||
                !ReadFloat(fog->Find("intensity"), v.intensity,
                           "volumetricFog.intensity", read_error) ||
                !ReadFloat(fog->Find("startDistance"), v.start_distance,
                           "volumetricFog.startDistance", read_error) ||
                !ReadFloat(fog->Find("maxDistance"), v.max_distance,
                           "volumetricFog.maxDistance", read_error) ||
                !ReadFloat(fog->Find("maxOpacity"), v.max_opacity,
                           "volumetricFog.maxOpacity", read_error) ||
                !ReadInt(fog->Find("steps"), v.steps,
                         "volumetricFog.steps", read_error) ||
                !ReadFloat(fog->Find("shadowStrength"), v.shadow_strength,
                           "volumetricFog.shadowStrength", read_error) ||
                !ReadFloat(fog->Find("shadowLength"), v.shadow_length,
                           "volumetricFog.shadowLength", read_error) ||
                !ReadInt(fog->Find("shadowSteps"), v.shadow_steps,
                         "volumetricFog.shadowSteps", read_error) ||
                !ReadFloat(fog->Find("shadowBias"), v.shadow_bias,
                           "volumetricFog.shadowBias", read_error)) {
                if (error) *error = read_error;
                return false;
            }
            auto read_vec3 = [&](const char* key, std::array<float, 3>& target) {
                const Json* node = fog->Find(key);
                if (!node) return true;
                if (node->kind != Json::Kind::Array || node->items.size() != 3) {
                    if (error)
                        *error = std::string("volumetricFog.") + key +
                                 " must be an array of 3 numbers";
                    return false;
                }
                for (std::size_t i = 0; i < 3; ++i) {
                    if (node->items[i].kind != Json::Kind::Number ||
                        !std::isfinite(node->items[i].number)) {
                        if (error)
                            *error = std::string("volumetricFog.") + key +
                                     " entries must be finite numbers";
                        return false;
                    }
                    target[i] = static_cast<float>(node->items[i].number);
                }
                return true;
            };
            if (!read_vec3("color", v.color) ||
                !read_vec3("lightDirection", v.light_direction)) {
                return false;
            }
        }
    }
    if (const Json* gtao = root.Find("gtao")) {
        if (gtao->kind != Json::Kind::Object && gtao->kind != Json::Kind::Null) {
            if (error) *error = "post-process gtao must be an object";
            return false;
        }
        if (gtao->kind == Json::Kind::Object) {
            if (!ReadBool(gtao->Find("enabled"), parsed.gtao.enabled,
                          "gtao.enabled", read_error) ||
                !ReadFloat(gtao->Find("radius"), parsed.gtao.radius,
                           "gtao.radius", read_error) ||
                !ReadFloat(gtao->Find("intensity"), parsed.gtao.intensity,
                           "gtao.intensity", read_error) ||
                !ReadFloat(gtao->Find("bias"), parsed.gtao.bias,
                           "gtao.bias", read_error) ||
                !ReadInt(gtao->Find("samples"), parsed.gtao.samples,
                         "gtao.samples", read_error)) {
                if (error) *error = read_error;
                return false;
            }
        }
    }
    if (const Json* contact = root.Find("contactShadows")) {
        if (contact->kind != Json::Kind::Object && contact->kind != Json::Kind::Null) {
            if (error) *error = "post-process contactShadows must be an object";
            return false;
        }
        if (contact->kind == Json::Kind::Object) {
            if (!ReadBool(contact->Find("enabled"), parsed.contact_shadow.enabled,
                          "contactShadows.enabled", read_error) ||
                !ReadFloat(contact->Find("strength"), parsed.contact_shadow.strength,
                           "contactShadows.strength", read_error) ||
                !ReadFloat(contact->Find("length"), parsed.contact_shadow.length,
                           "contactShadows.length", read_error) ||
                !ReadFloat(contact->Find("thickness"), parsed.contact_shadow.thickness,
                           "contactShadows.thickness", read_error) ||
                !ReadFloat(contact->Find("bias"), parsed.contact_shadow.bias,
                           "contactShadows.bias", read_error)) {
                if (error) *error = read_error;
                return false;
            }
            if (const Json* direction = contact->Find("direction")) {
                if (direction->kind != Json::Kind::Array ||
                    direction->items.size() != 3) {
                    if (error) *error =
                        "contactShadows.direction must be an array of 3 numbers";
                    return false;
                }
                for (std::size_t i = 0; i < 3; ++i) {
                    if (direction->items[i].kind != Json::Kind::Number ||
                        !std::isfinite(direction->items[i].number)) {
                        if (error) *error =
                            "contactShadows.direction entries must be finite numbers";
                        return false;
                    }
                    parsed.contact_shadow.direction[i] =
                        static_cast<float>(direction->items[i].number);
                }
            }
        }
    }
    if (!ValidatePostProcessSettings(parsed, &read_error)) {
        if (error) *error = read_error;
        return false;
    }
    out = parsed;
    if (error) error->clear();
    return true;
}

bool LoadPostProcessSettingsFile(const std::string& path,
                                 PostProcessSettings& out,
                                 std::string* error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        if (error) *error = "could not open post-process settings file";
        return false;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (!input.good() && !input.eof()) {
        if (error) *error = "could not read post-process settings file";
        return false;
    }
    return ParsePostProcessSettings(buffer.str(), out, error);
}

bool SavePostProcessSettingsFile(const std::string& path,
                                 const PostProcessSettings& settings,
                                 std::string* error) {
    std::string text;
    if (!SerializePostProcessSettings(settings, text, error)) return false;
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        if (error) *error = "could not open post-process settings file for writing";
        return false;
    }
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!output) {
        if (error) *error = "could not write post-process settings file";
        return false;
    }
    if (error) error->clear();
    return true;
}

float EvaluateHeightFogFactor(float height, float distance,
                              const HeightFogSettings& settings) noexcept {
    if (!settings.enabled) return 0.0f;
    if (!Finite(height) || !Finite(distance)) return 0.0f;
    if (settings.density <= 0.0f || settings.max_opacity <= 0.0f) return 0.0f;
    const float above_base = std::max(height - settings.base_height, 0.0f);
    const float density_at_height =
        settings.density * std::exp(-settings.height_falloff * above_base);
    const float effective_distance = std::max(distance - settings.start_distance, 0.0f);
    const float factor = 1.0f - std::exp(-density_at_height * effective_distance);
    return std::clamp(factor, 0.0f, settings.max_opacity);
}

VolumetricFogSample EvaluateVolumetricFog(
    const std::array<float, 3>& camera_position,
    const std::array<float, 3>& ray_direction, float distance,
    const VolumetricFogSettings& settings) noexcept {
    return EvaluateVolumetricFog(camera_position, ray_direction, distance,
                                 settings, nullptr, 0);
}

VolumetricFogSample EvaluateVolumetricFog(
    const std::array<float, 3>& camera_position,
    const std::array<float, 3>& ray_direction, float distance,
    const VolumetricFogSettings& settings,
    const VolumetricFogOccluder* occluders,
    std::size_t occluder_count) noexcept {
    VolumetricFogSample sample{};
    if (!settings.enabled || settings.density <= 0.0f ||
        settings.intensity <= 0.0f || settings.max_opacity <= 0.0f)
        return sample;
    for (float c : camera_position)
        if (!Finite(c)) return sample;
    for (float c : ray_direction)
        if (!Finite(c)) return sample;
    if (!Finite(distance) || distance <= 0.0f) return sample;
    const float dir_length = std::sqrt(ray_direction[0] * ray_direction[0] +
                                       ray_direction[1] * ray_direction[1] +
                                       ray_direction[2] * ray_direction[2]);
    const float light_length =
        std::sqrt(settings.light_direction[0] * settings.light_direction[0] +
                  settings.light_direction[1] * settings.light_direction[1] +
                  settings.light_direction[2] * settings.light_direction[2]);
    if (dir_length <= 1e-6f || light_length <= 1e-6f) return sample;
    std::array<float, 3> dir{};
    std::array<float, 3> light{};
    for (int i = 0; i < 3; ++i) {
        dir[i] = ray_direction[i] / dir_length;
        light[i] = settings.light_direction[i] / light_length;
    }
    // Henyey-Greenstein phase: looking toward the light (cos_theta near 1
    // with forward anisotropy) scatters far more light into the ray, which
    // is what makes shafts. Normalized so g = 0 gives a phase of 1.
    const float cos_theta =
        std::clamp(dir[0] * light[0] + dir[1] * light[1] + dir[2] * light[2],
                   -1.0f, 1.0f);
    const float g = std::clamp(settings.anisotropy, -0.9f, 0.9f);
    const float denom = 1.0f + g * g - 2.0f * g * cos_theta;
    const float phase =
        (1.0f - g * g) / std::max(denom * std::sqrt(std::max(denom, 1e-6f)), 1e-6f);
    // Soft-cap the phase so looking straight at the light glows instead of
    // blowing the frame to white.
    const float phase_capped = phase / (1.0f + 0.35f * phase);

    const float far_distance = std::min(distance, settings.max_distance);
    const float near_distance = std::min(settings.start_distance, far_distance);
    if (far_distance <= near_distance) return sample;
    const int steps = std::clamp(settings.steps, 4, 32);
    const float step_length = (far_distance - near_distance) / steps;
    float transmittance = 1.0f;
    std::array<float, 3> inscatter{0.0f, 0.0f, 0.0f};
    for (int i = 0; i < steps; ++i) {
        const float t = near_distance + (i + 0.5f) * step_length;
        const float height = camera_position[1] + dir[1] * t;
        const float above_base = std::max(height - settings.base_height, 0.0f);
        const float density = settings.density *
                              std::exp(-settings.height_falloff * above_base);
        if (density <= 0.0f) continue;
        const float step_transmittance = std::exp(-density * step_length);
        // Shadow occlusion: a sphere crossing the segment from this
        // sample toward the key light blocks its direct inscatter.
        // Extinction (transmittance) is unchanged. No occluders or
        // shadow_strength 0 reproduces the legacy unoccluded fog.
        float visibility = 1.0f;
        if (occluders != nullptr && settings.shadow_strength > 0.0f &&
            settings.shadow_length > 0.0f) {
            const std::array<float, 3> pos{
                camera_position[0] + dir[0] * t,
                camera_position[1] + dir[1] * t,
                camera_position[2] + dir[2] * t};
            float occlusion = 0.0f;
            for (std::size_t o = 0; o < occluder_count; ++o) {
                const VolumetricFogOccluder& sphere = occluders[o];
                if (!Finite(sphere.radius) || sphere.radius <= 0.0f) continue;
                bool finite_center = true;
                for (float c : sphere.center) finite_center &= Finite(c);
                if (!finite_center) continue;
                std::array<float, 3> to_center{};
                for (int i = 0; i < 3; ++i)
                    to_center[i] = sphere.center[i] - pos[i];
                const float along = to_center[0] * light[0] +
                                    to_center[1] * light[1] +
                                    to_center[2] * light[2];
                if (along < -sphere.radius ||
                    along > settings.shadow_length + sphere.radius)
                    continue;
                const float perp_sq =
                    to_center[0] * to_center[0] +
                    to_center[1] * to_center[1] +
                    to_center[2] * to_center[2] - along * along;
                const float perp = std::sqrt(std::max(perp_sq, 0.0f));
                const float soft = std::max(settings.shadow_bias, 1e-4f);
                const float hit =
                    std::clamp((sphere.radius + soft - perp) / soft, 0.0f, 1.0f);
                occlusion = std::max(occlusion, hit);
            }
            visibility =
                1.0f - std::clamp(settings.shadow_strength, 0.0f, 1.0f) * occlusion;
        }
        const float scattered =
            (1.0f - step_transmittance) * transmittance * visibility;
        for (int c = 0; c < 3; ++c)
            inscatter[c] += settings.color[c] * scattered;
        transmittance *= step_transmittance;
        if (transmittance < 0.01f) break;
    }
    // Cap total opacity so distant geometry keeps some contrast.
    const float min_transmittance = 1.0f - settings.max_opacity;
    if (transmittance < min_transmittance) {
        const float scale = (1.0f - min_transmittance) /
                            std::max(1.0f - transmittance, 1e-6f);
        for (float& c : inscatter) c *= scale;
        transmittance = min_transmittance;
    }
    const float strength = settings.intensity * phase_capped;
    for (int c = 0; c < 3; ++c) sample.inscatter[c] = inscatter[c] * strength;
    sample.transmittance = transmittance;
    return sample;
}

bool ApplyBloomToImage(ImageData& image, const BloomSettings& settings) noexcept {
    if (!image.IsValid()) return false;
    if (!settings.enabled || settings.intensity <= 0.0f || settings.radius <= 0.0f)
        return true;
    if (!Finite(settings.intensity) || !Finite(settings.threshold) ||
        !Finite(settings.radius))
        return false;
    const std::uint32_t w = image.width;
    const std::uint32_t h = image.height;
    const std::size_t count = static_cast<std::size_t>(w) * h;
    std::vector<float> bright(count * 3, 0.0f);
    const float threshold = settings.threshold;
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint8_t* px = &image.pixels[i * 4];
        const float r = px[0] / 255.0f;
        const float g = px[1] / 255.0f;
        const float b = px[2] / 255.0f;
        const float luminance = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        if (luminance <= threshold) continue;
        const float scale = settings.intensity * (luminance - threshold) /
                            std::max(luminance, 1e-4f);
        bright[i * 3 + 0] = r * scale;
        bright[i * 3 + 1] = g * scale;
        bright[i * 3 + 2] = b * scale;
    }
    const int radius = std::max(1, static_cast<int>(std::ceil(settings.radius)));
    std::vector<float> horizontal(count * 3, 0.0f);
    std::vector<float> vertical(count * 3, 0.0f);
    const int box = radius * 2 + 1;
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            float sum[3] = {0.0f, 0.0f, 0.0f};
            for (int dx = -radius; dx <= radius; ++dx) {
                const int sx = std::clamp(static_cast<int>(x) + dx, 0,
                                          static_cast<int>(w) - 1);
                const std::size_t src = (static_cast<std::size_t>(y) * w + sx) * 3;
                for (int c = 0; c < 3; ++c) sum[c] += bright[src + c];
            }
            const std::size_t dst = (static_cast<std::size_t>(y) * w + x) * 3;
            for (int c = 0; c < 3; ++c) horizontal[dst + c] = sum[c] / box;
        }
    }
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            float sum[3] = {0.0f, 0.0f, 0.0f};
            for (int dy = -radius; dy <= radius; ++dy) {
                const int sy = std::clamp(static_cast<int>(y) + dy, 0,
                                          static_cast<int>(h) - 1);
                const std::size_t src = (static_cast<std::size_t>(sy) * w + x) * 3;
                for (int c = 0; c < 3; ++c) sum[c] += horizontal[src + c];
            }
            const std::size_t dst = (static_cast<std::size_t>(y) * w + x) * 3;
            for (int c = 0; c < 3; ++c) vertical[dst + c] = sum[c] / box;
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        std::uint8_t* px = &image.pixels[i * 4];
        for (int c = 0; c < 3; ++c) {
            const float base = px[c] / 255.0f;
            const float added = base + vertical[i * 3 + c];
            px[c] = static_cast<std::uint8_t>(
                std::clamp(std::lround(added * 255.0f), 0L, 255L));
        }
    }
    return true;
}

bool ApplyGtaoToImage(ImageData& image, const GtaoSettings& settings) noexcept {
    if (!image.IsValid()) return false;
    if (!settings.enabled) return true;
    if (!Finite(settings.radius) || settings.radius < 0.01f || settings.radius > 10.0f ||
        !Finite(settings.intensity) || settings.intensity < 0.0f ||
        settings.intensity > 4.0f || !Finite(settings.bias) ||
        settings.bias < 0.0f || settings.bias > 0.5f || settings.samples < 1 ||
        settings.samples > 32)
        return false;
    if (settings.intensity <= 0.0f) return true;
    const std::uint32_t w = image.width;
    const std::uint32_t h = image.height;
    const int radius = std::clamp(static_cast<int>(std::ceil(settings.radius * 8.0f)),
                                  1, 16);
    const int taps = std::clamp(settings.samples, 1, 32);
    std::vector<std::uint8_t> result = image.pixels;
    auto luminance = [&](std::uint32_t x, std::uint32_t y) {
        const std::uint8_t* px = &image.pixels[(static_cast<std::size_t>(y) * w + x) * 4];
        return 0.2126f * px[0] + 0.7152f * px[1] + 0.0722f * px[2];
    };
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            const float center = luminance(x, y) / 255.0f;
            if (center <= 0.0f || center >= 1.0f) continue;
            float occlusion = 0.0f;
            for (int i = 0; i < taps; ++i) {
                const float angle = static_cast<float>(i) * 2.39996323f;
                const float r = std::sqrt((static_cast<float>(i) + 0.5f) /
                                          static_cast<float>(taps)) * radius;
                const int sx = std::clamp(static_cast<int>(x + std::lround(std::cos(angle) * r)),
                                          0, static_cast<int>(w) - 1);
                const int sy = std::clamp(static_cast<int>(y + std::lround(std::sin(angle) * r)),
                                          0, static_cast<int>(h) - 1);
                const float neighbor = luminance(static_cast<std::uint32_t>(sx),
                                                 static_cast<std::uint32_t>(sy)) / 255.0f;
                const float nearer = neighbor - center - settings.bias;
                if (nearer > 0.0f)
                    occlusion += nearer * (1.0f - r / static_cast<float>(radius + 1));
            }
            occlusion /= static_cast<float>(taps);
            const float visibility =
                std::clamp(1.0f - settings.intensity * occlusion, 0.0f, 1.0f);
            std::uint8_t* px = &result[(static_cast<std::size_t>(y) * w + x) * 4];
            for (int c = 0; c < 3; ++c)
                px[c] = static_cast<std::uint8_t>(std::clamp(
                    std::lround(px[c] * visibility), 0L, 255L));
        }
    }
    image.pixels.swap(result);
    return true;
}

bool ApplyContactShadowsToImage(ImageData& image,
                                const ContactShadowSettings& settings) noexcept {
    if (!image.IsValid()) return false;
    if (!settings.enabled) return true;
    double direction_length_sq = 0.0;
    for (float channel : settings.direction) {
        if (!Finite(channel) || channel < -1.0f || channel > 1.0f) return false;
        direction_length_sq += static_cast<double>(channel) * channel;
    }
    if (direction_length_sq <= 1e-6) return false;
    if (!Finite(settings.strength) || settings.strength < 0.0f ||
        settings.strength > 1.0f || !Finite(settings.length) || settings.length < 0.0f ||
        settings.length > 4.0f || !Finite(settings.thickness) ||
        settings.thickness < 0.0f || settings.thickness > 1.0f ||
        !Finite(settings.bias) || settings.bias < 0.0f || settings.bias > 1.0f)
        return false;
    if (settings.strength <= 0.0f || settings.length <= 0.0f) return true;
    const std::uint32_t w = image.width;
    const std::uint32_t h = image.height;
    const int steps = 8;
    const int length_px = std::clamp(static_cast<int>(std::ceil(settings.length * 16.0f)),
                                     1, 32);
    const float dx = settings.direction[0];
    const float dy = settings.direction[1];
    const float xy_length = std::sqrt(dx * dx + dy * dy);
    const float step_x = xy_length > 1e-4f ? dx / xy_length : 0.0f;
    const float step_y = xy_length > 1e-4f ? dy / xy_length : 0.0f;
    std::vector<std::uint8_t> result = image.pixels;
    auto luminance = [&](std::uint32_t x, std::uint32_t y) {
        const std::uint8_t* px = &image.pixels[(static_cast<std::size_t>(y) * w + x) * 4];
        return (0.2126f * px[0] + 0.7152f * px[1] + 0.0722f * px[2]) / 255.0f;
    };
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            const float center = luminance(x, y);
            if (center <= 0.0f || center >= 1.0f) continue;
            float occluded = 0.0f;
            for (int i = 1; i <= steps; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(steps);
                const int sx = std::clamp(
                    static_cast<int>(x + std::lround(step_x * length_px * t)),
                    0, static_cast<int>(w) - 1);
                const int sy = std::clamp(
                    static_cast<int>(y + std::lround(step_y * length_px * t)),
                    0, static_cast<int>(h) - 1);
                const float nearer =
                    luminance(static_cast<std::uint32_t>(sx),
                              static_cast<std::uint32_t>(sy)) - center - settings.bias;
                if (nearer <= 0.0f) continue;
                occluded = std::max(occluded, 1.0f - t);
            }
            const float shade = 1.0f - std::clamp(settings.strength * occluded, 0.0f, 1.0f);
            if (shade >= 1.0f) continue;
            std::uint8_t* px = &result[(static_cast<std::size_t>(y) * w + x) * 4];
            for (int c = 0; c < 3; ++c)
                px[c] = static_cast<std::uint8_t>(std::clamp(
                    std::lround(px[c] * shade), 0L, 255L));
        }
    }
    image.pixels.swap(result);
    return true;
}

bool ApplyPostProcessToImage(ImageData& image,
                             const PostProcessSettings& settings) noexcept {
    std::string error;
    if (!ValidatePostProcessSettings(settings, &error)) return false;
    if (!ApplyContactShadowsToImage(image, settings.contact_shadow)) return false;
    if (!ApplyGtaoToImage(image, settings.gtao)) return false;
    return ApplyBloomToImage(image, settings.bloom);
}

} // namespace roe
