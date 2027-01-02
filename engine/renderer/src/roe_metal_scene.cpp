#include "roe_metal_scene.h"
#include "roe_sprite_renderer.h"

#include <algorithm>
#include <map>
#include <cmath>
#include <utility>

namespace roe {
namespace {

std::array<float, 16> ToArray(const Mat4& m) {
    std::array<float, 16> out{};
    for (int i = 0; i < 16; ++i) out[static_cast<std::size_t>(i)] = m.values[i];
    return out;
}

Mat4 ScaleMatrix(float x, float y, float z) {
    Mat4 m = Mat4::Identity();
    m.values[0] = x;
    m.values[5] = y;
    m.values[10] = z;
    return m;
}

MetalMeshVertex Vertex(float x, float y, float z, float r, float g, float b,
                       float u, float v) {
    MetalMeshVertex vertex;
    vertex.x = x;
    vertex.y = y;
    vertex.z = z;
    vertex.r = r;
    vertex.g = g;
    vertex.b = b;
    vertex.u = u;
    vertex.v = v;
    return vertex;
}

// Same geometry/colors as the Vulkan native viewport primitives.
MetalSceneGeometry CubeGeometry(bool white_vertices) {
    struct Face { float n[3]; float r, g, b; };
    const Face faces[6] = {
        {{0, 0, 1}, 0.90f, 0.30f, 0.25f},  {{0, 0, -1}, 0.25f, 0.55f, 0.90f},
        {{1, 0, 0}, 0.30f, 0.85f, 0.40f},  {{-1, 0, 0}, 0.95f, 0.75f, 0.25f},
        {{0, 1, 0}, 0.75f, 0.40f, 0.90f},  {{0, -1, 0}, 0.35f, 0.80f, 0.85f},
    };
    MetalSceneGeometry geometry;
    for (int f = 0; f < 6; ++f) {
        const float* n = faces[f].n;
        float u[3] = {n[1], n[2], n[0]};
        float v[3] = {n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2],
                      n[0] * u[1] - n[1] * u[0]};
        const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        const float uvs[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
        for (int c = 0; c < 4; ++c) {
            geometry.vertices.push_back(Vertex(
                0.5f * (n[0] + corners[c][0] * u[0] + corners[c][1] * v[0]),
                0.5f * (n[1] + corners[c][0] * u[1] + corners[c][1] * v[1]),
                0.5f * (n[2] + corners[c][0] * u[2] + corners[c][1] * v[2]),
                white_vertices ? 1.0f : faces[f].r,
                white_vertices ? 1.0f : faces[f].g,
                white_vertices ? 1.0f : faces[f].b, uvs[c][0], uvs[c][1]));
        }
        const std::uint32_t base = static_cast<std::uint32_t>(f * 4);
        const std::uint32_t quad[6] = {base, base + 1, base + 2,
                                       base, base + 2, base + 3};
        geometry.indices.insert(geometry.indices.end(), quad, quad + 6);
    }
    return geometry;
}

MetalSceneGeometry SphereGeometry(bool white_vertices) {
    constexpr int kRings = 12, kSegments = 20;
    MetalSceneGeometry geometry;
    for (int ring = 0; ring <= kRings; ++ring) {
        const float v_coord = static_cast<float>(ring) / kRings;
        const float phi = 3.14159265f * v_coord;
        for (int seg = 0; seg <= kSegments; ++seg) {
            const float u_coord = static_cast<float>(seg) / kSegments;
            const float theta = 2.0f * 3.14159265f * u_coord;
            geometry.vertices.push_back(Vertex(
                std::sin(phi) * std::cos(theta), std::cos(phi),
                std::sin(phi) * std::sin(theta),
                white_vertices ? 1.0f : 0.47f, white_vertices ? 1.0f : 0.66f,
                white_vertices ? 1.0f : 0.91f, u_coord, v_coord));
        }
    }
    for (int ring = 0; ring < kRings; ++ring) {
        for (int seg = 0; seg < kSegments; ++seg) {
            const auto a = static_cast<std::uint32_t>(ring * (kSegments + 1) + seg);
            const auto b = a + kSegments + 1;
            const std::uint32_t quad[6] = {a, b, a + 1, a + 1, b, b + 1};
            geometry.indices.insert(geometry.indices.end(), quad, quad + 6);
        }
    }
    return geometry;
}

MetalSceneGeometry PlaneGeometry(bool white_vertices) {
    MetalSceneGeometry geometry;
    const float r0 = white_vertices ? 1.0f : 0.40f;
    const float g0 = white_vertices ? 1.0f : 0.48f;
    const float b0 = white_vertices ? 1.0f : 0.58f;
    const float r1 = white_vertices ? 1.0f : 0.46f;
    const float g1 = white_vertices ? 1.0f : 0.55f;
    const float b1 = white_vertices ? 1.0f : 0.65f;
    geometry.vertices = {
        Vertex(-0.5f, -0.5f, 0, r0, g0, b0, 0.0f, 1.0f),
        Vertex(0.5f, -0.5f, 0, r0, g0, b0, 1.0f, 1.0f),
        Vertex(0.5f, 0.5f, 0, r1, g1, b1, 1.0f, 0.0f),
        Vertex(-0.5f, 0.5f, 0, r1, g1, b1, 0.0f, 0.0f),
    };
    geometry.indices = {0, 1, 2, 0, 2, 3};
    return geometry;
}

MetalSceneGeometry GroundGeometry() {
    MetalSceneGeometry geometry;
    geometry.vertices = {
        Vertex(-3.0f, -0.75f, -3.0f, 0.16f, 0.18f, 0.22f, 0.0f, 0.0f),
        Vertex(3.0f, -0.75f, -3.0f, 0.16f, 0.18f, 0.22f, 1.0f, 0.0f),
        Vertex(3.0f, -0.75f, 3.0f, 0.20f, 0.22f, 0.27f, 1.0f, 1.0f),
        Vertex(-3.0f, -0.75f, 3.0f, 0.20f, 0.22f, 0.27f, 0.0f, 1.0f),
    };
    geometry.indices = {0, 1, 2, 0, 2, 3};
    return geometry;
}

// Unit quad centered on the origin, for sprite/text overlays.
MetalSceneGeometry OverlayQuadGeometry() {
    MetalSceneGeometry geometry;
    geometry.vertices = {
        Vertex(-0.5f, -0.5f, 0, 1, 1, 1, 0.0f, 1.0f),
        Vertex(0.5f, -0.5f, 0, 1, 1, 1, 1.0f, 1.0f),
        Vertex(0.5f, 0.5f, 0, 1, 1, 1, 1.0f, 0.0f),
        Vertex(-0.5f, 0.5f, 0, 1, 1, 1, 0.0f, 0.0f),
    };
    geometry.indices = {0, 1, 2, 0, 2, 3};
    return geometry;
}

// Shared primitive geometries, built once per draw list. Indices into
// list.geometries; draws are wired up only after every geometry exists,
// so vector growth can never dangle a draw pointer.
struct SharedGeometries {
    std::size_t cube, sphere, plane, mat_cube, mat_sphere, mat_plane, quad;
};

SharedGeometries AddSharedGeometries(MetalSceneDrawList& list) {
    SharedGeometries shared;
    shared.cube = list.geometries.size();
    list.geometries.push_back(CubeGeometry(false));
    shared.sphere = list.geometries.size();
    list.geometries.push_back(SphereGeometry(false));
    shared.plane = list.geometries.size();
    list.geometries.push_back(PlaneGeometry(false));
    shared.mat_cube = list.geometries.size();
    list.geometries.push_back(CubeGeometry(true));
    shared.mat_sphere = list.geometries.size();
    list.geometries.push_back(SphereGeometry(true));
    shared.mat_plane = list.geometries.size();
    list.geometries.push_back(PlaneGeometry(true));
    shared.quad = list.geometries.size();
    list.geometries.push_back(OverlayQuadGeometry());
    return shared;
}

struct PendingDraw {
    std::size_t geometry = 0;
    std::size_t object_index = 0;
    std::array<float, 16> model{1, 0, 0, 0, 0, 1, 0, 0,
                                0, 0, 1, 0, 0, 0, 0, 1};
    std::array<float, 4> base_color{1.0f, 1.0f, 1.0f, 1.0f};
    float metallic = 0.0f;
    float roughness = 1.0f;
    bool overlay2d = false;
    std::int32_t texture_index = -1;  // into list.textures
    std::int32_t sort_order = 0;
};

void FinishDraws(MetalSceneDrawList& list, std::vector<PendingDraw> pending) {
    // 3D draws keep document order; overlay draws follow, sorted
    // back-to-front by sort_order like the Vulkan sprite path.
    std::stable_partition(pending.begin(), pending.end(),
                          [](const PendingDraw& draw) { return !draw.overlay2d; });
    const auto overlay_begin = std::find_if(
        pending.begin(), pending.end(),
        [](const PendingDraw& draw) { return draw.overlay2d; });
    std::stable_sort(overlay_begin, pending.end(),
                     [](const PendingDraw& a, const PendingDraw& b) {
                         return a.sort_order < b.sort_order;
                     });
    list.draws.reserve(pending.size());
    list.draw_object_index.reserve(pending.size());
    for (const PendingDraw& item : pending) {
        const MetalSceneGeometry& geometry = list.geometries[item.geometry];
        MetalMeshDraw draw;
        draw.vertices = geometry.vertices.data();
        draw.vertex_count = static_cast<std::uint32_t>(geometry.vertices.size());
        draw.indices = geometry.indices.data();
        draw.index_count = static_cast<std::uint32_t>(geometry.indices.size());
        draw.model = item.model;
        draw.base_color = item.base_color;
        draw.metallic = item.metallic;
        draw.roughness = item.roughness;
        draw.overlay2d = item.overlay2d;
        if (item.texture_index >= 0) {
            const ImageData& image =
                list.textures[static_cast<std::size_t>(item.texture_index)];
            draw.texture_rgba = image.pixels.data();
            draw.texture_width = image.width;
            draw.texture_height = image.height;
        }
        list.draws.push_back(draw);
        list.draw_object_index.push_back(item.object_index);
    }
}

} // namespace

MetalSceneDrawList BuildMetalSceneDraws(
    const SceneDocument& document, const std::vector<Entity>& entities,
    const std::string& project_root, const MetalModelLoader& model_loader) {
    MetalSceneDrawList list;
    if (entities.size() != document.objects.size()) {
        list.warnings.push_back(
            "metal scene: entity/object count mismatch, nothing drawn");
        return list;
    }
    const SharedGeometries shared = AddSharedGeometries(list);
    std::vector<PendingDraw> pending;
    // Texture references resolve/load exactly like the Vulkan sprite
    // path (project containment, shared PNG/JPG decoder), deduped by
    // reference. Failure is a warning plus flat color, never a crash.
    std::map<std::string, std::int32_t> texture_cache;
    auto load_texture = [&](const std::string& reference,
                            const std::string& owner) -> std::int32_t {
        const auto cached = texture_cache.find(reference);
        if (cached != texture_cache.end()) return cached->second;
        std::int32_t index = -1;
        const TextureRefCheck check =
            ResolveTextureAssetPath(project_root, reference);
        ImageData image;
        std::string decode_error;
        if (!check.Ok()) {
            list.warnings.push_back("metal scene: texture '" + reference +
                                    "' on '" + owner + "' not loaded: " +
                                    check.error);
        } else if (!LoadImageFile(check.resolved_path, image, decode_error)) {
            list.warnings.push_back("metal scene: texture '" + reference +
                                    "' on '" + owner + "' not decoded: " +
                                    decode_error);
        } else {
            index = static_cast<std::int32_t>(list.textures.size());
            list.textures.push_back(std::move(image));
        }
        texture_cache[reference] = index;
        return index;
    };
    bool warned_sprite = false;
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        const SceneDocumentObject& object = document.objects[i];
        const Entity& entity = entities[i];
        const Mat4 world = entity.WorldMatrix();
        if (const Sprite2D* sprite = entity.GetComponent<Sprite2D>()) {
            PendingDraw draw;
            draw.geometry = shared.quad;
            draw.object_index = i;
            draw.model = ToArray(world * ScaleMatrix(sprite->width,
                                                     sprite->height, 1.0f));
            draw.overlay2d = true;
            draw.sort_order = sprite->sort_order;
            if (sprite->HasTexture()) {
                draw.texture_index = load_texture(sprite->texture, object.name);
            }
            if (draw.texture_index >= 0) {
                draw.base_color = {1.0f, 1.0f, 1.0f, 1.0f};
            } else {
                // No loadable texture: a flat quad marks the sprite.
                draw.base_color = {0.85f, 0.85f, 0.90f, 0.85f};
                if (!sprite->HasTexture() && !warned_sprite) {
                    warned_sprite = true;
                    list.warnings.push_back(
                        "metal scene: sprite without a loadable texture, "
                        "flat quad shown");
                }
            }
            pending.push_back(draw);
            continue;
        }
        if (const Text2D* component = entity.GetComponent<Text2D>()) {
            // The document wins over the entity component: a script
            // changing ScoreText.text updates the played document,
            // while entities stay as authored. Reading the component
            // here froze score/win text at its authored value.
            Text2D effective = *component;
            if (object.has_text) {
                effective.text = object.text.text;
                effective.size = object.text.size;
                effective.sort_order = object.text.sort_order;
                effective.color = object.text.color;
            }
            const Text2D* text = &effective;
            // Same glyph image, world width, color, and cache key as Vulkan.
            const std::string key = "roe-text:" + text->text;
            std::int32_t texture_index = -1;
            const auto cached = texture_cache.find(key);
            if (cached != texture_cache.end()) {
                texture_index = cached->second;
            } else {
                ImageData image;
                std::string image_error;
                if (RenderTextImage(text->text, image, &image_error)) {
                    texture_index =
                        static_cast<std::int32_t>(list.textures.size());
                    list.textures.push_back(std::move(image));
                } else {
                    list.warnings.push_back("metal scene: text on '" +
                                            object.name + "' not rendered: " +
                                            image_error);
                }
                texture_cache[key] = texture_index;
            }
            if (texture_index < 0) continue;
            PendingDraw draw;
            draw.geometry = shared.quad;
            draw.object_index = i;
            draw.model = ToArray(world * ScaleMatrix(
                TextWorldWidth(text->text, text->size), text->size, 1.0f));
            draw.base_color = text->color;
            draw.overlay2d = true;
            draw.texture_index = texture_index;
            draw.sort_order = text->sort_order;
            pending.push_back(draw);
            continue;
        }
        const Material* material = entity.GetComponent<Material>();
        PendingDraw draw;
        draw.object_index = i;
        if (material) {
            draw.base_color = material->base_color;
            draw.roughness = material->roughness;
            if (material->HasTexture()) {
                draw.texture_index =
                    load_texture(material->base_color_texture, object.name);
            }
        }
        if (object.primitive_type == "cube" ||
            object.primitive_type == "sphere" ||
            object.primitive_type == "plane") {
            draw.geometry = material
                ? (object.primitive_type == "cube" ? shared.mat_cube
                   : object.primitive_type == "sphere" ? shared.mat_sphere
                                                       : shared.mat_plane)
                : (object.primitive_type == "cube" ? shared.cube
                   : object.primitive_type == "sphere" ? shared.sphere
                                                       : shared.plane);
            const float size = object.primitive_type == "cube" ? 1.5f
                               : object.primitive_type == "sphere" ? 0.8f
                                                                   : 8.0f;
            draw.model = ToArray(world * ScaleMatrix(size, size, size));
            pending.push_back(draw);
            continue;
        }
        if (object.source.empty()) continue;  // empty object: nothing to draw
        // Imported model (GLB/glTF/FBX): real meshes through the loader
        // the asset bridge supplies, mirroring the Vulkan viewport. An
        // editor Material overrides the model's own material/texture.
        bool drew_model = false;
        if (model_loader) {
            std::vector<MetalModelMeshDraw> meshes;
            std::string load_error;
            if (model_loader(object.source, project_root, meshes,
                             load_error) &&
                !meshes.empty()) {
                for (MetalModelMeshDraw& mesh : meshes) {
                    if (mesh.geometry.vertices.empty() ||
                        mesh.geometry.indices.empty())
                        continue;
                    PendingDraw model_draw;
                    model_draw.geometry = list.geometries.size();
                    list.geometries.push_back(std::move(mesh.geometry));
                    model_draw.object_index = i;
                    model_draw.model =
                        ToArray(world * mesh.node_transform);
                    if (material) {
                        model_draw.base_color = draw.base_color;
                        model_draw.roughness = draw.roughness;
                        model_draw.texture_index = draw.texture_index;
                    } else {
                        model_draw.base_color = mesh.base_color;
                        model_draw.metallic = mesh.metallic;
                        model_draw.roughness = mesh.roughness;
                        if (mesh.embedded_image.IsValid()) {
                            model_draw.texture_index =
                                static_cast<std::int32_t>(
                                    list.textures.size());
                            list.textures.push_back(
                                std::move(mesh.embedded_image));
                        } else if (!mesh.texture_reference.empty()) {
                            model_draw.texture_index = load_texture(
                                mesh.texture_reference, object.name);
                        }
                    }
                    pending.push_back(model_draw);
                    drew_model = true;
                }
            }
            if (!drew_model) {
                list.warnings.push_back(
                    "metal scene: imported model '" + object.source +
                    "' not loaded" +
                    (load_error.empty() ? std::string{}
                                        : ": " + load_error) +
                    ", placeholder cube shown");
            }
        } else {
            list.warnings.push_back("metal scene: imported model '" +
                                    object.source +
                                    "' has no model loader, "
                                    "placeholder cube shown");
        }
        if (!drew_model) {
            draw.geometry = material ? shared.mat_cube : shared.cube;
            draw.model = ToArray(world);
            pending.push_back(draw);
        }
    }
    FinishDraws(list, std::move(pending));
    return list;
}

