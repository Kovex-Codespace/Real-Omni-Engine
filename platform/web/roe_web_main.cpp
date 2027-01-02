// ROE Web player: the exported game scene rendered by the wasm build
// itself (WebGL2), not a hand-written JS stand-in. The scene document
// is loaded from the preloaded /game tree, converted with the same
// shared scene -> draw-list conversion the Metal/Vulkan viewports use
// (BuildMetalSceneDraws; the draw shape is backend-neutral), and drawn
// with depth testing, textures, sprites/text overlay and simple PBR-
// flavoured lighting. The same PlaySession as the editor runs the
// game: physics, Omni Scripts (transpiled at export time and
// registered statically, so the browser compiles nothing) and input
// (WASD + Space, R restarts, mouse drag orbits, wheel zooms).
//
// Built only for Emscripten (the generated Web export tree points at
// this file). On other platforms it is a stub that says so, so a
// native syntax check still compiles it.
#include <cstdio>
#include <string>

#ifndef __EMSCRIPTEN__
int main() {
    std::printf("roe_web_main: build with Emscripten (emcmake) for Web\n");
    return 0;
}
#else

#include <GLES3/gl3.h>
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "roe_camera.h"
#include "roe_metal_scene.h"
#include "roe_play.h"
#include "roe_scene.h"
#include "roe_scene_document.h"

#ifndef ROE_WEB_ENTRY_SCENE
#define ROE_WEB_ENTRY_SCENE "/game/Scenes/Main.rsc"
#endif
#ifndef ROE_WEB_PROJECT_ROOT
#define ROE_WEB_PROJECT_ROOT "/game"
#endif

namespace {

void ShowOverlay(const std::string& title, const std::string& body,
                 const std::string& action) {
    EM_ASM({
        var o = document.getElementById('overlay');
        if (!o) return;
        document.getElementById('overlay-title').textContent =
            UTF8ToString($0);
        document.getElementById('overlay-body').textContent =
            UTF8ToString($1);
        document.getElementById('overlay-action').textContent =
            UTF8ToString($2);
        o.style.display = 'flex';
    }, title.c_str(), body.c_str(), action.c_str());
}

void HideOverlay() {
    EM_ASM({
        var o = document.getElementById('overlay');
        if (o) o.style.display = 'none';
    });
}

void SetStatus(const std::string& text) {
    EM_ASM({
        var el = document.getElementById('status');
        if (el) el.textContent = UTF8ToString($0);
    }, text.c_str());
}

const char* kVertexShader = R"(#version 300 es
layout(location=0) in vec3 a_pos;
layout(location=1) in vec3 a_color;
layout(location=2) in vec2 a_uv;
uniform mat4 u_mvp;
uniform mat4 u_model;
out vec3 v_color;
out vec2 v_uv;
out vec3 v_world;
void main() {
    vec4 world = u_model * vec4(a_pos, 1.0);
    v_world = world.xyz;
    v_color = a_color;
    v_uv = a_uv;
    gl_Position = u_mvp * vec4(a_pos, 1.0);
}
)";

const char* kFragmentShader = R"(#version 300 es
precision highp float;
in vec3 v_color;
in vec2 v_uv;
in vec3 v_world;
uniform vec4 u_base_color;
uniform float u_metallic;
uniform float u_roughness;
uniform float u_overlay;
uniform sampler2D u_texture;
uniform float u_has_texture;
uniform vec3 u_camera;
out vec4 out_color;
vec3 Aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14),
                 0.0, 1.0);
}
void main() {
    vec4 tex = texture(u_texture, v_uv);
    vec4 albedo = vec4(v_color, 1.0) * u_base_color *
                  mix(vec4(1.0), tex, u_has_texture);
    if (u_overlay > 0.5) {
        out_color = albedo;
        return;
    }
    vec3 normal = normalize(cross(dFdx(v_world), dFdy(v_world)));
    vec3 view_dir = normalize(u_camera - v_world);
    if (dot(normal, view_dir) < 0.0) normal = -normal;
    vec3 light_dir = normalize(vec3(0.45, 0.89, 0.35));
    float diffuse = max(dot(normal, light_dir), 0.0);
    vec3 half_dir = normalize(light_dir + view_dir);
    float shininess = mix(96.0, 8.0, clamp(u_roughness, 0.0, 1.0));
    float specular = pow(max(dot(normal, half_dir), 0.0), shininess) *
                     mix(0.04, 0.6, clamp(u_metallic, 0.0, 1.0));
    vec3 lit = albedo.rgb * (0.32 + 0.85 * diffuse) + specular;
    out_color = vec4(Aces(lit), albedo.a);
}
)";

