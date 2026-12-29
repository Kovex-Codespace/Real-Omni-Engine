// Real Omni Engine native viewport: a real GLFW window presented by the
// engine's Vulkan swapchain path. This is the presentation surface the
// editor launches; it is not an image preview and does not use Three.js.
// With --scene <file> [--project <dir>] it renders the editor's current
// scene document (primitives at their transforms/hierarchy, imported
// models through the asset bridge when linked); without it, a demo cube.
// Run with --frames N to exit after N presented frames (smoke check).
#include "roe_camera.h"
#include "roe_image.h"
#include "roe_post_process.h"
#include "roe_tonemap.h"
#include "roe_api.h"
#include "roe_play.h"
#include "roe_scene_document.h"
#include "roe_sprite_renderer.h"
#include "roe_sprite_vulkan.h"
#include "roe_vulkan_backend.h"
#ifdef ROE_VIEWPORT_HAS_ASSETS
#include "roe_model_scene.h"
#include "roe_vulkan_asset_bridge.h"
#endif

#include <vulkan/vulkan.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

void OnFramebufferResize(GLFWwindow* window, int width, int height) {
    auto* backend = static_cast<roe::VulkanBackend*>(glfwGetWindowUserPointer(window));
    if (backend)
        backend->ResizePresentation(static_cast<std::uint32_t>(width < 0 ? 0 : width),
                                    static_cast<std::uint32_t>(height < 0 ? 0 : height));
}

// Colored (or white for Material modulation) cube, 24 vertices with per-face UVs.
roe::MeshHandle CreateCube(roe::VulkanBackend& backend, bool white_vertices = false) {
    struct Face { float n[3]; float r, g, b; };
    const Face faces[6] = {
        {{0, 0, 1}, 0.90f, 0.30f, 0.25f},  {{0, 0, -1}, 0.25f, 0.55f, 0.90f},
        {{1, 0, 0}, 0.30f, 0.85f, 0.40f},  {{-1, 0, 0}, 0.95f, 0.75f, 0.25f},
        {{0, 1, 0}, 0.75f, 0.40f, 0.90f},  {{0, -1, 0}, 0.35f, 0.80f, 0.85f},
    };
    roe::MeshVertex vertices[24]{};
    std::uint32_t indices[36]{};
    for (int f = 0; f < 6; ++f) {
        const float* n = faces[f].n;
        // Two tangent axes perpendicular to the face normal.
        float u[3] = {n[1], n[2], n[0]};
        float v[3] = {n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2],
                      n[0] * u[1] - n[1] * u[0]};
        const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        const float uvs[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
        for (int c = 0; c < 4; ++c) {
            auto& vertex = vertices[f * 4 + c];
            vertex.x = 0.5f * (n[0] + corners[c][0] * u[0] + corners[c][1] * v[0]);
            vertex.y = 0.5f * (n[1] + corners[c][0] * u[1] + corners[c][1] * v[1]);
            vertex.z = 0.5f * (n[2] + corners[c][0] * u[2] + corners[c][1] * v[2]);
            vertex.r = white_vertices ? 1.0f : faces[f].r;
            vertex.g = white_vertices ? 1.0f : faces[f].g;
            vertex.b = white_vertices ? 1.0f : faces[f].b;
            vertex.u = uvs[c][0];
            vertex.v = uvs[c][1];
        }
        const std::uint32_t base = static_cast<std::uint32_t>(f * 4);
        const std::uint32_t quad[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
        for (int i = 0; i < 6; ++i) indices[f * 6 + i] = quad[i];
    }
    return backend.CreateMesh(vertices, 24, indices, 36);
}

roe::MeshHandle CreateGround(roe::VulkanBackend& backend) {
    const roe::MeshVertex vertices[4] = {
        {-3.0f, -0.75f, -3.0f, 0.16f, 0.18f, 0.22f, 0.0f, 0.0f},
        { 3.0f, -0.75f, -3.0f, 0.16f, 0.18f, 0.22f, 1.0f, 0.0f},
        { 3.0f, -0.75f,  3.0f, 0.20f, 0.22f, 0.27f, 1.0f, 1.0f},
        {-3.0f, -0.75f,  3.0f, 0.20f, 0.22f, 0.27f, 0.0f, 1.0f},
    };
    const std::uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    return backend.CreateMesh(vertices, 4, indices, 6);
}

std::array<float, 16> RotationY(float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1};
}


