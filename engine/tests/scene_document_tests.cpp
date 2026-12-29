#include "roe_scene_c_api.h"
#include "roe_scene_document.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>

void require(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::abort(); }
}
bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

int main() {
    const std::string text = R"({
      "format": "roe-scene-preview", "version": 3,
      "viewport": {"cameraPosition": [8, 6, 10], "orbitTarget": [0, 0.7, 0],
                   "gridVisible": true},
      "objects": [
        {"name": "Cube 1", "type": "Mesh", "primitiveType": "cube",
         "position": [1, 0.8, -2], "rotation": [0, 1.5707963, 0],
         "scale": [2, 1, 1], "source": null, "parent": null, "id": 1},
        {"name": "Child", "type": "Mesh", "primitiveType": "sphere",
         "position": [0, 2, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1],
         "source": null, "parent": 1, "id": 2},
        {"name": "Model", "type": "Imported Model", "primitiveType": null,
         "position": [-3, 0, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1],
         "source": "Assets/robot.glb", "parent": null, "id": 3}
      ]})";
    const auto parsed = roe::ParseSceneDocument(text);
    require(parsed.success, "editor scene document parses");
    require(parsed.document.version == 3, "version read");
    require(parsed.document.has_camera, "viewport camera read");
    require(near(parsed.document.camera_position.x, 8.0f), "camera position read");
    require(parsed.document.objects.size() == 3, "three objects");
    require(parsed.document.objects[0].primitive_type == "cube", "primitive type read");
    require(parsed.document.objects[2].source == "Assets/robot.glb", "source read");
    require(parsed.document.objects[1].has_parent &&
                parsed.document.objects[1].parent == 1,
            "parent id read");

    roe::Scene scene("DocumentTest");
    std::string error;
    const auto entities = roe::InstantiateSceneDocument(scene, parsed.document, error);
    require(entities.size() == 3 && error.empty(), "document instantiates");
    require(scene.EntityCount() == 3, "native entity count");
    require(entities[1].Parent().Id() == entities[0].Id(), "hierarchy applied");
    // Rotation arrives in radians, native Transform stores degrees.
    require(near(entities[0].LocalTransform()->rotation.y, 90.0f),
            "rotation converted to degrees");
    // Child world position: parent at (1,0.8,-2) rotated 90 degrees about Y
    // with scale (2,1,1); child offset (0,2,0) stays vertical.
    const roe::Vec3 world = entities[1].WorldPosition();
    require(near(world.x, 1.0f) && near(world.y, 2.8f) && near(world.z, -2.0f),
            "child world position follows hierarchy");

    // Legacy version 2 stored world-space transforms: loading converts
    // the child to parent-local while keeping its world placement, and
    // serializing writes version 3.
    const auto legacy = roe::ParseSceneDocument(R"({
      "format": "roe-scene-preview", "version": 2,
      "objects": [
        {"name": "Parent", "position": [10, 0, 0], "rotation": [0, 0, 0],
         "scale": [1, 1, 1], "parent": null, "id": 1},
        {"name": "Child", "position": [12, 1, 0], "rotation": [0, 0, 0],
         "scale": [1, 1, 1], "parent": 1, "id": 2}
      ]})");
    require(legacy.success && legacy.document.version == 3,
            "legacy v2 document migrates to version 3");
    require(near(legacy.document.objects[1].position.x, 2.0f) &&
                near(legacy.document.objects[1].position.y, 1.0f),
            "legacy child world position converted to parent-local");
    {
        roe::Scene legacy_scene("LegacyTest");
        const auto legacy_entities =
            roe::InstantiateSceneDocument(legacy_scene, legacy.document, error);
        require(legacy_entities.size() == 2, "legacy document instantiates");
        const roe::Vec3 legacy_world = legacy_entities[1].WorldPosition();
        require(near(legacy_world.x, 12.0f) && near(legacy_world.y, 1.0f),
                "legacy child world placement preserved after migration");
        std::string legacy_out;
        require(roe::SerializeSceneDocument(legacy.document, legacy_out, error) &&
                    legacy_out.find("\"version\": 3") != std::string::npos,
                "migrated document serializes as version 3");
    }

    // Rejections: wrong format, wrong version, missing objects, bad JSON,
    // malformed transform, unknown parent, cycle.
    require(!roe::ParseSceneDocument(R"({"format":"other","version":2,"objects":[]})").success,
            "unknown format rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":9,"objects":[]})").success,
            "unknown version rejected");
    require(!roe::ParseSceneDocument(R"({"format":"roe-scene-preview","version":2})").success,
            "missing objects rejected");
    require(!roe::ParseSceneDocument("{not json").success, "invalid JSON rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"position":[1,2]}]})")
                 .success,
            "malformed transform rejected");
    const auto orphan = roe::ParseSceneDocument(
        R"({"format":"roe-scene-preview","version":2,"objects":[{"id":1,"parent":99}]})");
    require(orphan.success, "orphan document parses");
    roe::Scene orphan_scene("Orphan");
    require(roe::InstantiateSceneDocument(orphan_scene, orphan.document, error).empty() &&
                !error.empty(),
            "unknown parent rejected at instantiate");
    const auto cycle = roe::ParseSceneDocument(
        R"({"format":"roe-scene-preview","version":2,"objects":[{"id":1,"parent":2},{"id":2,"parent":1}]})");
    roe::Scene cycle_scene("Cycle");
    require(roe::InstantiateSceneDocument(cycle_scene, cycle.document, error).empty(),
            "hierarchy cycle rejected");

    // Empty scene and missing file.
    const auto empty = roe::ParseSceneDocument(
        R"({"format":"roe-scene-preview","version":1,"objects":[]})");
    require(empty.success && empty.document.objects.empty(), "empty v1 scene parses");
    require(!roe::LoadSceneDocumentFile("/nonexistent/scene.json").success,
            "missing file rejected");

    // Material: parse, instantiate as ECS component, save/reload round-trip.
    const std::string mat_json = R"({
      "format": "roe-scene-preview", "version": 2,
      "objects": [
        {"name": "ColorOnly", "type": "Mesh", "primitiveType": "cube",
         "position": [0, 0, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1],
         "id": 10, "material": {"baseColor": [0.25, 0.5, 0.75], "baseColorTexture": null}},
        {"name": "Textured", "type": "Mesh", "primitiveType": "plane",
         "position": [2, 0, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1],
         "id": 11, "material": {"baseColor": [1, 0.9, 0.8, 0.5], "baseColorTexture": "Assets/checker.ppm", "roughness": 0.35}}
      ]})";
    const auto mat_parsed = roe::ParseSceneDocument(mat_json);
    require(mat_parsed.success, "material scene parses");
    require(mat_parsed.document.objects[0].has_material &&
                !mat_parsed.document.objects[0].material.HasTexture(),
            "color-only material parsed");
    require(near(mat_parsed.document.objects[0].material.base_color[0], 0.25f) &&
                near(mat_parsed.document.objects[0].material.base_color[3], 1.0f) &&
                near(mat_parsed.document.objects[0].material.roughness, 1.0f),
            "3-component baseColor defaults alpha to 1 and roughness to 1");
    require(mat_parsed.document.objects[1].has_material &&
                mat_parsed.document.objects[1].material.base_color_texture == "Assets/checker.ppm",
            "textured material parsed");
    require(near(mat_parsed.document.objects[1].material.base_color[3], 0.5f) &&
                near(mat_parsed.document.objects[1].material.roughness, 0.35f),
            "4-component baseColor preserves alpha and explicit roughness");

    namespace fs = std::filesystem;
    const fs::path temp_dir = fs::temp_directory_path() / "roe-scene-doc-mat-tests";
    fs::remove_all(temp_dir);
    fs::create_directories(temp_dir / "Assets");
    const fs::path saved_path = temp_dir / "roundtrip.roe.scene.json";
    require(roe::SaveSceneDocumentFile(saved_path.string(), mat_parsed.document, error),
            "save scene document with materials");
    const auto reloaded = roe::LoadSceneDocumentFile(saved_path.string());
    require(reloaded.success && reloaded.document.objects.size() == 2,
            "reload saved scene document");

    // Atomic save: writing over an existing scene replaces it whole and
    // leaves no temporary file behind; a failed write keeps the original.
    require(roe::SaveSceneDocumentFile(saved_path.string(), parsed.document, error),
            "atomic save replaces existing scene");
    const auto replaced = roe::LoadSceneDocumentFile(saved_path.string());
    require(replaced.success && replaced.document.objects.size() == 3,
            "replaced scene loads with new contents");
    for (const auto& entry : fs::directory_iterator(temp_dir)) {
        require(entry.path().filename().string().find(".tmp-") == std::string::npos,
                "no temporary file left after atomic save");
    }
    require(!roe::WriteTextFileAtomically(
                (temp_dir / "missing" / "scene.json").string(), "{}", error),
            "atomic write into missing folder fails");
    require(roe::WriteTextFileAtomically(saved_path.string(), "sentinel", error),
            "atomic write over existing file");
    {
        std::ifstream in(saved_path);
        std::string contents((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
        require(contents == "sentinel", "atomic write replaced contents exactly");
    }
    // The empty scene a new editor project starts with must parse.
    const auto starter = roe::ParseSceneDocument(
        R"({"format":"roe-scene-preview","version":2,"viewport":{"cameraPosition":[8,6,10],"orbitTarget":[0,0.7,0],"gridVisible":true},"objects":[]})");
    require(starter.success && starter.document.objects.empty(),
            "new-project starter scene parses");
    roe::Scene mat_scene("MaterialRoundTrip");
    const auto mat_entities = roe::InstantiateSceneDocument(mat_scene, reloaded.document, error);
    require(mat_entities.size() == 2 && error.empty(), "instantiate reloaded material scene");
    const auto* c_mat = mat_entities[0].GetComponent<roe::Material>();
    const auto* t_mat = mat_entities[1].GetComponent<roe::Material>();
    require(c_mat != nullptr && !c_mat->HasTexture() &&
                near(c_mat->base_color[0], 0.25f) && near(c_mat->base_color[1], 0.5f) &&
                near(c_mat->base_color[2], 0.75f) && near(c_mat->base_color[3], 1.0f) &&
                near(c_mat->roughness, 1.0f),
            "color-only Material survives save/reload/instantiate");
    require(t_mat != nullptr && t_mat->base_color_texture == "Assets/checker.ppm" &&
                near(t_mat->base_color[1], 0.9f) && near(t_mat->base_color[3], 0.5f) &&
                near(t_mat->roughness, 0.35f),
            "textured Material and roughness survive save/reload/instantiate");

    // A version 1 document carrying material must serialize as version 3,
    // so older readers cannot silently drop the material or misread
    // parent-local transforms as world-space.
    const auto v1_mat = roe::ParseSceneDocument(
        R"({"format":"roe-scene-preview","version":1,"objects":[{"name":"Box","material":{"baseColor":[1,0,0],"baseColorTexture":null}}]})");
    require(v1_mat.success, "v1 document with material parses");
    std::string v1_out;
    require(roe::SerializeSceneDocument(v1_mat.document, v1_out, error),
            "serialize v1 document with material");
    require(v1_out.find("\"version\": 3") != std::string::npos,
            "material forces serialized version 3");

    // Material through the C ABI (editor/Tauri sync path).
    RoeSceneHandle c_scene = RoeScene_Create("MaterialCApi");
    require(c_scene != nullptr, "C ABI scene created");
    const RoeSceneEntity c_entity = RoeScene_CreateEntity(c_scene, "Box");
    require(c_entity != 0, "C ABI entity created");
    float cr = 0, cg = 0, cb = 0, ca = 0, c_rough = -1.0f;
    char c_texture[256] = {};
    require(RoeScene_GetMaterial(c_scene, c_entity, &cr, &cg, &cb, &ca, c_texture,
                                 sizeof(c_texture)) == 0,
            "C ABI entity starts without material");
    require(RoeScene_SetMaterialRoughness(c_scene, c_entity, 0.5f) == 0,
            "C ABI rejects roughness before material exists");
    require(RoeScene_SetMaterial(c_scene, c_entity, 0.2f, 0.4f, 0.8f, 1.0f,
                                 "Assets/checker.ppm") == 1,
            "C ABI set material");
    require(RoeScene_GetMaterial(c_scene, c_entity, &cr, &cg, &cb, &ca, c_texture,
                                 sizeof(c_texture)) == 1 &&
                near(cr, 0.2f) && near(cg, 0.4f) && near(cb, 0.8f) && near(ca, 1.0f) &&
                std::string(c_texture) == "Assets/checker.ppm",
            "C ABI material round-trips");
    require(RoeScene_GetMaterialRoughness(c_scene, c_entity, &c_rough) == 1 &&
                near(c_rough, 1.0f),
            "C ABI material roughness defaults to 1");
    require(RoeScene_SetMaterialRoughness(c_scene, c_entity, 0.25f) == 1 &&
                RoeScene_GetMaterialRoughness(c_scene, c_entity, &c_rough) == 1 &&
                near(c_rough, 0.25f),
            "C ABI material roughness round-trips");
    require(RoeScene_SetMaterialRoughness(c_scene, c_entity, -0.1f) == 0 &&
                RoeScene_SetMaterialRoughness(c_scene, c_entity, 1.5f) == 0 &&
                RoeScene_GetMaterialRoughness(c_scene, c_entity, &c_rough) == 1 &&
                near(c_rough, 0.25f),
            "C ABI rejects out-of-range roughness without overwriting");
    require(RoeScene_SetMaterial(c_scene, c_entity, 2.0f, 0.0f, 0.0f, 1.0f, nullptr) == 0,
            "C ABI rejects out-of-range material color");
    require(RoeScene_SetMaterial(c_scene, c_entity, 1.0f, 1.0f, 1.0f, 1.0f,
                                 "../outside.ppm") == 0,
            "C ABI rejects escaping texture reference");
    require(RoeScene_ClearMaterial(c_scene, c_entity) == 1 &&
                RoeScene_GetMaterial(c_scene, c_entity, nullptr, nullptr, nullptr, nullptr,
                                     nullptr, 0) == 0,
            "C ABI clear material");
    RoeScene_Destroy(c_scene);

    // Malformed material rejections.
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"material":"bad"}]})")
                 .success,
            "non-object material rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"material":{"baseColor":[1.5,0,0]}}]})")
                 .success,
            "out-of-range baseColor rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"material":{"baseColor":[0.5,0.5]}}]})")
                 .success,
            "wrong baseColor length rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"material":{"baseColorTexture":123}}]})")
                 .success,
            "non-string baseColorTexture rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"material":{"roughness":-0.1}}]})")
                 .success,
            "negative roughness rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"material":{"roughness":1.5}}]})")
                 .success,
            "roughness above 1 rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"material":{"roughness":"bad"}}]})")
                 .success,
            "non-number roughness rejected");
    {
        roe::SceneDocument bad_rough_doc = mat_parsed.document;
        bad_rough_doc.objects[0].material.roughness = 1.25f;
        std::string bad_out;
        require(!roe::SerializeSceneDocument(bad_rough_doc, bad_out, error),
                "serialize rejects out-of-range roughness");
    }

    // Texture reference containment checks.
    const fs::path tex_file = temp_dir / "Assets" / "checker.ppm";
    { std::ofstream(tex_file, std::ios::binary) << "P6\n1 1\n255\n\xff\x00\x00"; }
    const fs::path outside_file = temp_dir / "outside.ppm";
    { std::ofstream(outside_file, std::ios::binary) << "P6\n1 1\n255\n\x00\xff\x00"; }
    require(roe::ResolveTextureAssetPath(temp_dir.string(), "Assets/checker.ppm").Ok(),
            "valid Assets/ texture resolves");
    require(roe::ResolveTextureAssetPath(temp_dir.string(), "checker.ppm").Ok(),
            "bare texture name resolves under Assets/");
    require(roe::ResolveTextureAssetPath(temp_dir.string(), "Assets/missing.ppm").status ==
                roe::TextureRefStatus::MissingFile,
            "missing texture reported as MissingFile");
    require(roe::ResolveTextureAssetPath(temp_dir.string(), "../outside.ppm").status ==
                roe::TextureRefStatus::OutsideProject,
            "parent traversal rejected as OutsideProject");
    require(roe::ResolveTextureAssetPath(temp_dir.string(), outside_file.string()).status ==
                roe::TextureRefStatus::OutsideProject,
            "absolute path rejected as OutsideProject");
    require(roe::ResolveTextureAssetPath(temp_dir.string(), "Assets/bad.tga").status ==
                roe::TextureRefStatus::UnsupportedFormat,
            "unsupported texture format rejected");