GLuint CompileShader(GLenum type, const char* source, std::string& error) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        error = log;
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

struct GpuDraw {
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint ibo = 0;
    GLuint texture = 0;
    GLsizei count = 0;
    bool indexed = false;
    bool overlay = false;
    std::size_t object_index = 0;
    std::array<float, 16> model{};
    std::array<float, 16> base_model{};
    std::array<float, 4> base_color{1, 1, 1, 1};
    float metallic = 0.0f;
    float roughness = 1.0f;
};

struct Player {
    roe::SceneDocument document;
    roe::Scene scene;
    std::vector<roe::Entity> entities;
    roe::MetalSceneDrawList draws;
    std::vector<GpuDraw> gpu;
    GLuint program = 0;
    GLuint white_texture = 0;
    bool ready = false;
    // Play state: document/entities stay as authored (framing and the
    // delta base); play.Document() carries the moving copy.
    roe::PlaySession play;
    bool playing = false;
    double last_frame_ms = 0;
    bool key_forward = false, key_back = false, key_left = false;
    bool key_right = false, key_jump = false;
    bool restart_requested = false;
    // Title screen first: the game does not step until the player
    // clicks or presses a key. Esc/P pauses (PlaySession freezes).
    bool started = false;
    bool paused = false;
    bool dragging = false;
    double drag_x = 0, drag_y = 0;
    float orbit_yaw = 0, orbit_pitch = 0, zoom = 1.0f;
    std::vector<std::string> shown_texts;
};

Player g_player;

// Same framing as the native viewports: authored camera wins, pure-2D
// scenes get a straight-on orthographic frame, other scenes are framed
// by their object center/radius.
roe::Camera FrameCamera(const roe::SceneDocument& document,
                        const std::vector<roe::Entity>& entities,
                        float aspect) {
    roe::Camera camera;
    camera.position = {0.0f, 1.6f, 4.2f};
    camera.target = {0.0f, 0.0f, 0.0f};
    if (document.has_camera) {
        camera.position = document.camera_position;
        camera.target = document.camera_target;
        return camera;
    }
    if (entities.empty()) return camera;
    bool all_sprites = true;
    for (const roe::Entity& entity : entities) {
        if (!entity.GetComponent<roe::Sprite2D>() &&
            !entity.GetComponent<roe::Text2D>())
            all_sprites = false;
    }
    if (all_sprites) {
        float min_x = 1e30f, max_x = -1e30f, min_y = 1e30f, max_y = -1e30f;
        for (const roe::Entity& entity : entities) {
            const roe::Vec3 p = entity.WorldPosition();
            float half_w = 0.5f, half_h = 0.5f;
            if (const auto* sprite = entity.GetComponent<roe::Sprite2D>()) {
                half_w = sprite->width * 0.5f;
                half_h = sprite->height * 0.5f;
            } else if (const auto* text = entity.GetComponent<roe::Text2D>()) {
                half_w = text->size * 0.3f *
                         static_cast<float>(std::max<std::size_t>(
                             text->text.size(), 1));
                half_h = text->size * 0.5f;
            }
            min_x = std::min(min_x, p.x - half_w);
            max_x = std::max(max_x, p.x + half_w);
            min_y = std::min(min_y, p.y - half_h);
            max_y = std::max(max_y, p.y + half_h);
        }
        const float center_x = (min_x + max_x) * 0.5f;
        const float center_y = (min_y + max_y) * 0.5f;
        const float need_h = std::max(max_y - min_y, (max_x - min_x) / aspect);
        camera.projection = roe::CameraProjection::Orthographic;
        camera.orthographic_height = std::max(need_h * 1.25f, 0.1f);
        camera.near_plane = 0.1f;
        camera.far_plane = 1000.0f;
        camera.position = {center_x, center_y, 10.0f};
        camera.target = {center_x, center_y, 0.0f};
        return camera;
    }
    roe::Vec3 center{};
    for (const roe::Entity& entity : entities) {
        const roe::Vec3 p = entity.WorldPosition();
        center.x += p.x;
        center.y += p.y;
        center.z += p.z;
    }
    const float inv = 1.0f / static_cast<float>(entities.size());
    center.x *= inv;
    center.y *= inv;
    center.z *= inv;
    float radius = 1.0f;
    for (const roe::Entity& entity : entities) {
        const roe::Vec3 p = entity.WorldPosition();
        const float d = std::sqrt((p.x - center.x) * (p.x - center.x) +
                                  (p.y - center.y) * (p.y - center.y) +
                                  (p.z - center.z) * (p.z - center.z));
        if (d + 1.0f > radius) radius = d + 1.0f;
    }
    camera.target = center;
    camera.position = {center.x + radius * 1.4f, center.y + radius,
                       center.z + radius * 1.8f};
    return camera;
}

