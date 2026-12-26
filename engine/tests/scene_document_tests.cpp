#include "roe_scene_document.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

void require(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::abort(); }
}
bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

int main() {
    const std::string text = R"({
      "format": "roe-scene-preview", "version": 2,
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
    require(parsed.document.version == 2, "version read");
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

    std::cout << "scene document tests passed\n";
    return 0;
}