MetalSceneDrawList BuildMetalFogShadowTestDraws() {
    MetalSceneDrawList list;
    const std::size_t cube = list.geometries.size();
    list.geometries.push_back(CubeGeometry(true));  // white: base_color rules
    auto box = [&](float cx, float cy, float cz, float sx, float sy,
                   float sz, std::array<float, 4> color) {
        PendingDraw draw;
        draw.geometry = cube;
        draw.model = {sx, 0, 0, 0, 0, sy, 0, 0,
                      0, 0, sz, 0, cx, cy, cz, 1};
        draw.base_color = color;
        draw.roughness = 1.0f;
        return draw;
    };
    std::vector<PendingDraw> pending;
    // Back wall and ground first: dark, so warm fog reads against them.
    pending.push_back(box(0.0f, 5.0f, -11.0f, 24.0f, 12.0f, 0.5f,
                          {0.16f, 0.22f, 0.34f, 1.0f}));
    pending.push_back(box(0.0f, -0.1f, -2.0f, 24.0f, 0.2f, 20.0f,
                          {0.08f, 0.09f, 0.11f, 1.0f}));
    // The occluders: five pillars plus a top beam. Gaps between them
    // are where the shafts survive; behind each pillar the fog's
    // direct inscatter is shadowed away.
    for (int i = -2; i <= 2; ++i)
        pending.push_back(box(3.2f * static_cast<float>(i), 4.5f, -2.0f,
                              1.5f, 9.0f, 1.3f, {0.10f, 0.11f, 0.14f, 1.0f}));
    pending.push_back(box(0.0f, 9.3f, -2.0f, 17.2f, 1.1f, 1.3f,
                          {0.10f, 0.11f, 0.14f, 1.0f}));
    FinishDraws(list, std::move(pending));
    list.draw_object_index.clear();
    return list;
}