// ROE camera matrices use the Vulkan clip convention (Y flipped, depth
// 0..1); WebGL clip Y points up and depth is -1..1, so convert rows.
std::array<float, 16> ToWebGlClip(const roe::Mat4& vp) {
    std::array<float, 16> m{};
    for (int i = 0; i < 16; ++i) m[static_cast<std::size_t>(i)] = vp.values[i];
    for (int col = 0; col < 4; ++col) {
        const std::size_t c = static_cast<std::size_t>(col * 4);
        m[c + 1] = -m[c + 1];                    // Y row
        m[c + 2] = 2.0f * m[c + 2] - m[c + 3];   // depth row
    }
    return m;
}

std::array<float, 16> Multiply(const std::array<float, 16>& a,
                               const std::array<float, 16>& b) {
    std::array<float, 16> out{};
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k)
                sum += a[static_cast<std::size_t>(k * 4 + row)] *
                       b[static_cast<std::size_t>(col * 4 + k)];
            out[static_cast<std::size_t>(col * 4 + row)] = sum;
        }
    return out;
}

void ReleaseDraws(Player& player) {
    for (GpuDraw& gpu : player.gpu) {
        if (gpu.vao) glDeleteVertexArrays(1, &gpu.vao);
        if (gpu.vbo) glDeleteBuffers(1, &gpu.vbo);
        if (gpu.ibo) glDeleteBuffers(1, &gpu.ibo);
        if (gpu.texture) glDeleteTextures(1, &gpu.texture);
    }
    player.gpu.clear();
}

bool UploadDraws(Player& player, std::string& error) {
    ReleaseDraws(player);
    if (!player.white_texture) {
    const std::uint8_t white[4] = {255, 255, 255, 255};
    glGenTextures(1, &player.white_texture);
    glBindTexture(GL_TEXTURE_2D, player.white_texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }

    std::size_t draw_index = 0;
    for (const roe::MetalMeshDraw& draw : player.draws.draws) {
        const std::size_t object_index =
            draw_index < player.draws.draw_object_index.size()
                ? player.draws.draw_object_index[draw_index]
                : 0;
        ++draw_index;
        if (!draw.vertices || draw.vertex_count == 0) continue;
        GpuDraw gpu;
        gpu.overlay = draw.overlay2d;
        gpu.object_index = object_index;
        gpu.model = draw.model;
        gpu.base_model = draw.model;
        gpu.base_color = draw.base_color;
        gpu.metallic = draw.metallic;
        gpu.roughness = draw.roughness;
        glGenVertexArrays(1, &gpu.vao);
        glBindVertexArray(gpu.vao);
        glGenBuffers(1, &gpu.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, gpu.vbo);
        glBufferData(GL_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(draw.vertex_count *
                                             sizeof(roe::MetalMeshVertex)),
                     draw.vertices, GL_STATIC_DRAW);
        const auto stride = static_cast<GLsizei>(sizeof(roe::MetalMeshVertex));
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride,
                              reinterpret_cast<const void*>(0));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                              reinterpret_cast<const void*>(3 * sizeof(float)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
                              reinterpret_cast<const void*>(6 * sizeof(float)));
        if (draw.indices && draw.index_count > 0) {
            gpu.indexed = true;
            gpu.count = static_cast<GLsizei>(draw.index_count);
            glGenBuffers(1, &gpu.ibo);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gpu.ibo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                         static_cast<GLsizeiptr>(draw.index_count *
                                                 sizeof(std::uint32_t)),
                         draw.indices, GL_STATIC_DRAW);
        } else {
            gpu.count = static_cast<GLsizei>(draw.vertex_count);
        }
        if (draw.texture_rgba && draw.texture_width > 0 &&
            draw.texture_height > 0) {
            glGenTextures(1, &gpu.texture);
            glBindTexture(GL_TEXTURE_2D, gpu.texture);
            // Image rows are top-first and v=0 is the top in ROE UVs,
            // which is exactly GL's first-row-at-v=0 upload: no flip.
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8,
                         static_cast<GLsizei>(draw.texture_width),
                         static_cast<GLsizei>(draw.texture_height), 0, GL_RGBA,
                         GL_UNSIGNED_BYTE, draw.texture_rgba);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        }
        player.gpu.push_back(gpu);
    }
    glBindVertexArray(0);
    if (glGetError() != GL_NO_ERROR) {
        error = "WebGL upload failed";
        return false;
    }
    return true;
}

