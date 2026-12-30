// Real Omni Engine native viewport, Apple edition: a real GLFW window
// whose content layer is a CAMetalLayer, presented by MetalPresenter.
// This is the Mac counterpart of the Vulkan viewport (main.cpp); the
// editor launches the same executable name with the same arguments.
// With --scene <file> [--project <dir>] it renders the editor's current
// scene document; without it, the demo ground + rotating cube.
// Run with --frames N to exit after N presented frames (smoke check).
//
// Honest limits: a real Mac screen is still unverified (CI has no
// display); imported GLB/glTF/FBX models render their real meshes
// when the asset bridge is linked, text is still a flat quad, and
// each substitution is printed. Play physics + WASD/Space match the
// Vulkan viewport.
#include "roe_api.h"
#include "roe_camera.h"
#include "roe_metal.h"
#include "roe_metal_scene.h"
#ifdef ROE_VIEWPORT_HAS_ASSETS
#include "roe_metal_asset_bridge.h"
#endif
#include "roe_play.h"
#include "roe_scene_document.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3native.h>

#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

void OnFramebufferResize(GLFWwindow* window, int width, int height) {
    auto* presenter =
        static_cast<roe::MetalPresenter*>(glfwGetWindowUserPointer(window));
    if (presenter)
        presenter->Resize(static_cast<std::uint32_t>(width < 0 ? 0 : width),
                          static_cast<std::uint32_t>(height < 0 ? 0 : height));
}

std::string ParentDir(const std::string& path) {
    const auto slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string{} : path.substr(0, slash);
}
std::string BaseName(const std::string& path) {
    const auto slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// Same framing as the Vulkan viewport: authored camera wins, pure-2D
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

} // namespace