MetalQualitySettings FogShadowTestQuality(bool fog_on, bool shadow_on) {
    MetalQualitySettings quality =
        ResolveMetalQuality(RuntimeProfile::Recommended);
    VolumetricFogSettings& fog = quality.volumetric_fog;
    fog.enabled = fog_on;
    fog.color = {1.0f, 0.82f, 0.55f};
    fog.density = 0.17f;
    fog.height_falloff = 0.05f;
    fog.base_height = 0.0f;
    fog.anisotropy = 0.25f;
    fog.intensity = 1.7f;
    // Fog starts behind the pillar plane (camera z 7.5, pillars z -2):
    // clear foreground air is what makes the cut shafts readable.
    fog.start_distance = 7.0f;
    fog.max_distance = 60.0f;
    fog.max_opacity = 0.92f;
    fog.steps = 32;
    // Light from the upper right, behind the pillars, so each pillar's
    // shadow falls down-left into the visible gaps.
    fog.light_direction = {0.8f, 0.5f, -0.3f};
    fog.shadow_strength = shadow_on ? 0.97f : 0.0f;
    fog.shadow_length = 16.0f;
    fog.shadow_steps = 12;
    fog.shadow_bias = 0.18f;
    return quality;
}

MetalSceneDrawList BuildMetalDemoDraws(float time_seconds) {
    MetalSceneDrawList list;
    const std::size_t ground = list.geometries.size();
    list.geometries.push_back(GroundGeometry());
    const std::size_t cube = list.geometries.size();
    list.geometries.push_back(CubeGeometry(false));
    const float angle = time_seconds * 0.6f;
    const float c = std::cos(angle), s = std::sin(angle);
    std::vector<PendingDraw> pending(2);
    pending[0].geometry = ground;
    pending[1].geometry = cube;
    pending[1].model = {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1};
    FinishDraws(list, std::move(pending));
    list.draw_object_index.clear();  // demo draws belong to no object
    return list;
}

} // namespace roe