std::vector<std::string> DocumentTexts(const roe::SceneDocument& document) {
    std::vector<std::string> texts;
    for (const auto& object : document.objects)
        texts.push_back(object.has_text ? object.text.text : std::string());
    return texts;
}

bool StartPlay(Player& player, std::string& error) {
    player.playing = player.play.Start(player.document, 0,
                                       ROE_WEB_PROJECT_ROOT, error);
    player.shown_texts = DocumentTexts(player.document);
    player.last_frame_ms = emscripten_get_now();
    return player.playing;
}

// One Play step, then move every draw by its object's physics delta
// (same translation-delta shape as the native viewports). When a
// script changed a text, rebuild the draw list from the authored
// document with the played texts so score/win text actually shows.
void StepPlay(Player& player) {
    const double now = emscripten_get_now();
    float dt = static_cast<float>((now - player.last_frame_ms) / 1000.0);
    player.last_frame_ms = now;
    if (!player.playing) return;
    if (player.restart_requested) {
        player.restart_requested = false;
        std::string error;
        player.play.Stop();
        if (!StartPlay(player, error)) {
            SetStatus("ROE Web: restart failed: " + error);
        } else {
            player.started = true;
            player.paused = false;
            player.play.SetPaused(false);
            HideOverlay();
            // StartPlay only resets the shown-text record; the draws
            // and status still carry the finished game's WIN/score.
            // Rebuild both from the authored document.
            player.draws = roe::BuildMetalSceneDraws(
                player.document, player.entities, ROE_WEB_PROJECT_ROOT);
            if (!UploadDraws(player, error))
                SetStatus("ROE Web: " + error);
            else
                SetStatus("ROE Web: WASD move, Space jump, R restart, "
                          "drag to orbit, wheel to zoom");
        }
        return;
    }
    if (!player.started || player.paused) return;  // title / pause
    if (dt <= 0.0f) return;
    dt = std::min(dt, 0.05f);
    roe::PlayInput input;
    input.forward = player.key_forward;
    input.back = player.key_back;
    input.left = player.key_left;
    input.right = player.key_right;
    input.jump = player.key_jump;
    if (!player.play.Step(dt, input)) return;
    for (const std::string& line : player.play.DrainScriptLogs())
        std::printf("ROE Web script: %s\n", line.c_str());
    if (!player.play.ScriptError().empty())
        SetStatus("ROE Web script error: " + player.play.ScriptError());

    const roe::SceneDocument& played = player.play.Document();
    const std::vector<std::string> texts = DocumentTexts(played);
    if (texts != player.shown_texts) {
        player.shown_texts = texts;
        roe::SceneDocument shown = player.document;
        for (std::size_t i = 0; i < shown.objects.size() &&
                                i < played.objects.size(); ++i)
            if (shown.objects[i].has_text)
                shown.objects[i].text.text = played.objects[i].text.text;
        player.draws = roe::BuildMetalSceneDraws(shown, player.entities,
                                                 ROE_WEB_PROJECT_ROOT);
        std::string error;
        if (!UploadDraws(player, error))
            SetStatus("ROE Web: " + error);
        for (const std::string& text : texts)
            if (!text.empty()) SetStatus("ROE Web: " + text);
    }
    for (GpuDraw& gpu : player.gpu) {
        const std::size_t i = gpu.object_index;
        if (i >= played.objects.size() ||
            i >= player.document.objects.size())
            continue;
        gpu.model = gpu.base_model;
        gpu.model[12] +=
            played.objects[i].position.x - player.document.objects[i].position.x;
        gpu.model[13] +=
            played.objects[i].position.y - player.document.objects[i].position.y;
        gpu.model[14] +=
            played.objects[i].position.z - player.document.objects[i].position.z;
    }
}

