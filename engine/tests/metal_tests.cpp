#include <cmath>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <limits>
#include <utility>

#include "roe_embedded_viewport.h"
#include "roe_metal.h"
#include "roe_metal_scene.h"
#include "roe_sprite_renderer.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);  \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    using namespace roe;

    // Backend selection decision: Apple -> native Metal, else Vulkan.
    CHECK(PreferredRenderBackend(PlatformKind::Apple) == RenderBackend::Metal);
    CHECK(PreferredRenderBackend(PlatformKind::Windows) == RenderBackend::Vulkan);
    CHECK(PreferredRenderBackend(PlatformKind::Linux) == RenderBackend::Vulkan);
    CHECK(PreferredRenderBackend(PlatformKind::Android) == RenderBackend::Vulkan);
    CHECK(PreferredRenderBackend(PlatformKind::Web) == RenderBackend::Vulkan);
    CHECK(PreferredRenderBackend(PlatformKind::Other) == RenderBackend::Vulkan);

    // The probe never crashes and reports consistently. On non-Apple
    // builds Metal does not exist; on Apple CI runners a device may or
    // may not be present, but if one is, its facts must be sane.
    const MetalDeviceInfo info = ProbeMetalDevice();
#if defined(__APPLE__)
    CHECK(CurrentPlatform() == PlatformKind::Apple);
    if (info.available) {
        CHECK(!info.name.empty());
        CHECK(info.max_buffer_length > 0);
    }
#else
    CHECK(!info.available);
    CHECK(info.name.empty());
    CHECK(info.max_buffer_length == 0);
