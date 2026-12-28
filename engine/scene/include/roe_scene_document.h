#pragma once
#include "roe_material.h"
#include "roe_scene.h"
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
    std::vector<SceneDocumentExtraField> extra_fields;
    std::vector<SceneDocumentExtraField> material_extra_fields;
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