EM_BOOL OnKey(int event_type, const EmscriptenKeyboardEvent* event,
              void* user_data) {
    Player& player = *static_cast<Player*>(user_data);
    const bool down = event_type == EMSCRIPTEN_EVENT_KEYDOWN;
    const std::string code = event->code;
    if (down && !event->repeat &&
        (code == "Escape" || code == "KeyP")) {
        if (player.started) {
            player.paused = !player.paused;
            player.play.SetPaused(player.paused);
            player.key_forward = player.key_back = player.key_left = false;
            player.key_right = player.key_jump = false;
            if (player.paused) {
                ShowOverlay("Paused", "", "Esc or P to resume");
                SetStatus("ROE Web: paused");
            } else {
                HideOverlay();
                SetStatus("ROE Web: WASD move, Space jump, R restart, "
                          "Esc pause");
            }
        }
        return EM_TRUE;
    }
    if (down && !player.started) {
        player.started = true;
        HideOverlay();
        SetStatus("ROE Web: WASD move, Space jump, R restart, Esc pause");
        // fall through: the starting key may also be a move key
    }
    bool* slot = nullptr;
    if (code == "KeyW" || code == "ArrowUp") slot = &player.key_forward;
    else if (code == "KeyS" || code == "ArrowDown") slot = &player.key_back;
    else if (code == "KeyA" || code == "ArrowLeft") slot = &player.key_left;
    else if (code == "KeyD" || code == "ArrowRight") slot = &player.key_right;
    else if (code == "Space") slot = &player.key_jump;
    else if (code == "KeyR" && down && !event->repeat)
        player.restart_requested = true;
    if (slot) *slot = down;
    // Game keys must not scroll the page.
    return (slot || code == "KeyR") ? EM_TRUE : EM_FALSE;
}

// Losing focus while a key is held never delivers its keyup, so the
// player would keep moving on return. Drop every held input on blur.
EM_BOOL OnBlur(int, const EmscriptenFocusEvent*, void* user_data) {
    Player& player = *static_cast<Player*>(user_data);
    player.key_forward = player.key_back = player.key_left = false;
    player.key_right = player.key_jump = false;
    player.dragging = false;
    std::printf("ROE Web: blur, held input cleared\n");
    return EM_TRUE;
}

EM_BOOL OnMouse(int event_type, const EmscriptenMouseEvent* event,
                void* user_data) {
    Player& player = *static_cast<Player*>(user_data);
    if (event_type == EMSCRIPTEN_EVENT_MOUSEDOWN) {
        if (!player.started) {
            player.started = true;
            HideOverlay();
            SetStatus("ROE Web: WASD move, Space jump, R restart, "
                      "Esc pause");
            return EM_TRUE;
        }
        player.dragging = true;
        player.drag_x = event->clientX;
        player.drag_y = event->clientY;
    } else if (event_type == EMSCRIPTEN_EVENT_MOUSEUP) {
        player.dragging = false;
    } else if (event_type == EMSCRIPTEN_EVENT_MOUSEMOVE &&
               player.dragging) {
        player.orbit_yaw -=
            static_cast<float>(event->clientX - player.drag_x) * 0.005f;
        player.orbit_pitch = std::clamp(
            player.orbit_pitch +
                static_cast<float>(event->clientY - player.drag_y) * 0.005f,
            -1.2f, 1.2f);
        player.drag_x = event->clientX;
        player.drag_y = event->clientY;
    }
    return EM_TRUE;
}

EM_BOOL OnWheel(int /*event_type*/, const EmscriptenWheelEvent* event,
                void* user_data) {
    Player& player = *static_cast<Player*>(user_data);
    player.zoom = std::clamp(
        player.zoom * (event->deltaY > 0 ? 1.1f : 0.9f), 0.3f, 3.0f);
    return EM_TRUE;
}