roe::MeshHandle CreateSphere(roe::VulkanBackend& backend, bool white_vertices = false) {
    constexpr int kRings = 12, kSegments = 20;
    std::vector<roe::MeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    for (int ring = 0; ring <= kRings; ++ring) {
        const float v_coord = static_cast<float>(ring) / kRings;
        const float phi = 3.14159265f * v_coord;
        for (int seg = 0; seg <= kSegments; ++seg) {
            const float u_coord = static_cast<float>(seg) / kSegments;
            const float theta = 2.0f * 3.14159265f * u_coord;
            roe::MeshVertex v{};
            v.x = std::sin(phi) * std::cos(theta);
            v.y = std::cos(phi);
            v.z = std::sin(phi) * std::sin(theta);
            v.r = white_vertices ? 1.0f : 0.47f;
            v.g = white_vertices ? 1.0f : 0.66f;
            v.b = white_vertices ? 1.0f : 0.91f;
            v.u = u_coord;
            v.v = v_coord;
            vertices.push_back(v);
        }
    }
    for (int ring = 0; ring < kRings; ++ring)
        for (int seg = 0; seg < kSegments; ++seg) {
            const auto a = static_cast<std::uint32_t>(ring * (kSegments + 1) + seg);
            const auto b = a + kSegments + 1;
            indices.insert(indices.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
    return backend.CreateMesh(vertices.data(), static_cast<std::uint32_t>(vertices.size()),
                              indices.data(), static_cast<std::uint32_t>(indices.size()));
}

roe::MeshHandle CreatePlane(roe::VulkanBackend& backend, bool white_vertices = false) {
    const roe::MeshVertex vertices[4] = {
        {-0.5f, -0.5f, 0, white_vertices ? 1.0f : 0.40f, white_vertices ? 1.0f : 0.48f,
         white_vertices ? 1.0f : 0.58f, 0.0f, 1.0f},
        {0.5f, -0.5f, 0, white_vertices ? 1.0f : 0.40f, white_vertices ? 1.0f : 0.48f,
         white_vertices ? 1.0f : 0.58f, 1.0f, 1.0f},
        {0.5f, 0.5f, 0, white_vertices ? 1.0f : 0.46f, white_vertices ? 1.0f : 0.55f,
         white_vertices ? 1.0f : 0.65f, 1.0f, 0.0f},
        {-0.5f, 0.5f, 0, white_vertices ? 1.0f : 0.46f, white_vertices ? 1.0f : 0.55f,
         white_vertices ? 1.0f : 0.65f, 0.0f, 0.0f},
    };
    const std::uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    return backend.CreateMesh(vertices, 4, indices, 6);
}

std::array<float, 16> ToArray(const roe::Mat4& m) {
    std::array<float, 16> out{};
    for (int i = 0; i < 16; ++i) out[static_cast<std::size_t>(i)] = m.values[i];
    return out;
}

roe::Mat4 ScaleMatrix(float x, float y, float z) {
    roe::Mat4 m = roe::Mat4::Identity();
    m.values[0] = x; m.values[5] = y; m.values[10] = z;
    return m;
}

std::string ParentDir(const std::string& path) {
    const auto slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string{} : path.substr(0, slash);
}
std::string BaseName(const std::string& path) {
    const auto slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

roe::TextureHandle LoadMaterialTexture(
    roe::VulkanBackend& backend, const std::string& project_root, const std::string& ref,
    const std::string& object_name,
    std::unordered_map<std::string, roe::TextureHandle>& cache) {
    const auto check = roe::ResolveTextureAssetPath(project_root, ref);
    if (!check.Ok()) {
        std::fprintf(stderr, "native viewport: material texture rejected on '%s': %s\n",
                     object_name.c_str(), check.error.c_str());
        return {};
    }
    const auto existing = cache.find(check.resolved_path);
    if (existing != cache.end()) return existing->second;

    roe::ImageData image;
    std::string error;
    if (!roe::LoadImageFile(check.resolved_path, image, error)) {
        std::fprintf(stderr, "native viewport: failed to load texture '%s' on '%s': %s\n",
                     ref.c_str(), object_name.c_str(), error.c_str());
        return {};
    }
    const roe::TextureHandle handle =
        backend.CreateTexture(image.pixels.data(), image.width, image.height);
    if (!handle.IsValid()) {
        std::fprintf(stderr, "native viewport: GPU texture upload failed for '%s'\n",
                     ref.c_str());
        return {};
    }
    cache.emplace(check.resolved_path, handle);
    return handle;
}

#ifdef ROE_VIEWPORT_HAS_ASSETS
// Texture embedded in the model file itself (glTF/GLB image, FBX media).
roe::TextureHandle LoadEmbeddedTexture(
    roe::VulkanBackend& backend, const roe::ModelAsset& asset,
    std::int32_t texture_index, const std::string& cache_key,
    std::unordered_map<std::string, roe::TextureHandle>& cache) {
    if (texture_index < 0 ||
        texture_index >= static_cast<std::int32_t>(asset.textures.size()))
        return {};
    const auto existing = cache.find(cache_key);
    if (existing != cache.end()) return existing->second;
    const roe::ModelTexture& texture =
        asset.textures[static_cast<std::size_t>(texture_index)];
    roe::TextureHandle handle{};
    if (texture.IsRawRgba()) {
        handle = backend.CreateTexture(texture.bytes.data(), texture.width,
                                       texture.height);
    } else {
        roe::ImageData image;
        std::string error;
        if (!roe::DecodeImageBytes(texture.bytes.data(), texture.bytes.size(),
                                   image, error)) {
            std::fprintf(stderr,
                         "native viewport: embedded texture decode failed (%s): %s\n",
                         texture.format_hint.c_str(), error.c_str());
            return {};
        }
        handle = backend.CreateTexture(image.pixels.data(), image.width, image.height);
    }
    if (!handle.IsValid()) {
        std::fprintf(stderr, "native viewport: embedded texture upload failed\n");
        return {};
    }
    cache.emplace(cache_key, handle);
    return handle;
}
#endif

#ifdef ROE_VIEWPORT_HAS_ASSETS
roe::Mat4 NodeWorldMatrix(const roe::ModelAsset& asset, std::int32_t index, int depth) {
    if (index < 0 || depth > 64 ||
        index >= static_cast<std::int32_t>(asset.nodes.size()))
        return roe::Mat4::Identity();
    const roe::ModelNode& node = asset.nodes[static_cast<std::size_t>(index)];
    if (node.parent < 0) return node.local_transform;
    return NodeWorldMatrix(asset, node.parent, depth + 1) * node.local_transform;
}
#endif

// Builds the draw list for an editor scene document. Primitives with a Material
// component use white-vertex meshes so baseColor and baseColorTexture apply
// cleanly; imported models render their real meshes when the asset bridge is
// linked, otherwise a placeholder cube marks the object and the reason is printed.
std::vector<roe::MeshDraw> BuildSceneDraws(
    roe::VulkanBackend& backend, const roe::SceneDocument& document,
    const std::vector<roe::Entity>& entities, const std::string& project_root,
    roe::MeshHandle cube, roe::MeshHandle sphere, roe::MeshHandle plane,
    roe::MeshHandle mat_cube, roe::MeshHandle mat_sphere, roe::MeshHandle mat_plane,
    roe::MeshHandle sprite_quad,
    std::unordered_map<std::string, roe::TextureHandle>& texture_cache,
    std::vector<std::size_t>* draw_object_index = nullptr) {
    std::vector<roe::MeshDraw> draws;
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        const roe::SceneDocumentObject& object = document.objects[i];
        // 2D sprites/text are appended after the 3D draws, sorted
        // back-to-front by order.
        if (entities[i].GetComponent<roe::Sprite2D>() ||
            entities[i].GetComponent<roe::Text2D>()) continue;
        const roe::Mat4 world = entities[i].WorldMatrix();
        const roe::Material* material = entities[i].GetComponent<roe::Material>();
        if (object.primitive_type == "cube" || object.primitive_type == "sphere" ||
            object.primitive_type == "plane") {
            roe::MeshDraw draw;
            if (material) {
                draw.mesh = object.primitive_type == "cube" ? mat_cube
                            : object.primitive_type == "sphere" ? mat_sphere : mat_plane;
                draw.base_color = material->base_color;
                draw.roughness = material->roughness;
                if (material->HasTexture()) {
                    draw.texture = LoadMaterialTexture(
                        backend, project_root, material->base_color_texture, object.name,
                        texture_cache);
                }
            } else {
                draw.mesh = object.primitive_type == "cube" ? cube
                            : object.primitive_type == "sphere" ? sphere : plane;
            }
            const float size = object.primitive_type == "cube" ? 1.5f
                               : object.primitive_type == "sphere" ? 0.8f : 8.0f;
            draw.model = ToArray(world * ScaleMatrix(size, size, size));
            draws.push_back(draw);
            if (draw_object_index) draw_object_index->push_back(i);
            continue;
        }
        if (object.source.empty()) continue; // empty object: nothing to draw
        bool drew_model = false;
#ifdef ROE_VIEWPORT_HAS_ASSETS
        std::string resolved;
        if (roe::ResolveModelSourcePath(project_root, object.source, resolved)) {
            roe::ModelAsset asset;
            const roe::ImportResult imported = roe::ImportModel(resolved, asset);
            if (imported.success && asset.IsValid()) {
                roe::TextureHandle override_texture{};
                if (material && material->HasTexture()) {
                    override_texture = LoadMaterialTexture(
                        backend, project_root, material->base_color_texture, object.name,
                        texture_cache);
                }
                std::vector<roe::MeshHandle> meshes;
                for (std::uint32_t m = 0; m < asset.meshes.size(); ++m)
                    meshes.push_back(roe::UploadImportedMesh(backend, asset, m));
                for (std::size_t n = 0; n < asset.nodes.size(); ++n) {
                    const roe::Mat4 node_world =
                        world * NodeWorldMatrix(asset, static_cast<std::int32_t>(n), 0);
                    for (const std::uint32_t mesh_index : asset.nodes[n].mesh_indices) {
                        if (mesh_index >= meshes.size() || !meshes[mesh_index].IsValid())
                            continue;
                        roe::MeshDraw draw;
                        draw.mesh = meshes[mesh_index];
                        draw.model = ToArray(node_world);
                        if (material) {
                            // Editor material override wins over the model's own.
                            draw.base_color = material->base_color;
                            draw.roughness = material->roughness;
                            draw.texture = override_texture;
                        } else {
                            // The model's own material: base color plus its
                            // embedded or bundled texture.
                            const roe::ModelMaterial& model_material =
                                asset.materials[asset.meshes[mesh_index].material_index];
                            draw.base_color = {model_material.base_color[0],
                                               model_material.base_color[1],
                                               model_material.base_color[2],
                                               model_material.base_color[3]};
                            draw.metallic = model_material.metallic;
                            draw.roughness = model_material.roughness;
                            if (model_material.embedded_texture_index >= 0) {
                                draw.texture = LoadEmbeddedTexture(
                                    backend, asset,
                                    model_material.embedded_texture_index,
                                    object.source + "#embedded" +
                                        std::to_string(
                                            model_material.embedded_texture_index),
                                    texture_cache);
                            } else {
                                std::string reference;
                                if (roe::ResolveModelTextureReference(
                                        object.source,
                                        model_material.base_color_texture, reference)) {
                                    draw.texture = LoadMaterialTexture(
                                        backend, project_root, reference, object.name,
                                        texture_cache);
                                } else if (!model_material.base_color_texture.empty()) {
                                    std::fprintf(
                                        stderr,
                                        "native viewport: model texture reference "
                                        "rejected on '%s': %s\n",
                                        object.name.c_str(),
                                        model_material.base_color_texture.c_str());
                                }
                            }
                        }
                        draws.push_back(draw);
            if (draw_object_index) draw_object_index->push_back(i);
                        drew_model = true;
                    }
                }
            } else {
                std::fprintf(stderr, "native viewport: import failed for %s: %s\n",
                             object.source.c_str(), imported.error.c_str());
            }
        } else {
            std::fprintf(stderr, "native viewport: cannot resolve %s under %s\n",
                         object.source.c_str(), project_root.c_str());
        }
#else
        std::fprintf(stderr,
                     "native viewport: asset bridge not linked, placeholder for %s\n",
                     object.source.c_str());
#endif
        if (!drew_model) {
            roe::MeshDraw draw;
            draw.mesh = material ? mat_cube : cube;
            if (material) {
                draw.base_color = material->base_color;
                draw.roughness = material->roughness;
            }
            draw.model = ToArray(world);
            draws.push_back(draw);
            if (draw_object_index) draw_object_index->push_back(i);
        }
    }
    if (sprite_quad.IsValid()) {
        std::string sprite_error;
        if (!roe::AppendSceneSpriteDraws(backend, entities, project_root, sprite_quad,
                                         texture_cache, draws, draw_object_index,
                                         &sprite_error)) {
            std::fprintf(stderr, "native viewport: sprite draw rejected: %s\n",
                         sprite_error.c_str());
        }
    }
    return draws;
}
} // namespace

int main(int argc, char** argv) {
    long frame_limit = 0; // 0 = run until the window closes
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
    // Load the editor scene before opening the window, so a bad document
    // fails fast with a clear message instead of an empty window.
    roe::SceneDocument document;
    roe::Scene native_scene("NativeViewportScene");
    std::vector<roe::Entity> scene_entities;
    const bool scene_mode = !scene_path.empty();
    if (scene_mode) {
        const roe::SceneDocumentResult loaded = roe::LoadSceneDocumentFile(scene_path);
        if (!loaded.success) {
            std::fprintf(stderr, "native viewport: %s\n", loaded.error.c_str());
            return 1;
        }
        document = loaded.document;
        std::string error;
        scene_entities = roe::InstantiateSceneDocument(native_scene, document, error);
        if (!document.objects.empty() && scene_entities.empty()) {
            std::fprintf(stderr, "native viewport: %s\n", error.c_str());
            return 1;
        }
        if (project_root.empty()) {
            // <project>/Scenes/MainScene.roe.scene.json -> <project>
            const std::string dir = ParentDir(scene_path);
            project_root = BaseName(dir) == "Scenes" ? ParentDir(dir) : dir;
        }
        std::printf("native viewport: scene %s, %zu object(s), project %s\n",
                    scene_path.c_str(), document.objects.size(), project_root.c_str());
    }

    if (!glfwInit()) {
        std::fprintf(stderr, "GLFW initialization failed (no display?)\n");
        return 1;
    }
    if (!glfwVulkanSupported()) {
        std::fprintf(stderr, "Vulkan is not supported on this machine\n");
        glfwTerminate();
        return 1;
    }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    GLFWwindow* window = glfwCreateWindow(1280, 720, "Real Omni Engine — Native Viewport",
                                          nullptr, nullptr);
    if (!window) {
        std::fprintf(stderr, "failed to create the GLFW window\n");
        glfwTerminate();
        return 1;
    }

    roe::VulkanBackend backend;
    std::uint32_t extension_count = 0;
    const char** extensions = glfwGetRequiredInstanceExtensions(&extension_count);
    if (!extensions || !backend.CreatePresentationInstance(extensions, extension_count)) {
        std::fprintf(stderr, "failed to create the Vulkan instance\n");
        glfwDestroyWindow(window); glfwTerminate();
        return 1;
    }
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    const auto instance = reinterpret_cast<VkInstance>(backend.PresentationInstanceHandle());
    if (glfwCreateWindowSurface(instance, window, nullptr, &surface) != VK_SUCCESS) {
        std::fprintf(stderr, "failed to create the window surface\n");
        glfwDestroyWindow(window); glfwTerminate();
        return 1;
    }
    int fb_width = 0, fb_height = 0;
    glfwGetFramebufferSize(window, &fb_width, &fb_height);
    if (!backend.AttachPresentationSurface(
            reinterpret_cast<std::uintptr_t>(surface),
            static_cast<std::uint32_t>(fb_width), static_cast<std::uint32_t>(fb_height))) {
        std::fprintf(stderr, "failed to attach the surface (no graphics+present device?)\n");
        glfwDestroyWindow(window); glfwTerminate();
        return 1;
    }
    glfwSetWindowUserPointer(window, &backend);
    glfwSetFramebufferSizeCallback(window, OnFramebufferResize);
    std::printf("Real Omni Engine native viewport: %s, %ux%u\n", backend.DeviceName(),
                backend.PresentationWidth(), backend.PresentationHeight());
    // v0.8 final output stage: ACES filmic tonemapping (2D sprites/text keep
    // authored colors; 2D sprites/text are drawn after the composite pass,
    // so fog/bloom/ACES never touch them. ROE_TONEMAP=off restores the exact
    // passthrough (the Fast Test quality default); ROE_EXPOSURE sets the
    // linear exposure multiplier.
    {
        roe::TonemapSettings tonemap = roe::DefaultTonemapSettings(false);
        if (const char* mode = std::getenv("ROE_TONEMAP");
            mode && std::strcmp(mode, "off") == 0)
            tonemap.mode = roe::TonemapMode::Off;
        if (const char* exposure = std::getenv("ROE_EXPOSURE"))
            tonemap.exposure = std::strtof(exposure, nullptr);
        if (!backend.SetTonemapSettings(tonemap))
            std::fprintf(stderr, "invalid tonemap settings; keeping passthrough\n");
    }
    // Recommended quality profile defaults: bloom and volumetric fog on
    // (height fog off, so fogs do not stack). Fast Test
    // callers resolve their settings through ResolvePostProcessSettings, which
    // forces bloom off.
    // v0.8 metallic/roughness PBR shading: full GGX at the Recommended
    // profile. ROE_PBR=off restores flat albedo; ROE_PBR=cheap selects
    // the Fast Test path.
    {
        roe::PbrSettings pbr = roe::DefaultPbrSettings(false);
        if (const char* mode = std::getenv("ROE_PBR")) {
            if (std::strcmp(mode, "off") == 0) pbr.mode = roe::PbrMode::Off;
            else if (std::strcmp(mode, "cheap") == 0) pbr.mode = roe::PbrMode::Cheap;
        }
        if (!backend.SetPbrSettings(pbr))
            std::fprintf(stderr, "invalid PBR settings; keeping flat shading\n");
    }
    std::string post_error;
    if (!backend.SetPostProcessSettings(
            roe::DefaultPostProcessSettings(roe::RuntimeProfile::Recommended),
            &post_error)) {
        std::fprintf(stderr, "native viewport: post-process settings rejected: %s\n",
                     post_error.c_str());
    }

    const auto cube = CreateCube(backend);
    const auto ground = CreateGround(backend);
    const auto sphere = CreateSphere(backend);
    const auto plane = CreatePlane(backend);
    const auto mat_cube = CreateCube(backend, true);
    const auto mat_sphere = CreateSphere(backend, true);
    const auto mat_plane = CreatePlane(backend, true);
    const auto sprite_quad = roe::CreateSpriteQuadMesh(backend);
    if (!cube.IsValid() || !ground.IsValid() || !sphere.IsValid() || !plane.IsValid() ||
        !mat_cube.IsValid() || !mat_sphere.IsValid() || !mat_plane.IsValid() ||
        !sprite_quad.IsValid()) {
        std::fprintf(stderr, "failed to upload viewport meshes\n");
        glfwDestroyWindow(window); glfwTerminate();
        return 1;
    }

    roe::Camera camera;
    camera.position = {0.0f, 1.6f, 4.2f};
    camera.target = {0.0f, 0.0f, 0.0f};
    std::unordered_map<std::string, roe::TextureHandle> texture_cache;
    std::vector<roe::MeshDraw> scene_draws;
    std::vector<std::size_t> draw_object_index;
    std::vector<std::array<float, 16>> base_models;
    roe::PlaySession play;
    bool play_active = false;
    bool has_sprite_animation = false;
    if (scene_mode) {
        scene_draws = BuildSceneDraws(backend, document, scene_entities, project_root,
                                      cube, sphere, plane, mat_cube, mat_sphere, mat_plane,
                                      sprite_quad, texture_cache, &draw_object_index);
        for (const roe::MeshDraw& draw : scene_draws)
            base_models.push_back(draw.model);
        std::string play_error;
        play_active = play.Start(document, 0, project_root, play_error);
        if (play_active && play.BodyCount() > 0)
            std::printf("native viewport: play physics on (%zu bodies, WASD + Space)\n",
                        play.BodyCount());
        else if (!play_active)
            std::fprintf(stderr, "native viewport: play physics off: %s\n",
                         play_error.c_str());
        bool all_sprites = !scene_entities.empty();
        for (const roe::Entity& entity : scene_entities) {
            if (!entity.GetComponent<roe::Sprite2D>() &&
                !entity.GetComponent<roe::Text2D>()) all_sprites = false;
            if (entity.GetComponent<roe::SpriteAnimation>()) has_sprite_animation = true;
        }
        if (document.has_camera) {
            camera.position = document.camera_position;
            camera.target = document.camera_target;
        } else if (all_sprites) {
            // Pure 2D scene: straight-on orthographic camera framing every
            // sprite/text, accounting for width, viewport aspect and
            // rotation so wide or rotated art is not cropped.
            roe::SpriteBounds2D bounds;
            for (std::size_t i = 0; i < scene_entities.size(); ++i) {
                const roe::Entity& entity = scene_entities[i];
                const roe::Vec3 p = entity.WorldPosition();
                const roe::Transform* transform = entity.LocalTransform();
                const float sx = transform ? std::fabs(transform->scale.x) : 1.0f;
                const float sy = transform ? std::fabs(transform->scale.y) : 1.0f;
                float half_w = 0.5f, half_h = 0.5f;
                if (const auto* sprite = entity.GetComponent<roe::Sprite2D>()) {
                    half_w = sprite->width * sx * 0.5f;
                    half_h = sprite->height * sy * 0.5f;
                } else if (const auto* text = entity.GetComponent<roe::Text2D>()) {
                    half_w = roe::TextWorldWidth(text->text, text->size) * sx * 0.5f;
                    half_h = text->size * sy * 0.5f;
                }
                const float rotation_z =
                    i < document.objects.size()
                        ? document.objects[i].rotation_radians.z : 0.0f;
                bounds.Include(p.x, p.y, half_w, half_h, rotation_z);
            }
            int fb_w = 0, fb_h = 0;
            glfwGetFramebufferSize(window, &fb_w, &fb_h);
            const float aspect = fb_h > 0
                ? static_cast<float>(fb_w) / static_cast<float>(fb_h) : 16.0f / 9.0f;
            camera.projection = roe::CameraProjection::Orthographic;
            camera.orthographic_height =
                roe::OrthographicHeightForBounds(bounds, aspect, 1.25f);
            camera.near_plane = 0.1f;
            camera.far_plane = 1000.0f;
            camera.position = {bounds.CenterX(), bounds.CenterY(), 10.0f};
            camera.target = {bounds.CenterX(), bounds.CenterY(), 0.0f};
        } else if (!scene_entities.empty()) {
            roe::Vec3 center{};
            float radius = 1.0f;
            for (const roe::Entity& entity : scene_entities) {
                const roe::Vec3 p = entity.WorldPosition();
                center.x += p.x; center.y += p.y; center.z += p.z;
            }
            const float inv = 1.0f / static_cast<float>(scene_entities.size());
            center.x *= inv; center.y *= inv; center.z *= inv;
            for (const roe::Entity& entity : scene_entities) {
                const roe::Vec3 p = entity.WorldPosition();
                const float d = std::sqrt((p.x - center.x) * (p.x - center.x) +
                                          (p.y - center.y) * (p.y - center.y) +
                                          (p.z - center.z) * (p.z - center.z));
                if (d + 1.0f > radius) radius = d + 1.0f;
            }
            camera.target = center;
            camera.position = {center.x + radius * 1.4f, center.y + radius,
                               center.z + radius * 1.8f};
        }
        std::printf("native viewport: %zu draw(s), %zu texture(s)\n", scene_draws.size(),
                    texture_cache.size());
    }
    long presented = 0;
    double last_time = glfwGetTime();
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        const double now = glfwGetTime();
        const float dt = static_cast<float>(now - last_time);
        last_time = now;
        if (scene_mode && has_sprite_animation && dt > 0.0f) {
            // Flipbook animation: advance playback and point each animated
            // sprite draw at its current frame texture (cached by path).
            std::string animation_error;
            if (!roe::AdvanceSceneSpriteAnimations(native_scene, std::min(dt, 0.05f),
                                                   &animation_error)) {
                std::fprintf(stderr, "native viewport: sprite animation rejected: %s\n",
                             animation_error.c_str());
                has_sprite_animation = false;
            } else {
                for (std::size_t d = 0; d < scene_draws.size(); ++d) {
                    if (!scene_draws[d].overlay2d || d >= draw_object_index.size()) continue;
                    const std::size_t i = draw_object_index[d];
                    if (i >= scene_entities.size()) continue;
                    const auto* animation =
                        scene_entities[i].GetComponent<roe::SpriteAnimation>();
                    if (!animation) continue;
                    const std::string* frame = roe::CurrentSpriteAnimationFrame(*animation);
                    if (!frame) continue;
                    std::string texture_error;
                    const roe::TextureHandle texture = roe::LoadSpriteTexture(
                        backend, project_root, *frame, texture_cache, &texture_error);
                    if (!texture.IsValid()) {
                        std::fprintf(stderr,
                                     "native viewport: sprite animation frame rejected: %s\n",
                                     texture_error.c_str());
                    } else {
                        scene_draws[d].texture = texture;
                    }
                }
            }
        }
        if (play_active && dt > 0.0f) {
            roe_set_key_state(ROE_KEY_W, glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS);
            roe_set_key_state(ROE_KEY_S, glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS);
            roe_set_key_state(ROE_KEY_A, glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS);
            roe_set_key_state(ROE_KEY_D, glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS);
            roe_set_key_state(ROE_KEY_SPACE,
                              glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS);
            std::array<bool, 10> keys{};
            for (int k = 0; k < 10; ++k)
                keys[static_cast<std::size_t>(k)] =
                    roe_is_key_down(static_cast<RoeKey>(k));
            if (play.Step(std::min(dt, 0.05f),
                          roe::PlayInput::FromKeyStates(keys))) {
                const roe::SceneDocument& played = play.Document();
                for (std::size_t d = 0; d < scene_draws.size(); ++d) {
                    const std::size_t i = draw_object_index[d];
                    if (i >= played.objects.size()) continue;
                    const roe::Vec3 delta{
                        played.objects[i].position.x - document.objects[i].position.x,
                        played.objects[i].position.y - document.objects[i].position.y,
                        played.objects[i].position.z - document.objects[i].position.z};
                    scene_draws[d].model = base_models[d];
                    scene_draws[d].model[12] += delta.x;
                    scene_draws[d].model[13] += delta.y;
                    scene_draws[d].model[14] += delta.z;
                }
            }
        }
        if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
            glfwSetWindowShouldClose(window, GLFW_TRUE);
        int width = 0, height = 0;
        glfwGetFramebufferSize(window, &width, &height);
        backend.ResizePresentation(static_cast<std::uint32_t>(width < 0 ? 0 : width),
                                   static_cast<std::uint32_t>(height < 0 ? 0 : height));
        if (width == 0 || height == 0) { // minimized: wait instead of spinning
            glfwWaitEvents();
            continue;
        }
        roe::Mat4 view{}, projection{};
        if (!camera.ViewMatrix(view) ||
            !camera.ProjectionMatrix(static_cast<float>(width) / static_cast<float>(height),
                                     projection))
            break;
        const roe::Mat4 view_projection = projection * view;
        roe::MeshDraw demo_draws[2]{};
        demo_draws[0].mesh = ground;
        demo_draws[1].mesh = cube;
        demo_draws[1].model = RotationY(static_cast<float>(glfwGetTime()) * 0.6f);
        const roe::MeshDraw* draws = scene_mode ? scene_draws.data() : demo_draws;
        const auto draw_count = static_cast<std::uint32_t>(
            scene_mode ? scene_draws.size() : 2);
        const auto result = backend.PresentMeshes(draws, draw_count, view_projection.values,
                                                  0.05f, 0.06f, 0.08f);
        if (result == roe::PresentResult::Failed) {
            std::fprintf(stderr, "presentation failed\n");
            glfwDestroyWindow(window); glfwTerminate();
            return 1;
        }
        if (result == roe::PresentResult::Presented) {
            ++presented;
            if (frame_limit > 0 && presented >= frame_limit) break;
        }
    }
    std::printf("presented %ld frame(s), closing\n", presented);
    for (const auto& entry : texture_cache) backend.DestroyTexture(entry.second);
    texture_cache.clear();
    if (sprite_quad.IsValid()) backend.DestroyMesh(sprite_quad);
    backend.Shutdown(); // destroys swapchain and surface before the window
    glfwDestroyWindow(window);
    glfwTerminate();
    return presented > 0 || frame_limit == 0 ? 0 : 1;
}