#endif

    // First-frame request validation is identical on every platform.
    const MetalColor clear{0.0f, 0.0f, 0.25f, 1.0f};
    const MetalColor triangle{0.0f, 1.0f, 1.0f, 1.0f};
    CHECK(IsValidMetalFrameRequest(64, 64, clear, triangle));
    CHECK(!IsValidMetalFrameRequest(0, 64, clear, triangle));
    CHECK(!IsValidMetalFrameRequest(64, 0, clear, triangle));
    CHECK(!IsValidMetalFrameRequest(4097, 64, clear, triangle));
    MetalColor bad = triangle;
    bad.g = std::numeric_limits<float>::quiet_NaN();
    CHECK(!IsValidMetalFrameRequest(64, 64, clear, bad));
    bad.g = 1.5f;
    CHECK(!IsValidMetalFrameRequest(64, 64, clear, bad));
    const MetalFrame invalid = RenderMetalFirstFrame(0, 64, clear, triangle);
    CHECK(!invalid.rendered);
    CHECK(!invalid.error.empty());
    CHECK(invalid.rgba.empty());

    // The first drawn frame: clear + centered triangle, pixels read
    // back. Where a Metal device exists the center pixel is the
    // triangle color and the corner is the clear color; where none
    // exists the result says so instead of faking pixels.
    const MetalFrame frame = RenderMetalFirstFrame(64, 64, clear, triangle);
    if (info.available) {
        CHECK(frame.rendered);
        CHECK(frame.error.empty());
        CHECK(frame.rgba.size() == 64u * 64u * 4u);
        if (frame.rgba.size() == 64u * 64u * 4u) {
            const std::uint8_t* corner = frame.rgba.data();
            const std::uint8_t* center =
                frame.rgba.data() + (32u * 64u + 32u) * 4u;
            CHECK(std::abs(corner[0] - 0) <= 2);
            CHECK(std::abs(corner[1] - 0) <= 2);
            CHECK(std::abs(corner[2] - 64) <= 2);
            CHECK(std::abs(center[0] - 0) <= 2);
            CHECK(std::abs(center[1] - 255) <= 2);
            CHECK(std::abs(center[2] - 255) <= 2);
        }
        std::printf("roe_metal_tests: first frame rendered on %s\n",
                    info.name.c_str());
    } else {
        CHECK(!frame.rendered);
        CHECK(!frame.error.empty());
        CHECK(frame.rgba.empty());
        std::printf("roe_metal_tests: no Metal device, frame skipped (%s)\n",
                    frame.error.c_str());
    }

    // Quality tiers: Fast Test stays light, Recommended gets the works.
    const MetalQualitySettings fast = ResolveMetalQuality(RuntimeProfile::FastTest);
    CHECK(fast.pbr_mode == PbrMode::Cheap);
    CHECK(fast.sample_count == 1);
    CHECK(!fast.aces_tonemap);
    CHECK(!fast.bloom.enabled);  // Fast Test baseline: bloom forced off
    CHECK(!fast.volumetric_fog.enabled);  // fog forced off too
    CHECK(fast.volumetric_fog.shadow_strength == 0.0f);  // no shafts
    CHECK(!fast.contact_shadow.enabled);  // contact shadow off too
    CHECK(!fast.gtao.enabled);  // GTAO forced off too
    const MetalQualitySettings rec = ResolveMetalQuality(RuntimeProfile::Recommended);
    CHECK(rec.pbr_mode == PbrMode::Full);
    CHECK(rec.sample_count == 4);
    CHECK(rec.aces_tonemap);
    CHECK(rec.bloom.enabled);
    CHECK(rec.bloom.intensity == 0.7f && rec.bloom.threshold == 0.75f);
    CHECK(rec.bloom.radius == 6.0f);
    CHECK(rec.volumetric_fog.enabled);
    CHECK(rec.volumetric_fog.density == 0.02f);
    CHECK(rec.volumetric_fog.steps == 16);
    CHECK(rec.volumetric_fog.shadow_strength == 0.85f);
    CHECK(rec.volumetric_fog.shadow_length == 12.0f);
    CHECK(rec.volumetric_fog.shadow_steps == 6);
    CHECK(rec.volumetric_fog.shadow_bias == 0.25f);
    CHECK(rec.contact_shadow.enabled);
    CHECK(rec.contact_shadow.strength == 0.6f);
    CHECK(rec.contact_shadow.length == 0.35f);
    CHECK(rec.contact_shadow.thickness == 0.08f);
    CHECK(rec.contact_shadow.bias == 0.02f);
    CHECK(rec.contact_shadow.direction[0] == 0.4f &&
          rec.contact_shadow.direction[1] == 0.8f &&
          rec.contact_shadow.direction[2] == 0.3f);
    CHECK(rec.gtao.enabled);
    CHECK(rec.gtao.radius == 0.5f && rec.gtao.intensity == 1.0f);
    CHECK(rec.gtao.bias == 0.02f && rec.gtao.samples == 8);
    CHECK(IsValidMetalQualitySettings(fast));
    MetalQualitySettings bad_quality = fast;
    bad_quality.sample_count = 2;
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.bloom.threshold = 2.0f;
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality.bloom.threshold =
        std::numeric_limits<float>::quiet_NaN();
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.volumetric_fog.steps = 3;
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.volumetric_fog.light_direction = {0.0f, 0.0f, 0.0f};
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.volumetric_fog.shadow_strength = 1.5f;
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.volumetric_fog.shadow_length =
        std::numeric_limits<float>::quiet_NaN();
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.volumetric_fog.shadow_steps = 17;
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.volumetric_fog.shadow_bias = 5.0f;
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.contact_shadow.strength = 1.5f;
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.contact_shadow.length =
        std::numeric_limits<float>::quiet_NaN();
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.contact_shadow.direction = {0.0f, 0.0f, 0.0f};
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.gtao.radius = 0.0f;
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.gtao.intensity =
        std::numeric_limits<float>::quiet_NaN();
    CHECK(!IsValidMetalQualitySettings(bad_quality));
    bad_quality = rec;
    bad_quality.gtao.samples = 33;
    CHECK(!IsValidMetalQualitySettings(bad_quality));

    // Scene validation + cube primitive + presenter guards.
    std::array<float, 16> identity{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    std::array<float, 3> camera{0.0f, 0.0f, 5.0f};
    MetalMeshDraw cube = MakeMetalCubeDraw(identity, {1, 0, 0, 1}, 0.0f, 0.5f);
    CHECK(cube.vertex_count == 24 && cube.index_count == 36);
    CHECK(IsValidMetalSceneRequest(64, 64, clear, &cube, 1, identity, camera, fast));
    MetalMeshDraw broken = cube;
    broken.roughness = 2.0f;
    CHECK(!IsValidMetalSceneRequest(64, 64, clear, &broken, 1, identity, camera, fast));
    broken = cube;
    broken.texture_width = 4;  // dims without pixels are invalid
    CHECK(!IsValidMetalSceneRequest(64, 64, clear, &broken, 1, identity, camera, fast));
    broken = cube;
    broken.vertices = nullptr;
    CHECK(!IsValidMetalSceneRequest(64, 64, clear, &broken, 1, identity, camera, fast));
    CHECK(!IsValidMetalSceneRequest(64, 64, clear, nullptr, 1, identity, camera, fast));
    MetalPresenter presenter;
    CHECK(!presenter.IsAttached());
    std::string presenter_error;
    CHECK(!presenter.Attach(nullptr, 64, 64, &presenter_error));
    CHECK(!presenter_error.empty());
    CHECK(!presenter.PresentScene(clear, &cube, 1, identity, camera,
                                  RuntimeProfile::FastTest, &presenter_error));

    // Scene meshes offscreen: near red triangle drawn first, far green
    // second; depth must keep red in the center. Recommended tier
    // (MSAA + full PBR + ACES) renders the cube too.
    MetalMeshVertex near_tri[3] = {
        {-0.5f,-0.5f,0.0f, 1,0,0},{0.5f,-0.5f,0.0f, 1,0,0},{0.0f,0.5f,0.0f, 1,0,0}};
    MetalMeshVertex far_tri[3] = {
        {-0.9f,-0.9f,0.5f, 0,1,0},{0.9f,-0.9f,0.5f, 0,1,0},{0.0f,0.9f,0.5f, 0,1,0}};
    MetalMeshDraw scene_draws[2]{};
    scene_draws[0].vertices = near_tri; scene_draws[0].vertex_count = 3;
    scene_draws[1].vertices = far_tri; scene_draws[1].vertex_count = 3;
    const MetalFrame scene = RenderMetalScene(
        64, 64, clear, scene_draws, 2, identity, camera, RuntimeProfile::FastTest);
    std::array<float, 16> half{0.5f,0,0,0, 0,0.5f,0,0, 0,0,0.5f,0, 0,0,0,1};
    MetalMeshDraw small_cube = MakeMetalCubeDraw(half, {0.8f, 0.2f, 0.2f, 1});
    const MetalFrame recommended = RenderMetalScene(
        64, 64, clear, &small_cube, 1, identity, camera, RuntimeProfile::Recommended);
    if (info.available) {
        CHECK(scene.rendered && scene.draw_count == 2);
        CHECK(recommended.rendered && recommended.draw_count == 1);
        if (scene.rgba.size() == 64u * 64u * 4u) {
            const std::uint8_t* center = scene.rgba.data() + (32u * 64u + 32u) * 4u;
            CHECK(center[0] > 200 && center[1] < 60);  // red wins by depth
        }
        // Bloom composite ran (Recommended): a bright scene draw glows
        // into neighboring clear pixels, and an overlay draw on top
        // stays exact (never bloomed/tonemapped).
        MetalMeshVertex bright_tri[3] = {
            {-0.25f,-0.25f,0.0f, 1,1,1},{0.25f,-0.25f,0.0f, 1,1,1},
            {0.0f,0.25f,0.0f, 1,1,1}};
        MetalMeshDraw bloom_draws[2]{};
        bloom_draws[0].vertices = bright_tri;
        bloom_draws[0].vertex_count = 3;
        bloom_draws[0].roughness = 0.2f;
        MetalMeshVertex hud_tri[3] = {
            {-1,-1,0, 0,1,0},{-0.5f,-1,0, 0,1,0},{-1,-0.5f,0, 0,1,0}};
        bloom_draws[1].vertices = hud_tri;
        bloom_draws[1].vertex_count = 3;
        bloom_draws[1].overlay2d = true;
        const MetalFrame bloomed = RenderMetalScene(
            64, 64, MetalColor{0, 0, 0, 1}, bloom_draws, 2, identity,
            camera, RuntimeProfile::Recommended);
        CHECK(bloomed.rendered);
        if (bloomed.rgba.size() == 64u * 64u * 4u) {
            // Beside the bright triangle: glow lifts it above black.
            const std::uint8_t* beside =
                bloomed.rgba.data() + (32u * 64u + 44u) * 4u;
            CHECK(beside[0] > 4);
            // Overlay corner stays authored green, exact.
            const std::uint8_t* hud =
                bloomed.rgba.data() + (4u * 64u + 4u) * 4u;
            CHECK(hud[1] > 200 && hud[0] < 60);
        }
        // Fog composite ran (Recommended): with the camera far away
        // the clear background is lifted toward the fog color
        // (blue above red), while the overlay stays exact.
        const MetalFrame fogged = RenderMetalScene(
            64, 64, MetalColor{0, 0, 0, 1}, bloom_draws, 2, identity,
            {0.0f, 0.0f, 100.0f}, RuntimeProfile::Recommended);
        CHECK(fogged.rendered);
        if (fogged.rgba.size() == 64u * 64u * 4u) {
            const std::uint8_t* corner =
                fogged.rgba.data() + (2u * 64u + 60u) * 4u;
            CHECK(corner[2] > 20 && corner[2] > corner[0]);
            const std::uint8_t* hud =
                fogged.rgba.data() + (4u * 64u + 4u) * 4u;
            CHECK(hud[1] > 200 && hud[0] < 60);
        }
        // Contact shadow + GTAO (Recommended, with fog also on): a receiver
        // pixel whose short march toward the light direction hits a
        // slightly nearer occluder is darker than a distant pixel on
        // the same flat receiver. Both post stages share one depth.
        MetalMeshVertex receiver_quad[6] = {
            {-1,-1,0.50f, 0.55f,0.55f,0.55f},{ 1,-1,0.50f, 0.55f,0.55f,0.55f},
            { 1, 1,0.50f, 0.55f,0.55f,0.55f},{-1,-1,0.50f, 0.55f,0.55f,0.55f},
            { 1, 1,0.50f, 0.55f,0.55f,0.55f},{-1, 1,0.50f, 0.55f,0.55f,0.55f}};
        MetalMeshVertex occluder_quad[6] = {
            {-0.2f,0.02f,0.45f, 0.55f,0.55f,0.55f},{ 0.6f,0.02f,0.45f, 0.55f,0.55f,0.55f},
            { 0.6f,0.60f,0.45f, 0.55f,0.55f,0.55f},{-0.2f,0.02f,0.45f, 0.55f,0.55f,0.55f},
            { 0.6f,0.60f,0.45f, 0.55f,0.55f,0.55f},{-0.2f,0.60f,0.45f, 0.55f,0.55f,0.55f}};
        MetalMeshDraw contact_draws[2]{};
        contact_draws[0].vertices = receiver_quad;
        contact_draws[0].vertex_count = 6;
        contact_draws[0].roughness = 0.9f;
        contact_draws[1].vertices = occluder_quad;
        contact_draws[1].vertex_count = 6;
        contact_draws[1].roughness = 0.9f;
        const MetalFrame contacted = RenderMetalScene(
            64, 64, MetalColor{0, 0, 0, 1}, contact_draws, 2, identity,
            camera, RuntimeProfile::Recommended);
        CHECK(contacted.rendered);
        if (contacted.rgba.size() == 64u * 64u * 4u) {
            const std::uint8_t* shadowed =
                contacted.rgba.data() + (31u * 64u + 32u) * 4u;
            const std::uint8_t* lit =
                contacted.rgba.data() + (8u * 64u + 8u) * 4u;
            CHECK(shadowed[0] < lit[0]);
        }
        std::printf("roe_metal_tests: scene rendered on %s\n", info.name.c_str());
    } else {
        CHECK(!scene.rendered && !scene.error.empty() && scene.rgba.empty());
        CHECK(!recommended.rendered && !recommended.error.empty());
        std::printf("roe_metal_tests: no Metal device, scene skipped\n");
    }

    // Scene document -> Metal draw list (CPU half of the Mac window).
    {
        SceneDocument document;
        SceneDocumentObject cube_object;
        cube_object.name = "Cube";
        cube_object.primitive_type = "cube";
        cube_object.position = {1.0f, 2.0f, 3.0f};
        cube_object.has_material = true;
        cube_object.material.base_color = {0.2f, 0.4f, 0.6f, 1.0f};
        cube_object.material.roughness = 0.25f;
        document.objects.push_back(cube_object);
        SceneDocumentObject model_object;
        model_object.name = "Ship";
        model_object.source = "Assets/ship.glb";
        document.objects.push_back(model_object);
        SceneDocumentObject sprite_object;
        sprite_object.name = "Hero";
        sprite_object.has_sprite = true;
        sprite_object.sprite.texture = "Assets/hero.png";
        sprite_object.sprite.width = 2.0f;
        sprite_object.sprite.height = 3.0f;
        sprite_object.sprite.sort_order = 5;
        document.objects.push_back(sprite_object);
        Scene scene("MetalSceneTest");
        std::string error;
        const std::vector<Entity> entities =
            InstantiateSceneDocument(scene, document, error);
        CHECK(entities.size() == 3);
        MetalSceneDrawList list = BuildMetalSceneDraws(document, entities);
        CHECK(list.draws.size() == 3);
        CHECK(list.draw_object_index.size() == 3);
        // Model placeholder + sprite texture substitutions are reported.
        CHECK(list.warnings.size() == 2);
        if (list.draws.size() == 3) {
            // 3D first (cube, placeholder), overlay sprite last.
            CHECK(!list.draws[0].overlay2d && !list.draws[1].overlay2d);
            CHECK(list.draws[2].overlay2d);
            CHECK(list.draw_object_index[2] == 2);
            CHECK(list.draws[0].base_color[0] == 0.2f);
            CHECK(list.draws[0].roughness == 0.25f);
            CHECK(list.draws[0].vertex_count == 24);
            CHECK(list.draws[0].model[12] == 1.0f);
            CHECK(list.draws[0].model[13] == 2.0f);
            CHECK(IsValidMetalSceneRequest(
                64, 64, clear, list.draws.data(),
                static_cast<std::uint32_t>(list.draws.size()), identity,
                camera, fast));
            // Moving the list keeps draw pointers valid.
            const MetalMeshVertex* before = list.draws[0].vertices;
            MetalSceneDrawList moved = std::move(list);
            CHECK(moved.draws[0].vertices == before);
        }
        // Mismatched entities: empty list plus a warning, never a crash.
        const MetalSceneDrawList empty = BuildMetalSceneDraws(document, {});
        CHECK(empty.draws.empty() && empty.warnings.size() == 1);
        // Demo draws: ground + cube, no object index.
        const MetalSceneDrawList demo = BuildMetalDemoDraws(0.0f);
        CHECK(demo.draws.size() == 2 && demo.draw_object_index.empty());
        CHECK(demo.warnings.empty());
        // Fog/shadow test scene: back wall + ground + 5 pillars + beam,
        // valid under its own strong-fog quality, and the shadow toggle
        // is exactly shadow_strength 0.97 vs legacy 0.
        const MetalSceneDrawList fog_test = BuildMetalFogShadowTestDraws();
        CHECK(fog_test.draws.size() == 8);
        CHECK(fog_test.draw_object_index.empty() && fog_test.warnings.empty());
        const MetalQualitySettings shadow_on = FogShadowTestQuality(true, true);
        const MetalQualitySettings shadow_off = FogShadowTestQuality(true, false);
        const MetalQualitySettings fog_off = FogShadowTestQuality(false, true);
        CHECK(IsValidMetalQualitySettings(shadow_on));
        CHECK(shadow_on.volumetric_fog.enabled &&
              shadow_on.volumetric_fog.shadow_strength == 0.97f);
        CHECK(shadow_off.volumetric_fog.shadow_strength == 0.0f);
        CHECK(!fog_off.volumetric_fog.enabled);
        CHECK(IsValidMetalSceneRequest(
            64, 64, clear, fog_test.draws.data(),
            static_cast<std::uint32_t>(fog_test.draws.size()), identity,
            camera, shadow_on));
    }

    // Textures: a textured overlay quad samples the borrowed RGBA
    // pixels (left red, right green), and scene conversion loads a
    // sprite/material texture file from the project root, deduped.
    {
        const std::uint8_t pixels[8] = {255,0,0,255, 0,255,0,255};
        MetalMeshVertex quad[6] = {
            {-1,-1,0, 1,1,1, 0,1},{1,-1,0, 1,1,1, 1,1},{1,1,0, 1,1,1, 1,0},
            {-1,-1,0, 1,1,1, 0,1},{1,1,0, 1,1,1, 1,0},{-1,1,0, 1,1,1, 0,0}};
        MetalMeshDraw draw{};
        draw.vertices = quad; draw.vertex_count = 6; draw.overlay2d = true;
        draw.texture_rgba = pixels; draw.texture_width = 2; draw.texture_height = 1;
        CHECK(IsValidMetalSceneRequest(64, 64, clear, &draw, 1, identity, camera, fast));
        const MetalFrame textured = RenderMetalScene(
            64, 64, clear, &draw, 1, identity, camera, RuntimeProfile::FastTest);
        if (info.available) {
            CHECK(textured.rendered);
            if (textured.rgba.size() == 64u * 64u * 4u) {
                const std::uint8_t* left = textured.rgba.data() + (32u * 64u + 8u) * 4u;
                const std::uint8_t* right = textured.rgba.data() + (32u * 64u + 56u) * 4u;
                CHECK(left[0] > 200 && left[1] < 60);
                CHECK(right[1] > 200 && right[0] < 60);
            }
        } else {
            CHECK(!textured.rendered && !textured.error.empty());
        }
        namespace fs = std::filesystem;
        const fs::path root = fs::temp_directory_path() / "roe_metal_texture_test";
        fs::create_directories(root / "Assets");
        { std::ofstream out(root / "Assets" / "hero.ppm", std::ios::binary);
          out << "P6\n2 1\n255\n"; const char rgb[6] = {(char)255,0,0, 0,(char)255,0};
          out.write(rgb, 6); }
        SceneDocument document;
        SceneDocumentObject sprite_object;
        sprite_object.name = "Hero"; sprite_object.has_sprite = true;
        sprite_object.sprite.texture = "Assets/hero.ppm";
        document.objects.push_back(sprite_object);
        SceneDocumentObject cube_object;
        cube_object.name = "Cube"; cube_object.primitive_type = "cube";
        cube_object.has_material = true;
        cube_object.material.base_color_texture = "Assets/hero.ppm";
        document.objects.push_back(cube_object);
        Scene scene("MetalTextureTest"); std::string error;
        const std::vector<Entity> entities =
            InstantiateSceneDocument(scene, document, error);
        MetalSceneDrawList list =
            BuildMetalSceneDraws(document, entities, root.string());
        CHECK(list.warnings.empty());
        CHECK(list.textures.size() == 1);  // same reference deduped
        CHECK(list.draws.size() == 2);
        if (list.draws.size() == 2) {
            CHECK(list.draws[0].texture_width == 2);
            CHECK(list.draws[1].texture_rgba != nullptr);
            CHECK(IsValidMetalSceneRequest(
                64, 64, clear, list.draws.data(), 2, identity, camera, fast));
        }
        fs::remove_all(root);
    }

    // Text2D: baked glyph texture matching Vulkan rules (width, color,
    // sort order, dedup by content, warning on invalid text).
    {
        SceneDocument document;
        SceneDocumentObject first;
        first.name = "LabelA";
        first.has_text = true;
        first.text.text = "HI";
        first.text.size = 2.0f;
        first.text.color = {0.2f, 0.8f, 0.4f, 0.75f};
        first.text.sort_order = 10;
        document.objects.push_back(first);

        SceneDocumentObject second;
        second.name = "LabelB";
        second.has_text = true;
        second.text.text = "HI";
        second.text.size = 2.0f;
        second.text.color = {1.0f, 1.0f, 1.0f, 1.0f};
        second.text.sort_order = 1;
        document.objects.push_back(second);

        Scene scene("MetalTextTest");
        std::string error;
        std::vector<Entity> entities =
            InstantiateSceneDocument(scene, document, error);
        CHECK(entities.size() == 2);
        SceneDocumentObject bad;
        bad.name = "BadLabel";
        bad.has_text = true;
        bad.text.text = "日本語";
        bad.text.size = 1.0f;
        document.objects.push_back(bad);
        Entity bad_entity = scene.CreateEntity("BadLabel");
        Text2D bad_text;
        bad_text.text = bad.text.text;
        bad_text.size = bad.text.size;
        bad_entity.AddComponent<Text2D>(bad_text);
        entities.push_back(bad_entity);
        MetalSceneDrawList list = BuildMetalSceneDraws(document, entities);
        CHECK(list.draws.size() == 2);
        CHECK(list.textures.size() == 1);  // repeated "HI" shares one texture
        CHECK(list.warnings.size() == 1);  // invalid text warned and skipped
        if (list.draws.size() == 2) {
            // Sorted back-to-front: sort_order 1 (LabelB) before 10 (LabelA).
            CHECK(list.draw_object_index[0] == 1);
            CHECK(list.draw_object_index[1] == 0);
            const MetalMeshDraw& label_a = list.draws[1];
            CHECK(label_a.overlay2d);
            CHECK(label_a.texture_rgba != nullptr);
            CHECK(label_a.texture_width == (2u * 4u - 1u) * 4u);
            CHECK(label_a.texture_height == kTextGlyphPixelHeight * 4u);
            CHECK(label_a.texture_rgba == list.draws[0].texture_rgba);
            const float expected_width = TextWorldWidth("HI", 2.0f);
            CHECK(std::fabs(label_a.model[0] - expected_width) < 1e-5f);
            CHECK(std::fabs(label_a.model[5] - 2.0f) < 1e-5f);
            // Exact authored color (no 0.85 alpha darkening).
            CHECK(std::fabs(label_a.base_color[0] - 0.2f) < 1e-5f);
            CHECK(std::fabs(label_a.base_color[1] - 0.8f) < 1e-5f);
            CHECK(std::fabs(label_a.base_color[2] - 0.4f) < 1e-5f);
            CHECK(std::fabs(label_a.base_color[3] - 0.75f) < 1e-5f);
            CHECK(IsValidMetalSceneRequest(
                64, 64, clear, list.draws.data(), 2, identity, camera, fast));
        }
        // Script-changed text: the played document says WIN while the
        // entity component still says HI. The document must win, or
        // score/win text freezes at its authored value.
        document.objects[0].text.text = "WIN";
        MetalSceneDrawList changed = BuildMetalSceneDraws(document, entities);
        CHECK(changed.draws.size() == 2);
        CHECK(changed.textures.size() == 2);  // HI and WIN glyphs
        if (changed.draws.size() == 2) {
            const MetalMeshDraw& win = changed.draws[1];
            CHECK(win.texture_width == (3u * 4u - 1u) * 4u);
            CHECK(std::fabs(win.model[0] - TextWorldWidth("WIN", 2.0f)) <
                  1e-5f);
        }
    }

    // Editor-embedded viewport: rect conversion and the selection/
    // gizmo overlay are pure and tested everywhere; attaching
    // without a host window fails with a reason and rendering while
    // detached never fakes a frame. The real embedded pane (Mac
    // Metal, Windows/Linux Vulkan child window) is unverified until
    // a display shows it.
    {
        const roe::EmbeddedViewportRect rect{100.0, 50.0, 800.0, 600.0};
        CHECK(roe::IsValidEmbeddedViewportRect(rect));
        CHECK(!roe::IsValidEmbeddedViewportRect({0.0, 0.0, 0.0, 600.0}));
        CHECK(!roe::IsValidEmbeddedViewportRect(
            {0.0, 0.0, std::numeric_limits<double>::quiet_NaN(), 600.0}));
        const roe::EmbeddedViewportRect frame =
            roe::EmbeddedFrameFromTopLeftRect(rect, 900.0);
        CHECK(frame.x == 100.0 && frame.y == 250.0 && frame.width == 800.0 &&
              frame.height == 600.0);
        roe::EmbeddedViewport viewport;
        std::string error;
        CHECK(!viewport.Attach(roe::EmbeddedHost{}, rect, 1.0, &error));
        CHECK(!error.empty());
        CHECK(!viewport.IsAttached());
        CHECK(viewport.BackendName()[0] == '\0');
        const float camera_position[3] = {8.0f, 6.0f, 10.0f};
        const float camera_target[3] = {0.0f, 0.7f, 0.0f};
        const roe::EmbeddedViewportFrame result = viewport.RenderSceneJson(
            "{}", "", camera_position, camera_target);
        CHECK(!result.presented && !result.error.empty());
        void* handle = RoeEmbeddedViewport_Create();
        CHECK(handle != nullptr);
        char message[128] = {};
        CHECK(RoeEmbeddedViewport_RenderSceneJson(
                  handle, "{}", "", 8.0f, 6.0f, 10.0f, 0.0f, 0.7f, 0.0f,
                  -1, 0, message, sizeof(message)) == -1);
        CHECK(message[0] != '\0');
        RoeEmbeddedViewport_Destroy(handle);

        // Selection outline + gizmo handles: a selected cube gets
        // the 12 outline edges plus tool handles, all overlay draws;
        // no selection (or an unknown id) draws nothing.
        roe::SceneDocument document;
        roe::SceneDocumentObject cube;
        cube.id = 7;
        cube.has_id = true;
        cube.name = "Cube";
        cube.primitive_type = "cube";
        document.objects.push_back(cube);
        roe::Scene scene("OverlayTest");
        std::string instantiate_error;
        const std::vector<roe::Entity> entities =
            roe::InstantiateSceneDocument(scene, document,
                                          instantiate_error);
        CHECK(entities.size() == 1);
        const roe::MetalSceneDrawList draws =
            roe::BuildMetalSceneDraws(document, entities);
        CHECK(draws.draws.size() == 1);
        roe::EmbeddedSelection selection;
        selection.has_selection = true;
        selection.object_id = 7;
        selection.tool = roe::EmbeddedTool::Select;
        const roe::EmbeddedOverlay outline =
            roe::BuildEmbeddedSelectionOverlay(document, entities, draws,
                                               selection, camera_position);
        CHECK(outline.draws.size() == 12);
        for (const roe::MetalMeshDraw& draw : outline.draws) {
            CHECK(draw.overlay2d);
            CHECK(draw.vertices != nullptr && draw.vertex_count == 8);
        }
        selection.tool = roe::EmbeddedTool::Translate;
        const roe::EmbeddedOverlay translate =
            roe::BuildEmbeddedSelectionOverlay(document, entities, draws,
                                               selection, camera_position);
        // 12 edges + 3 shafts + 3 arrow heads + center box.
        CHECK(translate.draws.size() == 19);
        selection.tool = roe::EmbeddedTool::Rotate;
        const roe::EmbeddedOverlay rotate =
            roe::BuildEmbeddedSelectionOverlay(document, entities, draws,
                                               selection, camera_position);
        CHECK(rotate.draws.size() == 12 + 3 * 28);
        selection.tool = roe::EmbeddedTool::Scale;
        const roe::EmbeddedOverlay scale =
            roe::BuildEmbeddedSelectionOverlay(document, entities, draws,
                                               selection, camera_position);
        CHECK(scale.draws.size() == 19);
        selection.object_id = 99;
        const roe::EmbeddedOverlay missing =
            roe::BuildEmbeddedSelectionOverlay(document, entities, draws,
                                               selection, camera_position);
        CHECK(missing.draws.empty());
        selection.has_selection = false;
        selection.object_id = 7;
        const roe::EmbeddedOverlay none =
            roe::BuildEmbeddedSelectionOverlay(document, entities, draws,
                                               selection, camera_position);
        CHECK(none.draws.empty());
    }

    if (failures == 0) std::printf("roe_metal_tests: all passed\n");
    return failures == 0 ? 0 : 1;
}