// Mouse orbit/zoom around the framed camera target.
roe::Camera ApplyOrbit(roe::Camera camera, const Player& player) {
    if (player.orbit_yaw == 0 && player.orbit_pitch == 0 &&
        player.zoom == 1.0f)
        return camera;
    roe::Vec3 offset{camera.position.x - camera.target.x,
                     camera.position.y - camera.target.y,
                     camera.position.z - camera.target.z};
    const float cy = std::cos(player.orbit_yaw);
    const float sy = std::sin(player.orbit_yaw);
    offset = {offset.x * cy + offset.z * sy, offset.y,
              -offset.x * sy + offset.z * cy};
    const float horizontal =
        std::sqrt(offset.x * offset.x + offset.z * offset.z);
    const float length =
        std::sqrt(horizontal * horizontal + offset.y * offset.y);
    if (length > 0.0f && horizontal > 0.0f) {
        const float pitch = std::atan2(offset.y, horizontal) +
                            player.orbit_pitch;
        const float new_horizontal = length * std::cos(pitch);
        offset.x *= new_horizontal / horizontal;
        offset.z *= new_horizontal / horizontal;
        offset.y = length * std::sin(pitch);
    }
    camera.position = {camera.target.x + offset.x * player.zoom,
                       camera.target.y + offset.y * player.zoom,
                       camera.target.z + offset.z * player.zoom};
    return camera;
}

void Frame() {
    Player& player = g_player;
    if (!player.ready) return;
    StepPlay(player);
    int width = 0, height = 0;
    emscripten_get_canvas_element_size("#canvas", &width, &height);
    if (width <= 0 || height <= 0) return;
    glViewport(0, 0, width, height);
    glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glUseProgram(player.program);

    const float aspect =
        static_cast<float>(width) / static_cast<float>(height);
    const roe::Camera camera = ApplyOrbit(
        FrameCamera(player.document, player.entities, aspect), player);
    roe::Mat4 view{}, projection{};
    if (!camera.ViewMatrix(view) || !camera.ProjectionMatrix(aspect, projection))
        return;
    const std::array<float, 16> vp = ToWebGlClip(projection * view);

    const GLint loc_mvp = glGetUniformLocation(player.program, "u_mvp");
    const GLint loc_model = glGetUniformLocation(player.program, "u_model");
    const GLint loc_base = glGetUniformLocation(player.program, "u_base_color");
    const GLint loc_metallic = glGetUniformLocation(player.program, "u_metallic");
    const GLint loc_roughness =
        glGetUniformLocation(player.program, "u_roughness");
    const GLint loc_overlay = glGetUniformLocation(player.program, "u_overlay");
    const GLint loc_has_texture =
        glGetUniformLocation(player.program, "u_has_texture");
    const GLint loc_camera = glGetUniformLocation(player.program, "u_camera");
    glUniform3f(loc_camera, camera.position.x, camera.position.y,
                camera.position.z);
    glUniform1i(glGetUniformLocation(player.program, "u_texture"), 0);
    glActiveTexture(GL_TEXTURE0);

    for (int pass = 0; pass < 2; ++pass) {
        const bool overlay_pass = pass == 1;
        if (overlay_pass) {
            glDisable(GL_DEPTH_TEST);
            glDepthMask(GL_FALSE);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        } else {
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LEQUAL);
            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
        }
        for (const GpuDraw& gpu : player.gpu) {
            if (gpu.overlay != overlay_pass) continue;
            const std::array<float, 16> mvp = Multiply(vp, gpu.model);
            glUniformMatrix4fv(loc_mvp, 1, GL_FALSE, mvp.data());
            glUniformMatrix4fv(loc_model, 1, GL_FALSE, gpu.model.data());
            glUniform4fv(loc_base, 1, gpu.base_color.data());
            glUniform1f(loc_metallic, gpu.metallic);
            glUniform1f(loc_roughness, gpu.roughness);
            glUniform1f(loc_overlay, gpu.overlay ? 1.0f : 0.0f);
            glUniform1f(loc_has_texture, gpu.texture ? 1.0f : 0.0f);
            glBindTexture(GL_TEXTURE_2D,
                          gpu.texture ? gpu.texture : player.white_texture);
            glBindVertexArray(gpu.vao);
            if (gpu.indexed)
                glDrawElements(GL_TRIANGLES, gpu.count, GL_UNSIGNED_INT,
                               nullptr);
            else
                glDrawArrays(GL_TRIANGLES, 0, gpu.count);
        }
    }
    glBindVertexArray(0);
}

}  // namespace