#ifndef _WIN32
    const fs::path escape_link = temp_dir / "Assets" / "link.ppm";
    std::error_code ec;
    fs::create_symlink(outside_file, escape_link, ec);
    if (!ec) {
        require(roe::ResolveTextureAssetPath(temp_dir.string(), "Assets/link.ppm").status ==
                    roe::TextureRefStatus::OutsideProject,
                "symlink escaping Assets/ rejected as OutsideProject");
    }
    // Assets itself as a symlink to outside the project must not smuggle
    // external files in as valid project textures.
    const fs::path link_project = temp_dir / "link-project";
    const fs::path link_outside = temp_dir / "link-outside";
    fs::create_directories(link_project);
    fs::create_directories(link_outside);
    { std::ofstream(link_outside / "tex.ppm", std::ios::binary) << "P6\n1 1\n255\n\xff\x00\x00"; }
    std::error_code assets_ec;
    fs::create_directory_symlink(link_outside, link_project / "Assets", assets_ec);
    if (!assets_ec) {
        require(roe::ResolveTextureAssetPath(link_project.string(), "Assets/tex.ppm").status ==
                    roe::TextureRefStatus::OutsideProject,
                "Assets symlink escaping project rejected as OutsideProject");
    }
#endif
    // Broken numbers and escaping references are rejected at parse time,
    // not truncated or written back as invalid JSON.
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":1.9,"objects":[]})").success,
            "fractional version rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"id":1.5}]})").success,
            "fractional id rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"id":1e30}]})").success,
            "huge id rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"id":1,"parent":2.5}]})").success,
            "fractional parent rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"id":1},{"id":1}]})").success,
            "duplicate id rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"position":[1e300,0,0]}]})").success,
            "transform overflowing float rejected instead of becoming inf");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"material":{"baseColorTexture":"../../secret.png"}}]})").success,
            "texture reference escaping the project rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":2,"objects":[{"source":"../evil.glb"}]})").success,
            "model source escaping the project rejected");

    // Unknown fields survive load -> save (newer-editor settings are not
    // silently erased), including viewport gridVisible.
    const auto with_extras = roe::ParseSceneDocument(
        R"({"format":"roe-scene-preview","version":2,"futureTop":{"a":1},)"
        R"("viewport":{"cameraPosition":[1,2,3],"orbitTarget":[0,0,0],"gridVisible":false},)"
        R"("objects":[{"name":"Cube","id":1,"futureObject":"keep",)"
        R"("material":{"baseColor":[1,1,1,1],"futureMaterial":true}}]})");
    require(with_extras.success, "document with unknown fields parses");
    std::string serialized;
    std::string serialize_error;
    require(roe::SerializeSceneDocument(with_extras.document, serialized,
                                        serialize_error),
            "document with unknown fields serializes");
    require(serialized.find("\"futureTop\"") != std::string::npos &&
                serialized.find("\"gridVisible\": false") != std::string::npos &&
                serialized.find("\"futureObject\": \"keep\"") != std::string::npos &&
                serialized.find("\"futureMaterial\": true") != std::string::npos,
            "unknown fields preserved through save");
    require(roe::ParseSceneDocument(serialized).success,
            "serialized document with unknown fields re-parses");

    // Serializing a non-finite transform is refused, never written as inf.
    roe::SceneDocument broken;
    broken.version = 2;
    roe::SceneDocumentObject broken_object;
    broken_object.position.x = std::numeric_limits<float>::infinity();
    broken.objects.push_back(broken_object);
    require(!roe::SerializeSceneDocument(broken, serialized, serialize_error),
            "non-finite transform refused at serialize");

    // 2D sprites (v0.7): parse, instantiate, save and reload preserve
    // texture, size, order, position and rotation; old files load unchanged.
    const std::string sprite_json = R"({
      "format": "roe-scene-preview", "version": 3,
      "objects": [
        {"name": "Backdrop", "type": "Sprite2D", "position": [0, 0, 0],
         "rotation": [0, 0, 0], "scale": [1, 1, 1], "id": 20,
         "sprite": {"texture": "Assets/background.png", "size": [8, 4.5], "order": -5,
                    "futureSprite": "keep"}},
        {"name": "Player", "type": "Sprite2D", "position": [1.5, -2, 0],
         "rotation": [0, 0, 0.7853982], "scale": [1, 1, 1], "id": 21,
         "sprite": {"texture": "Assets/player.jpg", "size": [2, 2], "order": 10}}
      ]})";
    const auto sprite_parsed = roe::ParseSceneDocument(sprite_json);
    require(sprite_parsed.success, "sprite scene parses");
    require(sprite_parsed.document.objects.size() == 2, "two sprite objects parsed");
    require(sprite_parsed.document.objects[0].has_sprite &&
                sprite_parsed.document.objects[0].sprite.texture == "Assets/background.png" &&
                near(sprite_parsed.document.objects[0].sprite.width, 8.0f) &&
                near(sprite_parsed.document.objects[0].sprite.height, 4.5f) &&
                sprite_parsed.document.objects[0].sprite.sort_order == -5,
            "sprite texture, size and order parsed");
    require(sprite_parsed.document.objects[1].has_sprite &&
                near(sprite_parsed.document.objects[1].position.x, 1.5f) &&
                near(sprite_parsed.document.objects[1].rotation_radians.z, 0.7853982f),
            "sprite transform parsed");
    {
        roe::Scene sprite_scene("SpriteDoc");
        const auto sprite_entities =
            roe::InstantiateSceneDocument(sprite_scene, sprite_parsed.document, error);
        require(sprite_entities.size() == 2 && error.empty(), "sprite scene instantiates");
        const auto* backdrop = sprite_entities[0].GetComponent<roe::Sprite2D>();
        const auto* player = sprite_entities[1].GetComponent<roe::Sprite2D>();
        require(backdrop != nullptr && backdrop->texture == "Assets/background.png" &&
                    near(backdrop->width, 8.0f) && near(backdrop->height, 4.5f) &&
                    backdrop->sort_order == -5,
                "sprite component instantiates with document values");
        require(player != nullptr && player->sort_order == 10 &&
                    near(player->width, 2.0f) &&
                    near(sprite_entities[1].LocalTransform()->rotation.z, 45.0f),
                "sprite transform and order instantiate");
    }
    {
        const fs::path sprite_project = fs::temp_directory_path() / "roe-sprite-doc-tests";
        fs::remove_all(sprite_project);
        fs::create_directories(sprite_project / "Assets");
        { std::ofstream(sprite_project / "Assets" / "background.png", std::ios::binary) << "x"; }
        const fs::path sprite_path = sprite_project / "sprite.roe.scene.json";
        require(roe::SaveSceneDocumentFile(sprite_path.string(), sprite_parsed.document, error),
                "save sprite scene document");
        const auto sprite_reloaded = roe::LoadSceneDocumentFile(sprite_path.string());
        require(sprite_reloaded.success && sprite_reloaded.document.objects.size() == 2,
                "reload sprite scene document");
        const auto& before0 = sprite_parsed.document.objects[0];
        const auto& after0 = sprite_reloaded.document.objects[0];
        const auto& before1 = sprite_parsed.document.objects[1];
        const auto& after1 = sprite_reloaded.document.objects[1];
        require(after0.has_sprite && after0.sprite.texture == before0.sprite.texture &&
                    after0.sprite.width == before0.sprite.width &&
                    after0.sprite.height == before0.sprite.height &&
                    after0.sprite.sort_order == before0.sprite.sort_order &&
                    after0.position.x == before0.position.x &&
                    after0.position.y == before0.position.y &&
                    after0.rotation_radians.z == before0.rotation_radians.z,
                "first sprite is identical after save/reload");
        require(after1.has_sprite && after1.sprite.texture == before1.sprite.texture &&
                    after1.sprite.width == before1.sprite.width &&
                    after1.sprite.height == before1.sprite.height &&
                    after1.sprite.sort_order == before1.sprite.sort_order &&
                    after1.position.x == before1.position.x &&
                    after1.position.y == before1.position.y &&
                    after1.rotation_radians.z == before1.rotation_radians.z,
                "second sprite is identical after save/reload");
        std::string serialized_once, serialized_twice;
        require(roe::SerializeSceneDocument(sprite_parsed.document, serialized_once, error) &&
                    roe::SerializeSceneDocument(sprite_reloaded.document, serialized_twice,
                                                error) &&
                    serialized_once == serialized_twice,
                "sprite scene serializes identically after reload");
        require(serialized_once.find("\"sprite\"") != std::string::npos &&
                    serialized_once.find("\"futureSprite\": \"keep\"") != std::string::npos &&
                    serialized_once.find("\"version\": 3") != std::string::npos,
                "sprite is written and unknown sprite fields survive save");
        // Old documents without a sprite still load and gain no sprite key.
        const auto old = roe::ParseSceneDocument(
            R"({"format":"roe-scene-preview","version":2,"objects":[{"name":"Cube","position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]}]})");
        require(old.success && !old.document.objects[0].has_sprite,
                "old document without sprite loads unchanged");
        std::string old_out;
        require(roe::SerializeSceneDocument(old.document, old_out, error) &&
                    old_out.find("\"sprite\"") == std::string::npos,
                "old document does not gain a sprite on save");
        // Legacy world-space document with a sprite migrates without losing it.
        const auto legacy_sprite = roe::ParseSceneDocument(R"({
          "format":"roe-scene-preview","version":2,"objects":[
            {"name":"Parent","position":[10,0,0],"rotation":[0,0,0],"scale":[1,1,1],"id":1},
            {"name":"ChildSprite","position":[12,1,0],"rotation":[0,0,0],"scale":[1,1,1],"id":2,"parent":1,
             "sprite":{"texture":"Assets/hero.png","size":[1,2],"order":3}}]})");
        require(legacy_sprite.success && legacy_sprite.document.objects[1].has_sprite &&
                    legacy_sprite.document.objects[1].sprite.sort_order == 3 &&
                    near(legacy_sprite.document.objects[1].position.x, 2.0f),
                "legacy document migrates while keeping sprite data");
        fs::remove_all(sprite_project);
    }
    // Broken sprite references and values are rejected with clear errors.
    auto reject_sprite = [](const std::string& sprite_text, const char* needle) {
        const auto parsed_doc = roe::ParseSceneDocument(
            R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"S","sprite":)" + sprite_text + R"(}]})");
        require(!parsed_doc.success, "broken sprite rejected");
        if (needle) require(parsed_doc.error.find(needle) != std::string::npos,
                            "sprite error names the problem");
    };
    reject_sprite(R"({"texture":"../secret.png"})", "outside");
    reject_sprite(R"({"texture":"/abs/secret.png"})", "outside");
    reject_sprite(R"({"texture":"C:\\secret.png"})", "outside");
    reject_sprite(R"({"texture":"Assets/../secret.png"})", "outside");
    reject_sprite(R"({"texture":""})", "sprite texture");
    reject_sprite(R"({"texture":123})", "sprite texture");
    reject_sprite(R"({"texture":"Assets/sprite.tga"})", "unsupported");
    reject_sprite(R"({"texture":null})", "sprite texture");
    reject_sprite(R"("not-an-object")", "sprite");
    reject_sprite(R"({"texture":"Assets/a.png","size":[0,1]})", "sprite size");
    reject_sprite(R"({"texture":"Assets/a.png","size":[-1,1]})", "sprite size");
    reject_sprite(R"({"texture":"Assets/a.png","size":[1e300,1]})", "sprite size");
    reject_sprite(R"({"texture":"Assets/a.png","size":[1001,1]})", "sprite size");
    reject_sprite(R"({"texture":"Assets/a.png","size":[1]})", "sprite size");
    reject_sprite(R"({"texture":"Assets/a.png","size":["x",1]})", "sprite size");
    reject_sprite(R"({"texture":"Assets/a.png","order":1.5})", "sprite order");
    reject_sprite(R"({"texture":"Assets/a.png","order":1e30})", "sprite order");
    reject_sprite(R"({"texture":"Assets/a.png","order":1000001})", "sprite order");
    reject_sprite(R"({"texture":"Assets/a.png","order":"front"})", "sprite order");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"S","position":[1e30,0,0],"sprite":{"texture":"Assets/a.png"}}]})")
                 .success,
            "non-finite sprite position rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"S","rotation":[0,0,1e30],"sprite":{"texture":"Assets/a.png"}}]})")
                 .success,
            "out-of-range sprite rotation rejected");
    require(!roe::ParseSceneDocument(
                 R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"S","scale":[1e30,1,1],"sprite":{"texture":"Assets/a.png"}}]})")
                 .success,
            "out-of-range sprite scale rejected");
    // A broken sprite constructed programmatically is refused on save.
    {
        roe::SceneDocument bad_sprite_doc;
        bad_sprite_doc.version = 3;
        roe::SceneDocumentObject bad_obj;
        bad_obj.name = "BadSprite";
        bad_obj.has_sprite = true;
        bad_obj.sprite.texture = "../outside.png";
        bad_sprite_doc.objects.push_back(bad_obj);
        std::string bad_out, bad_error;
        require(!roe::SerializeSceneDocument(bad_sprite_doc, bad_out, bad_error) &&
                    bad_error.find("outside") != std::string::npos,
                "sprite escaping reference refused at serialize");
        bad_obj.sprite.texture = "Assets/a.png";
        bad_obj.sprite.width = std::numeric_limits<float>::infinity();
        bad_sprite_doc.objects[0] = bad_obj;
        require(!roe::SerializeSceneDocument(bad_sprite_doc, bad_out, bad_error),
                "non-finite sprite size refused at serialize");
        bad_obj.sprite.width = 1.0f;
        bad_obj.rotation_radians.z = 1e30f;
        bad_sprite_doc.objects[0] = bad_obj;
        require(!roe::SerializeSceneDocument(bad_sprite_doc, bad_out, bad_error),
                "out-of-range sprite rotation refused at serialize");
    }


    // 2D text (v0.7): parse, instantiate, save/reload, unknown fields,
    // broken values and Japanese rejection.
    {
        const std::string text_json = R"({
          "format": "roe-scene-preview", "version": 3,
          "objects": [
            {"name": "Score", "type": "2D Text", "position": [0, 3, 0],
             "rotation": [0, 0, 0], "scale": [1, 1, 1], "id": 30,
             "text": {"text": "SCORE 100", "size": 0.8, "order": 10,
                      "color": [1, 0.9, 0.2, 1], "futureText": "keep"}},
            {"name": "Plain", "type": "Mesh", "position": [0, 0, 0],
             "rotation": [0, 0, 0], "scale": [1, 1, 1], "id": 31}
          ]})";
        const auto text_parsed = roe::ParseSceneDocument(text_json);
        require(text_parsed.success, "text scene parses");
        require(text_parsed.document.objects[0].has_text &&
                    text_parsed.document.objects[0].text.text == "SCORE 100" &&
                    near(text_parsed.document.objects[0].text.size, 0.8f) &&
                    text_parsed.document.objects[0].text.sort_order == 10 &&
                    near(text_parsed.document.objects[0].text.color[1], 0.9f),
                "text fields parsed");
        require(!text_parsed.document.objects[1].has_text,
                "plain object has no text");
        roe::Scene text_scene("TextDoc");
        const auto text_entities =
            roe::InstantiateSceneDocument(text_scene, text_parsed.document, error);
        require(text_entities.size() == 2 && error.empty(),
                "text scene instantiates");
        const auto* label = text_entities[0].GetComponent<roe::Text2D>();
        require(label != nullptr && label->text == "SCORE 100" &&
                    label->sort_order == 10,
                "text component instantiates");
        std::string text_out;
        require(roe::SerializeSceneDocument(text_parsed.document, text_out, error),
                "text scene serializes");
        require(text_out.find("\"text\"") != std::string::npos &&
                    text_out.find("\"futureText\": \"keep\"") != std::string::npos,
                "text written and unknown text fields survive");
        const auto text_reloaded = roe::ParseSceneDocument(text_out);
        require(text_reloaded.success &&
                    text_reloaded.document.objects[0].has_text &&
                    text_reloaded.document.objects[0].text.text == "SCORE 100",
                "text identical after save/reload");
        // C API round-trip.
        RoeSceneHandle handle = RoeScene_Create("TextApi");
        require(handle != nullptr, "text C API scene");
        const RoeSceneEntity entity = RoeScene_CreateEntity(handle, "Label");
        require(RoeScene_SetText(handle, entity, "WIN!", 1.5f, 7,
                                 1.0f, 1.0f, 0.0f, 1.0f) == 1,
                "C API set text");
        char buf[64] = {};
        float back_size = 0.0f;
        int32_t back_order = 0;
        float r = 0, g = 0, b = 0, a = 0;
        require(RoeScene_GetText(handle, entity, buf, sizeof(buf), &back_size,
                                 &back_order, &r, &g, &b, &a) == 1 &&
                    std::string(buf) == "WIN!" && near(back_size, 1.5f) &&
                    back_order == 7 && near(g, 1.0f) && near(b, 0.0f),
                "C API get text readback");
        require(RoeScene_SetText(handle, entity, "\xe3\x81\x82", 1.0f, 0,
                                 1.0f, 1.0f, 1.0f, 1.0f) == 0,
                "C API rejects Japanese text for now");
        require(RoeScene_ClearText(handle, entity) == 1 &&
                    RoeScene_GetText(handle, entity, buf, sizeof(buf),
                                     nullptr, nullptr, nullptr, nullptr,
                                     nullptr, nullptr) == 0,
                "C API clear text");
        RoeScene_Destroy(handle);
        // Broken text values rejected with clear errors.
        auto reject_text = [](const std::string& text_value, const char* needle) {
            const auto parsed_doc = roe::ParseSceneDocument(
                R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"T","text":)" +
                text_value + R"(}]})");
            require(!parsed_doc.success, "broken text rejected");
            if (needle) require(parsed_doc.error.find(needle) != std::string::npos,
                                "text error names the problem");
        };
        reject_text(R"({"text":""})", "text");
        reject_text(R"({"text":123})", "text");
        reject_text(R"("not-an-object")", "text");
        reject_text(R"({"text":"OK","size":0})", "text size");
        reject_text(R"({"text":"OK","size":1001})", "text size");
        reject_text(R"({"text":"OK","order":1.5})", "text order");
        reject_text(R"({"text":"OK","color":[2,0,0]})", "text color");
        reject_text("{\"text\":\"\xe3\x81\x82\"}", "Japanese");
        // plane2d physics flag round-trips.
        const auto plane = roe::ParseSceneDocument(R"({
          "format":"roe-scene-preview","version":3,"objects":[
            {"name":"Hero","position":[0,1,0],"rotation":[0,0,0],
             "scale":[1,1,1],"id":1,
             "physics":{"static":false,"plane2d":true,"shape":"box",
                        "halfExtents":[0.5,0.5,0.5]}}]})");
        require(plane.success &&
                    plane.document.objects[0].physics.plane2d,
                "plane2d physics flag parsed");
        std::string plane_out;
        require(roe::SerializeSceneDocument(plane.document, plane_out, error) &&
                    plane_out.find("\"plane2d\": true") != std::string::npos,
                "plane2d physics flag written");
    }

    // Failed instantiation leaves no ghost entities behind.
    require(orphan_scene.EntityCount() == 0,
            "failed instantiation cleans up created entities");
    require(cycle_scene.EntityCount() == 0,
            "cycle failure cleans up created entities");

#ifndef _WIN32
    // Writing through a symlink is refused so a linked scene file cannot
    // overwrite a file outside the project.
    const fs::path link_target = temp_dir / "outside-scene.json";
    { std::ofstream(link_target) << "original"; }
    const fs::path link_scene = temp_dir / "linked-scene.json";
    std::error_code link_ec;
    fs::create_symlink(link_target, link_scene, link_ec);
    if (!link_ec) {
        std::string write_error;
        require(!roe::WriteTextFileAtomically(link_scene.string(), "replaced",
                                              write_error),
                "atomic write through symlink refused");
        std::ifstream kept(link_target);
        std::string kept_text;
        kept >> kept_text;
        require(kept_text == "original", "symlink target untouched");
    }
#endif
    fs::remove_all(temp_dir);

    std::cout << "scene document tests passed\n";
    return 0;
}
