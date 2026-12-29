#pragma once
#include "roe_material.h"
#include "roe_scene.h"
#include "roe_sprite.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>
namespace roe {
// Editor scene document ("roe-scene-preview") as saved by the editor and
// validated by the Tauri shell. Version 3 stores each object's transform
// in its parent's space (local), matching the native Scene and the editor
// viewport hierarchy; version 1/2 documents stored world-space transforms
// and are converted to local on load, preserving world placement.
// Rotation is radians in the document (Three.js editor space); entities
// built into a Scene carry degrees, matching the native Transform
// convention. Serializing always writes version 3.
// A field this version does not understand, kept verbatim (key plus its
// JSON value text) so load -> save does not silently erase settings
// written by a newer editor.
struct SceneDocumentExtraField {
    std::string key;
    std::string json_value;
};
// Optional physics data (spec v0.6). Stored as a "physics" object on the
// scene object; documents without it (every older file) load unchanged,
// and older readers keep it verbatim through extra_fields, so the
// document version stays 3.
struct SceneDocumentPhysics {
    bool is_static = false;
    float mass = 1.0f;
    float restitution = 0.0f;
    float friction = 0.5f;
    Vec3 velocity{};
    bool use_gravity = true;
    std::string shape = "box"; // "box" | "sphere"
    Vec3 half_extents{0.5f, 0.5f, 0.5f};
    float radius = 0.5f;
    Vec3 offset{};
    // 2D plane constraint: Z position/velocity fixed, rotation Z only.
    // Sprite objects with physics are constrained automatically even when
    // this is false; the flag lets a plain object opt in explicitly.
    bool plane2d = false;
};
// Optional 2D sprite data (v0.7 2D foundation). Stored as a "sprite" object
// on the scene object; documents without it (every older file) load
// unchanged, and older readers keep it verbatim through extra_fields, so the
// document version stays 3. Position and rotation come from the object
// transform (rotation is radians, Z is the 2D rotation); size and order live
// here. texture is a portable reference inside the project Assets/ folder.
struct SceneDocumentSprite {
    std::string texture;
    float width = 1.0f;
    float height = 1.0f;
    std::int32_t sort_order = 0;
};
// Optional 2D flipbook sprite animation data (v0.7 animation foundation).
// Stored as a "spriteAnimation" object next to "sprite"; documents without
// it (every older file) load unchanged, older readers keep it verbatim
// through extra_fields, and the document version stays 3. frames are
// portable references inside the project Assets/ folder, cycled in order at
// fps. loop repeats the sequence; playing=false starts stopped. Playback
// position is runtime state and restarts at frame 0 on load.
struct SceneDocumentSpriteAnimation {
    std::vector<std::string> frames;
    float fps = 12.0f;
    bool loop = true;
    bool playing = true;
};
// Optional 2D text data (v0.7). Stored as a "text" object; older files
// without it load unchanged and older readers keep it verbatim.
struct SceneDocumentText {
    std::string text;
    float size = 1.0f;
    std::int32_t sort_order = 0;
    std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};
};
struct SceneDocumentObject {
    std::uint64_t id = 0;
    bool has_id = false;
    std::string name;
    std::string type;
    std::string primitive_type; // "cube" | "sphere" | "plane" | ""
    std::string source;         // portable "Assets/<name>" or ""
    Vec3 position{};
    Vec3 rotation_radians{};
    Vec3 scale{1, 1, 1};
    std::uint64_t parent = 0;
    bool has_parent = false;
    Material material{};
    bool has_material = false;
    SceneDocumentPhysics physics{};
    bool has_physics = false;
    SceneDocumentSprite sprite{};
    bool has_sprite = false;
    SceneDocumentSpriteAnimation sprite_animation{};
    bool has_sprite_animation = false;
    SceneDocumentText text{};
    bool has_text = false;
    std::vector<SceneDocumentExtraField> extra_fields;
    std::vector<SceneDocumentExtraField> material_extra_fields;
    std::vector<SceneDocumentExtraField> physics_extra_fields;
    std::vector<SceneDocumentExtraField> sprite_extra_fields;
    std::vector<SceneDocumentExtraField> sprite_animation_extra_fields;
    std::vector<SceneDocumentExtraField> text_extra_fields;
};
struct SceneDocument {
    int version = 0;
    bool has_camera = false;
    Vec3 camera_position{};
    Vec3 camera_target{};
    std::vector<SceneDocumentObject> objects;
    std::vector<SceneDocumentExtraField> extra_fields;
    std::vector<SceneDocumentExtraField> viewport_extra_fields;
};
struct SceneDocumentResult {
    bool success = false;
    std::string error;
    SceneDocument document;
};
SceneDocumentResult ParseSceneDocument(const std::string& text);
SceneDocumentResult LoadSceneDocumentFile(const std::string& path);
bool SerializeSceneDocument(const SceneDocument& document, std::string& out,
                            std::string& error);
bool SaveSceneDocumentFile(const std::string& path, const SceneDocument& document,
                           std::string& error);
// Writes text via a temporary file in the same folder, then replaces the
// target, so a crash or failure mid-write never destroys the previous
// file. Close failures are reported. Shared by scene saving and the CLI.
bool WriteTextFileAtomically(const std::string& path, const std::string& content,
                             std::string& error);
// Builds native entities (hierarchy and Material components included) for
// every document object. Returns entities parallel to document.objects;
// invalid on failure.
std::vector<Entity> InstantiateSceneDocument(Scene& scene, const SceneDocument& document,
                                             std::string& error);
} // namespace roe