int main(int argc, char** argv) {
    const std::string scene_path =
        argc > 1 ? argv[1] : ROE_WEB_ENTRY_SCENE;
    Player& player = g_player;

    roe::SceneDocumentResult loaded = roe::LoadSceneDocumentFile(scene_path);
    if (!loaded.success) {
        std::fprintf(stderr, "ROE Web: cannot load scene %s: %s\n",
                     scene_path.c_str(), loaded.error.c_str());
        SetStatus("ROE Web: cannot load scene " + scene_path + ": " +
                  loaded.error);
        return 1;
    }
    player.document = std::move(loaded.document);
    std::string error;
    player.entities =
        roe::InstantiateSceneDocument(player.scene, player.document, error);
    if (!error.empty()) {
        std::fprintf(stderr, "ROE Web: scene instantiate failed: %s\n",
                     error.c_str());
        SetStatus("ROE Web: scene instantiate failed: " + error);
        return 1;
    }
    player.draws = roe::BuildMetalSceneDraws(player.document, player.entities,
                                             ROE_WEB_PROJECT_ROOT);
    for (const std::string& warning : player.draws.warnings)
        std::fprintf(stderr, "ROE Web: %s\n", warning.c_str());

    EmscriptenWebGLContextAttributes attrs;
    emscripten_webgl_init_context_attributes(&attrs);
    attrs.majorVersion = 2;
    attrs.minorVersion = 0;
    attrs.depth = EM_TRUE;
    attrs.alpha = EM_FALSE;
    attrs.antialias = EM_TRUE;
    const EMSCRIPTEN_WEBGL_CONTEXT_HANDLE context =
        emscripten_webgl_create_context("#canvas", &attrs);
    if (!context) {
        std::fprintf(stderr, "ROE Web: WebGL2 context creation failed\n");
        SetStatus("ROE Web: WebGL2 is not available in this browser.");
        return 1;
    }
    emscripten_webgl_make_context_current(context);

    const GLuint vertex = CompileShader(GL_VERTEX_SHADER, kVertexShader, error);
    const GLuint fragment =
        vertex ? CompileShader(GL_FRAGMENT_SHADER, kFragmentShader, error) : 0;
    if (!vertex || !fragment) {
        std::fprintf(stderr, "ROE Web: shader compile failed: %s\n",
                     error.c_str());
        SetStatus("ROE Web: shader compile failed: " + error);
        return 1;
    }
    player.program = glCreateProgram();
    glAttachShader(player.program, vertex);
    glAttachShader(player.program, fragment);
    glLinkProgram(player.program);
    GLint linked = 0;
    glGetProgramiv(player.program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[1024] = {};
        glGetProgramInfoLog(player.program, sizeof(log), nullptr, log);
        std::fprintf(stderr, "ROE Web: program link failed: %s\n", log);
        SetStatus(std::string("ROE Web: program link failed: ") + log);
        return 1;
    }
    if (!UploadDraws(player, error)) {
        std::fprintf(stderr, "ROE Web: %s\n", error.c_str());
        SetStatus("ROE Web: " + error);
        return 1;
    }
    std::string play_error;
    const bool playing = StartPlay(player, play_error);
    if (!playing) {
        std::fprintf(stderr, "ROE Web: Play failed: %s\n",
                     play_error.c_str());
    }
    emscripten_set_keydown_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW,
                                    &player, EM_FALSE, OnKey);
    emscripten_set_keyup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW,
                                  &player, EM_FALSE, OnKey);
    emscripten_set_blur_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW,
                                 &player, EM_FALSE, OnBlur);
    emscripten_set_mousedown_callback("#canvas", &player, EM_FALSE,
                                      OnMouse);
    // The title overlay covers the canvas; clicking it starts too.
    emscripten_set_mousedown_callback("#overlay", &player, EM_FALSE,
                                      OnMouse);
    emscripten_set_mouseup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW,
                                    &player, EM_FALSE, OnMouse);
    emscripten_set_mousemove_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW,
                                      &player, EM_FALSE, OnMouse);
    emscripten_set_wheel_callback("#canvas", &player, EM_FALSE, OnWheel);
    player.ready = true;
    std::printf("ROE Web: %s, %zu object(s), %zu draw(s), play %s\n",
                scene_path.c_str(), player.document.objects.size(),
                player.gpu.size(), playing ? "running" : "failed");
    SetStatus(playing ? "ROE Web: click or press any key to start"
                      : "ROE Web: Play failed: " + play_error);
    if (!playing) HideOverlay();
    emscripten_set_main_loop(Frame, 0, EM_FALSE);
    return 0;
}

#endif  // __EMSCRIPTEN__