int main(int argc, char** argv) {
    @autoreleasepool {
        long frame_limit = 0;  // 0 = run until the window closes
        std::string scene_path, project_root;
        for (int i = 1; i < argc; ++i) {
            if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
                frame_limit = std::strtol(argv[++i], nullptr, 10);
            } else if (std::strcmp(argv[i], "--scene") == 0 && i + 1 < argc) {
                scene_path = argv[++i];
            } else if (std::strcmp(argv[i], "--project") == 0 && i + 1 < argc) {
                project_root = argv[++i];
            } else if (std::strcmp(argv[i], "--help") == 0) {
                std::printf("usage: roe_native_viewport [--frames N] "
                            "[--scene <scene.json> [--project <dir>]]\n");
                return 0;
            } else {
                std::fprintf(stderr, "unknown argument: %s\n", argv[i]);
                return 2;
            }
        }
        // Load the editor scene before opening the window, so a bad
        // document fails fast instead of showing an empty window.
        roe::SceneDocument document;
        roe::Scene native_scene("NativeViewportScene");
        std::vector<roe::Entity> scene_entities;
        const bool scene_mode = !scene_path.empty();
        if (scene_mode) {
            const roe::SceneDocumentResult loaded =
                roe::LoadSceneDocumentFile(scene_path);
            if (!loaded.success) {
                std::fprintf(stderr, "native viewport: %s\n",
                             loaded.error.c_str());
                return 1;
            }
            document = loaded.document;
            std::string error;
            scene_entities =
                roe::InstantiateSceneDocument(native_scene, document, error);
            if (!document.objects.empty() && scene_entities.empty()) {
                std::fprintf(stderr, "native viewport: %s\n", error.c_str());
                return 1;
            }
            if (project_root.empty()) {
                const std::string dir = ParentDir(scene_path);
                project_root = BaseName(dir) == "Scenes" ? ParentDir(dir) : dir;
            }
            std::printf("native viewport: scene %s, %zu object(s), project %s\n",
                        scene_path.c_str(), document.objects.size(),
                        project_root.c_str());
        }

        if (!glfwInit()) {
            std::fprintf(stderr, "GLFW initialization failed (no display?)\n");
            return 1;
        }
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        GLFWwindow* window = glfwCreateWindow(
            1280, 720, "Real Omni Engine — Native Viewport (Metal)", nullptr,
            nullptr);
        if (!window) {
            std::fprintf(stderr, "failed to create the GLFW window\n");
            glfwTerminate();
            return 1;
        }
        NSWindow* ns_window = glfwGetCocoaWindow(window);
        NSView* content_view = [ns_window contentView];
        CAMetalLayer* metal_layer = [CAMetalLayer layer];
        [content_view setWantsLayer:YES];
        [content_view setLayer:metal_layer];
        [metal_layer setContentsScale:[ns_window backingScaleFactor]];

        int fb_width = 0, fb_height = 0;
        glfwGetFramebufferSize(window, &fb_width, &fb_height);
        roe::MetalPresenter presenter;
        std::string attach_error;
        if (!presenter.Attach((__bridge void*)metal_layer,
                              static_cast<std::uint32_t>(fb_width),
                              static_cast<std::uint32_t>(fb_height),
                              &attach_error)) {
            std::fprintf(stderr, "failed to attach Metal presenter: %s\n",
                         attach_error.c_str());
            glfwDestroyWindow(window);
            glfwTerminate();
            return 1;
        }
        glfwSetWindowUserPointer(window, &presenter);
        glfwSetFramebufferSizeCallback(window, OnFramebufferResize);
        const roe::MetalDeviceInfo device = roe::ProbeMetalDevice();
        std::printf("Real Omni Engine native viewport (Metal): %s, %ux%u\n",
                    device.available ? device.name.c_str() : "unknown device",
                    presenter.Width(), presenter.Height());

        roe::MetalSceneDrawList scene_draws;
        std::vector<std::array<float, 16>> base_models;
        roe::PlaySession play;
        bool play_active = false;
        if (scene_mode) {
#ifdef ROE_VIEWPORT_HAS_ASSETS
            scene_draws = roe::BuildMetalSceneDraws(
                document, scene_entities, project_root,
                roe::MakeMetalModelLoader());
#else
            scene_draws = roe::BuildMetalSceneDraws(document, scene_entities, project_root);
#endif
            for (const std::string& warning : scene_draws.warnings)
                std::fprintf(stderr, "native viewport: %s\n", warning.c_str());
            for (const roe::MetalMeshDraw& draw : scene_draws.draws)
                base_models.push_back(draw.model);
            std::string play_error;
            play_active = play.Start(document, 0, project_root, play_error);
            if (play_active && play.BodyCount() > 0)
                std::printf(
                    "native viewport: play physics on (%zu bodies, WASD + "
                    "Space)\n",
                    play.BodyCount());
            else if (!play_active)
                std::fprintf(stderr, "native viewport: play physics off: %s\n",
                             play_error.c_str());
            std::printf("native viewport: %zu draw(s)\n",
                        scene_draws.draws.size());
        }

        long presented = 0;
        double last_time = glfwGetTime();
        while (!glfwWindowShouldClose(window)) {
            glfwPollEvents();
            const double now = glfwGetTime();
            const float dt = static_cast<float>(now - last_time);
            last_time = now;
            if (play_active && dt > 0.0f) {
                roe_set_key_state(ROE_KEY_W,
                                  glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS);
                roe_set_key_state(ROE_KEY_S,
                                  glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS);
                roe_set_key_state(ROE_KEY_A,
                                  glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS);
                roe_set_key_state(ROE_KEY_D,
                                  glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS);
                roe_set_key_state(
                    ROE_KEY_SPACE,
                    glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS);
                std::array<bool, 10> keys{};
                for (int k = 0; k < 10; ++k)
                    keys[static_cast<std::size_t>(k)] =
                        roe_is_key_down(static_cast<RoeKey>(k));
                if (play.Step(std::min(dt, 0.05f),
                              roe::PlayInput::FromKeyStates(keys))) {
                    const roe::SceneDocument& played = play.Document();
                    for (std::size_t d = 0; d < scene_draws.draws.size(); ++d) {
                        const std::size_t i = scene_draws.draw_object_index[d];
                        if (i >= played.objects.size()) continue;
                        scene_draws.draws[d].model = base_models[d];
                        scene_draws.draws[d].model[12] +=
                            played.objects[i].position.x -
                            document.objects[i].position.x;
                        scene_draws.draws[d].model[13] +=
                            played.objects[i].position.y -
                            document.objects[i].position.y;
                        scene_draws.draws[d].model[14] +=
                            played.objects[i].position.z -
                            document.objects[i].position.z;
                    }
                }
            }
            if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
                glfwSetWindowShouldClose(window, GLFW_TRUE);
            int width = 0, height = 0;
            glfwGetFramebufferSize(window, &width, &height);
            presenter.Resize(static_cast<std::uint32_t>(width < 0 ? 0 : width),
                             static_cast<std::uint32_t>(height < 0 ? 0 : height));
            if (width == 0 || height == 0) {  // minimized: wait, don't spin
                glfwWaitEvents();
                continue;
            }
            [metal_layer setContentsScale:[ns_window backingScaleFactor]];
            const float aspect =
                static_cast<float>(width) / static_cast<float>(height);
            const roe::Camera camera =
                FrameCamera(document, scene_entities, aspect);
            roe::Mat4 view{}, projection{};
            if (!camera.ViewMatrix(view) ||
                !camera.ProjectionMatrix(aspect, projection))
                break;
            const roe::Mat4 view_projection = projection * view;
            std::array<float, 16> view_projection_array{};
            for (int i = 0; i < 16; ++i)
                view_projection_array[static_cast<std::size_t>(i)] =
                    view_projection.values[i];
            const std::array<float, 3> camera_position{
                camera.position.x, camera.position.y, camera.position.z};
            roe::MetalSceneDrawList demo_draws;
            const roe::MetalSceneDrawList* active = &scene_draws;
            if (!scene_mode) {
                demo_draws =
                    roe::BuildMetalDemoDraws(static_cast<float>(glfwGetTime()));
                active = &demo_draws;
            }
            std::string present_error;
            const roe::MetalColor clear{0.05f, 0.06f, 0.08f, 1.0f};
            if (!presenter.PresentScene(
                    clear, active->draws.data(),
                    static_cast<std::uint32_t>(active->draws.size()),
                    view_projection_array, camera_position,
                    roe::RuntimeProfile::Recommended, &present_error)) {
                // A momentarily unavailable drawable (resize, occlusion)
                // is transient; anything else is a real failure.
                if (present_error.find("no Metal drawable") !=
                        std::string::npos ||
                    present_error.find("paused") != std::string::npos) {
                    glfwWaitEventsTimeout(0.05);
                    continue;
                }
                std::fprintf(stderr, "presentation failed: %s\n",
                             present_error.c_str());
                presenter.Detach();
                glfwDestroyWindow(window);
                glfwTerminate();
                return 1;
            }
            ++presented;
            if (frame_limit > 0 && presented >= frame_limit) break;
        }
        std::printf("presented %ld frame(s), closing\n", presented);
        presenter.Detach();
        glfwDestroyWindow(window);
        glfwTerminate();
        return presented > 0 || frame_limit == 0 ? 0 : 1;
    }
}
