// 2D sprite flipbook animation tests (v0.7 animation foundation).
// Covers: validation/caps, frame advancing and looping, one-shot stop,
// pause/resume, scene-wide advance, renderer collection (current frame and
// error cases), multi-frame image loading through the existing decoder,
// scene document save/reload/legacy migration and rejection, and the C ABI.
#include "roe_animation.h"
#include "roe_scene_c_api.h"
#include "roe_scene_document.h"
#include "roe_sprite.h"
#include "roe_sprite_renderer.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_checks = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::exit(1);
    }
    ++g_checks;
}

bool near(float a, float b, float epsilon = 1e-4f) {
    return std::fabs(a - b) <= epsilon;
}

bool near_d(double a, double b, double epsilon = 1e-9) {
    return std::fabs(a - b) <= epsilon;
}

roe::SpriteAnimation make_animation() {
    roe::SpriteAnimation animation;
    animation.frames = {"Assets/run_0.ppm", "Assets/run_1.ppm", "Assets/run_2.ppm"};
    animation.fps = 4.0f; // 0.25 s per frame, exactly representable
    animation.loop = true;
    return animation;
}

void validation_tests() {
    std::string error;
    auto animation = make_animation();
    check(roe::IsValidSpriteAnimation(animation, error) && error.empty(),
          "valid animation passes validation");
    {
        roe::SpriteAnimation empty;
        check(!roe::IsValidSpriteAnimation(empty, error) &&
                  error.find("at least 1 frame") != std::string::npos,
              "empty frame list rejected");
    }
    {
        roe::SpriteAnimation many = animation;
        many.frames.assign(roe::kMaxSpriteAnimationFrames, "Assets/f.ppm");
        check(roe::IsValidSpriteAnimation(many, error), "1000 frames accepted at the cap");
        many.frames.push_back("Assets/f.ppm");
        check(!roe::IsValidSpriteAnimation(many, error) &&
                  error.find("too many frames") != std::string::npos,
              "1001 frames rejected at the cap");
    }
    struct BadFrame {
        std::string reference;
        const char* needle;
    };
    const BadFrame bad_frames[] = {
        {"../outside.ppm", "outside"},
        {"/abs/secret.png", "outside"},
        {"C:\\secret.png", "outside"},
        {"Assets/../secret.png", "outside"},
        {"Assets/frame.tga", "unsupported"},
        {"", "empty"},
        {std::string("Assets/bad\0x.png", 16), "control"},
    };
    for (const BadFrame& bad : bad_frames) {
        roe::SpriteAnimation candidate = animation;
        candidate.frames = {"Assets/ok.ppm", bad.reference};
        error.clear();
        check(!roe::IsValidSpriteAnimation(candidate, error) &&
                  error.find("frame 1") != std::string::npos &&
                  error.find(bad.needle) != std::string::npos,
              "bad animation frame rejected with frame index and reason");
    }
    {
        const float bad_fps[] = {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(),
                                 std::numeric_limits<float>::infinity(), 1000.1f};
        for (float fps : bad_fps) {
            roe::SpriteAnimation candidate = animation;
            candidate.fps = fps;
            error.clear();
            check(!roe::IsValidSpriteAnimation(candidate, error) &&
                      error.find("fps") != std::string::npos,
                  "bad animation fps rejected");
        }
        animation.fps = 1000.0f;
        check(roe::IsValidSpriteAnimation(animation, error), "fps at the 1000 cap accepted");
        animation.fps = 0.001f;
        check(roe::IsValidSpriteAnimation(animation, error), "tiny positive fps accepted");
        animation = make_animation();
    }
    {
        roe::SpriteAnimation candidate = animation;
        candidate.current_frame = 3;
        error.clear();
        check(!roe::IsValidSpriteAnimation(candidate, error) &&
                  error.find("current frame") != std::string::npos,
              "out-of-range current frame rejected");
        candidate = animation;
        candidate.elapsed_seconds = -0.5;
        error.clear();
        check(!roe::IsValidSpriteAnimation(candidate, error) &&
                  error.find("elapsed") != std::string::npos,
              "negative elapsed time rejected");
        candidate.elapsed_seconds = std::numeric_limits<double>::quiet_NaN();
        error.clear();
        check(!roe::IsValidSpriteAnimation(candidate, error),
              "NaN elapsed time rejected");
        candidate = animation;
        candidate.elapsed_seconds = 0.1;
        check(roe::IsValidSpriteAnimation(candidate, error),
              "in-progress elapsed time (partial frame) accepted");
        candidate.elapsed_seconds = 1000.0;
        check(roe::IsValidSpriteAnimation(candidate, error),
              "elapsed time at the 1000 s cap accepted");
        candidate.elapsed_seconds = 1.0e12;
        error.clear();
        check(!roe::IsValidSpriteAnimation(candidate, error) &&
                  error.find("elapsed") != std::string::npos,
              "huge elapsed time rejected instead of hanging advance");
        check(!roe::AdvanceSpriteAnimation(candidate, 0.25f, &error),
              "advance with huge elapsed time rejected, not looped");
    }
}

void advancing_tests() {
    std::string error;
    auto animation = make_animation();
    check(roe::AdvanceSpriteAnimation(animation, 0.125f, &error) &&
              animation.current_frame == 0 && near_d(animation.elapsed_seconds, 0.125) &&
              error.empty(),
          "half a frame does not switch frames");
    check(roe::AdvanceSpriteAnimation(animation, 0.125f, &error) &&
              animation.current_frame == 1 && near_d(animation.elapsed_seconds, 0.0),
          "second half frame switches to frame 1");
    check(roe::AdvanceSpriteAnimation(animation, 0.25f, &error) &&
              animation.current_frame == 2,
          "a full frame duration switches to frame 2");
    check(roe::AdvanceSpriteAnimation(animation, 0.25f, &error) &&
              animation.current_frame == 0 && animation.playing,
          "looping wraps from the last frame back to frame 0");
    animation = make_animation();
    check(roe::AdvanceSpriteAnimation(animation, 0.5f, &error) &&
              animation.current_frame == 2,
          "0.5 s at 4 fps advances two frames");
    check(roe::AdvanceSpriteAnimation(animation, 0.5f, &error) &&
              animation.current_frame == 1,
          "looping wraps correctly with a multi-frame advance");
    check(roe::CurrentSpriteAnimationFrame(animation) != nullptr &&
              *roe::CurrentSpriteAnimationFrame(animation) == "Assets/run_1.ppm",
          "current frame texture is exposed");
    const double before = animation.elapsed_seconds;
    check(roe::AdvanceSpriteAnimation(animation, 0.0f, &error) &&
              animation.current_frame == 1 && animation.elapsed_seconds == before,
          "zero delta keeps the frame and timer");

    // Odd frame rate: 3 frames at 30 fps advance once every 1/30 s.
    roe::SpriteAnimation fast;
    fast.frames = {"Assets/a.ppm", "Assets/b.ppm", "Assets/c.ppm"};
    fast.fps = 30.0f;
    for (int i = 0; i < 30; ++i) {
        check(roe::AdvanceSpriteAnimation(fast, 1.0f / 30.0f, &error),
              "30 fps step accepted");
    }
    check(fast.current_frame == (30 % 3),
          "30 one-frame steps at 30 fps return to the starting frame");
    for (int i = 0; i < 10; ++i) {
        check(roe::AdvanceSpriteAnimation(fast, 1.0f / 30.0f, &error),
              "10 more 30 fps steps accepted");
    }
    check(fast.current_frame == 1, "35 steps at 30 fps over 3 frames lands on frame 1");

    // Invalid delta is rejected and changes nothing.
    animation = make_animation();
    const float bad_deltas[] = {std::numeric_limits<float>::quiet_NaN(),
                                std::numeric_limits<float>::infinity(), -1.0f, 1000.5f};
    for (float dt : bad_deltas) {
        error.clear();
        check(!roe::AdvanceSpriteAnimation(animation, dt, &error) && !error.empty() &&
                  error.find("delta") != std::string::npos && animation.current_frame == 0 &&
                  animation.elapsed_seconds == 0.0,
              "invalid delta rejected without changing state");
    }
    check(roe::AdvanceSpriteAnimation(animation, 1000.0f, &error),
          "delta at the 1000 s cap accepted");
    // 1000 s * 4 fps = 4000 frame steps; 4000 % 3 = 1.
    check(animation.current_frame == 1,
          "1000 s at 4 fps over 3 frames lands on frame 1");

    // Broken animation data is rejected by advance.
    roe::SpriteAnimation broken = make_animation();
    broken.fps = std::numeric_limits<float>::infinity();
    error.clear();
    check(!roe::AdvanceSpriteAnimation(broken, 0.25f, &error) &&
              error.find("fps") != std::string::npos && broken.current_frame == 0,
          "advance rejects broken fps without moving");
}

void oneshot_and_pause_tests() {
    std::string error;
    auto once = make_animation();
    once.loop = false;
    check(roe::AdvanceSpriteAnimation(once, 0.25f, &error) && once.current_frame == 1 &&
              once.playing,
          "non-looping animation advances normally");
    check(roe::AdvanceSpriteAnimation(once, 0.5f, &error) && once.current_frame == 2 &&
              !once.playing && once.elapsed_seconds == 0.0,
          "non-looping animation stops on its last frame");
    const auto saved = once;
    check(roe::AdvanceSpriteAnimation(once, 5.0f, &error) && once.current_frame == 2 &&
              once.elapsed_seconds == saved.elapsed_seconds && !once.playing,
          "stopped animation does not advance and keeps its state");
    roe::PlaySpriteAnimation(once);
    check(once.playing && once.current_frame == 0 && once.elapsed_seconds == 0.0,
          "play after finishing restarts from frame 0");
    check(roe::AdvanceSpriteAnimation(once, 0.25f, &error) && once.current_frame == 1,
          "restarted non-looping animation advances");
    {
        auto big = make_animation();
        big.loop = false;
        check(roe::AdvanceSpriteAnimation(big, 10.0f, &error) && big.current_frame == 2 &&
                  !big.playing,
              "large delta clamps a non-looping animation to its last frame");
        auto single = make_animation();
        single.frames = {"Assets/only.ppm"};
        single.loop = false;
        check(roe::AdvanceSpriteAnimation(single, 0.25f, &error) &&
                  single.current_frame == 0 && !single.playing,
              "single-frame non-looping animation stops on its only frame");
    }

    auto loop = make_animation();
    check(roe::AdvanceSpriteAnimation(loop, 0.25f, &error) && loop.current_frame == 1,
          "advance to frame 1 before pause");
    roe::PauseSpriteAnimation(loop);
    const double paused_elapsed = loop.elapsed_seconds;
    check(!loop.playing && roe::AdvanceSpriteAnimation(loop, 2.0f, &error) &&
              loop.current_frame == 1 && loop.elapsed_seconds == paused_elapsed,
          "paused animation holds its frame and timer");
    roe::PlaySpriteAnimation(loop);
    check(loop.playing && loop.current_frame == 1,
          "resume keeps the current frame");
    check(roe::AdvanceSpriteAnimation(loop, 0.25f, &error) && loop.current_frame == 2,
          "resumed animation continues to frame 2");
    check(roe::SetSpriteAnimationFrame(loop, 0, &error) && loop.current_frame == 0 &&
              loop.elapsed_seconds == 0.0,
          "set frame jumps and clears the timer");
    error.clear();
    check(!roe::SetSpriteAnimationFrame(loop, 3, &error) && !error.empty() &&
              loop.current_frame == 0,
          "set frame rejects an out-of-range index");
    check(roe::AdvanceSpriteAnimation(loop, 0.125f, &error), "advance after set frame");
    roe::ResetSpriteAnimation(loop);
    check(loop.current_frame == 0 && loop.elapsed_seconds == 0.0 && loop.playing,
          "reset returns to frame 0 and keeps playing");
}

void scene_advance_tests() {
    roe::Scene scene("AnimScene");
    auto e0 = scene.CreateEntity("Animated0");
    auto e1 = scene.CreateEntity("Animated1");
    auto e2 = scene.CreateEntity("Static");
    roe::Sprite2D sprite;
    sprite.texture = "Assets/idle.ppm";
    sprite.width = 1.0f;
    sprite.height = 1.0f;
    e0.AddComponent<roe::Sprite2D>(sprite);
    e1.AddComponent<roe::Sprite2D>(sprite);
    e2.AddComponent<roe::Sprite2D>(sprite);
    e0.AddComponent<roe::SpriteAnimation>(make_animation());
    auto fast = make_animation();
    fast.fps = 8.0f; // 0.125 s per frame
    e1.AddComponent<roe::SpriteAnimation>(fast);

    std::string error;
    check(roe::AdvanceSceneSpriteAnimations(scene, 0.25f, &error) &&
              e0.GetComponent<roe::SpriteAnimation>()->current_frame == 1 &&
              e1.GetComponent<roe::SpriteAnimation>()->current_frame == 2 &&
              e2.GetComponent<roe::SpriteAnimation>() == nullptr,
          "scene advance moves every animated entity and skips static sprites");
    error.clear();
    check(!roe::AdvanceSceneSpriteAnimations(scene, std::numeric_limits<float>::quiet_NaN(),
                                             &error) &&
              !error.empty() &&
              e0.GetComponent<roe::SpriteAnimation>()->current_frame == 1 &&
              e1.GetComponent<roe::SpriteAnimation>()->current_frame == 2,
          "scene advance rejects NaN delta without changing any animation");
    auto broken = scene.CreateEntity("BrokenAnimation");
    broken.AddComponent<roe::SpriteAnimation>(roe::SpriteAnimation{});
    error.clear();
    check(!roe::AdvanceSceneSpriteAnimations(scene, 0.25f, &error) &&
              error.find("BrokenAnimation") != std::string::npos &&
              e0.GetComponent<roe::SpriteAnimation>()->current_frame == 1 &&
              e1.GetComponent<roe::SpriteAnimation>()->current_frame == 2,
          "scene advance validates all animations before moving any");
}

void renderer_draw_tests() {
    roe::Scene scene("DrawAnim");
    auto actor = scene.CreateEntity("Actor");
    roe::Sprite2D sprite;
    sprite.texture = "Assets/run_0.ppm";
    sprite.width = 2.0f;
    sprite.height = 2.0f;
    sprite.sort_order = 3;
    actor.AddComponent<roe::Sprite2D>(sprite);
    actor.AddComponent<roe::SpriteAnimation>(make_animation());

    std::vector<roe::SpriteDrawItem> draws;
    std::string error;
    check(roe::CollectSpriteDraws(scene, draws, &error) && draws.size() == 1 &&
              draws[0].texture_reference == "Assets/run_0.ppm" && draws[0].sort_order == 3,
          "collector uses animation frame 0 initially");
    check(roe::AdvanceSceneSpriteAnimations(scene, 0.25f, &error) &&
              roe::CollectSpriteDraws(scene, draws, &error) &&
              draws[0].texture_reference == "Assets/run_1.ppm",
          "collector follows the current animation frame");
    roe::PauseSpriteAnimation(*actor.GetComponent<roe::SpriteAnimation>());
    check(roe::AdvanceSceneSpriteAnimations(scene, 1.0f, &error) &&
              roe::CollectSpriteDraws(scene, draws, &error) &&
              draws[0].texture_reference == "Assets/run_1.ppm",
          "paused animation keeps drawing the same frame");

    roe::Scene orphan_scene("OrphanAnim");
    orphan_scene.CreateEntity("Orphan").AddComponent<roe::SpriteAnimation>(make_animation());
    error.clear();
    check(!roe::CollectSpriteDraws(orphan_scene, draws, &error) &&
              error.find("sprite animation requires a sprite component") != std::string::npos &&
              error.find("Orphan") != std::string::npos,
          "collector rejects an animation without a sprite component");

    actor.GetComponent<roe::SpriteAnimation>()->frames[2] = "../escape.ppm";
    error.clear();
    check(!roe::CollectSpriteDraws(scene, draws, &error) &&
              error.find("outside") != std::string::npos &&
              error.find("Actor") != std::string::npos,
          "collector rejects an escaping animation frame with object name");
    actor.GetComponent<roe::SpriteAnimation>()->frames[2] = "Assets/run_2.ppm";
    actor.GetComponent<roe::SpriteAnimation>()->current_frame = 99;
    error.clear();
    check(!roe::CollectSpriteDraws(scene, draws, &error) &&
              error.find("out of range") != std::string::npos,
          "collector rejects an out-of-range current frame");
    actor.GetComponent<roe::SpriteAnimation>()->current_frame = 0;
    actor.GetComponent<roe::SpriteAnimation>()->fps = 0.0f;
    error.clear();
    check(!roe::CollectSpriteDraws(scene, draws, &error) &&
              error.find("fps") != std::string::npos,
          "collector rejects zero fps");
}

void multi_frame_image_tests() {
    namespace fs = std::filesystem;
    const fs::path temp = fs::temp_directory_path() / "roe-sprite-animation-tests";
    fs::remove_all(temp);
    fs::create_directories(temp / "Assets");
    const char frame0[] = "P6\n2 2\n255\n\xff\x00\x00\xff\x00\x00\xff\x00\x00\xff\x00\x00";
    const char frame1[] = "P6\n2 2\n255\n\x00\xff\x00\x00\xff\x00\x00\xff\x00\x00\xff\x00";
    const char frame2[] = "P6\n2 2\n255\n\x00\x00\xff\x00\x00\xff\x00\x00\xff\x00\x00\xff";
    bool wrote = true;
    for (int i = 0; i < 3; ++i) {
        std::ofstream out(temp / "Assets" / ("run_" + std::to_string(i) + ".ppm"),
                          std::ios::binary | std::ios::trunc);
        const char* data = i == 0 ? frame0 : i == 1 ? frame1 : frame2;
        const std::size_t size = i == 0 ? sizeof(frame0) - 1
                                 : i == 1 ? sizeof(frame1) - 1
                                          : sizeof(frame2) - 1;
        out.write(data, static_cast<std::streamsize>(size));
        wrote = wrote && static_cast<bool>(out);
    }
    check(wrote, "write three PPM animation frame fixtures");

    roe::ImageData images[3];
    bool all_loaded = true;
    for (int i = 0; i < 3; ++i) {
        std::string error;
        all_loaded = all_loaded &&
                     roe::LoadSpriteImage(temp.string(),
                                          "Assets/run_" + std::to_string(i) + ".ppm",
                                          images[i], &error) &&
                     images[i].IsValid() && images[i].width == 2 && images[i].height == 2;
    }
    check(all_loaded, "all three animation frames decode through the existing loader");
    check(images[0].pixels[0] == 255 && images[0].pixels[1] == 0 &&
              images[1].pixels[0] == 0 && images[1].pixels[1] == 255 &&
              images[2].pixels[0] == 0 && images[2].pixels[1] == 0 &&
              images[2].pixels[2] == 255,
          "each animation frame decodes to its own image data");
    {
        std::ofstream(temp / "outside.ppm", std::ios::binary | std::ios::trunc)
            .write(frame0, static_cast<std::streamsize>(sizeof(frame0) - 1));
        roe::ImageData image;
        std::string error;
        check(!roe::LoadSpriteImage(temp.string(), "../outside.ppm", image, &error) &&
                  error.find("outside") != std::string::npos,
              "animation frame traversal outside Assets/ rejected");
        error.clear();
        check(!roe::LoadSpriteImage(temp.string(), (temp / "outside.ppm").string(), image,
                                    &error) &&
                  error.find("outside") != std::string::npos,
              "absolute animation frame path rejected");
        error.clear();
        check(!roe::LoadSpriteImage(temp.string(), "Assets/missing_frame.png", image, &error) &&
                  error.find("missing") != std::string::npos,
              "missing animation frame rejected");
    }
    fs::remove_all(temp);
}

void document_tests() {
    const std::string json = R"({
      "format": "roe-scene-preview", "version": 3,
      "objects": [
        {"name": "Hero", "type": "Sprite2D", "position": [1.5, -2, 0],
         "rotation": [0, 0, 0.5], "scale": [1, 1, 1], "id": 1,
         "sprite": {"texture": "Assets/run_0.png", "size": [2, 2], "order": 4},
         "spriteAnimation": {"frames": ["Assets/run_0.png", "Assets/run_1.jpg", "Assets/run_2.bmp"],
                             "fps": 12.5, "loop": false, "playing": false,
                             "futureAnimation": "keep"}},
        {"name": "Plain", "type": "Sprite2D", "position": [0, 0, 0], "id": 2,
         "sprite": {"texture": "Assets/idle.ppm", "size": [1, 1], "order": 0}}
      ]})";
    const auto parsed = roe::ParseSceneDocument(json);
    check(parsed.success, "animation scene parses");
    check(parsed.document.objects.size() == 2 && parsed.document.objects[0].has_sprite_animation &&
              parsed.document.objects[0].sprite_animation.frames.size() == 3 &&
              parsed.document.objects[0].sprite_animation.frames[0] == "Assets/run_0.png" &&
              parsed.document.objects[0].sprite_animation.frames[1] == "Assets/run_1.jpg" &&
              parsed.document.objects[0].sprite_animation.frames[2] == "Assets/run_2.bmp" &&
              near(parsed.document.objects[0].sprite_animation.fps, 12.5f) &&
              !parsed.document.objects[0].sprite_animation.loop &&
              !parsed.document.objects[0].sprite_animation.playing,
          "animation frames, fps, loop and playing parsed");
    check(!parsed.document.objects[1].has_sprite_animation,
          "object without spriteAnimation has no animation data");
    {
        roe::Scene scene("AnimDoc");
        std::string error;
        const auto entities = roe::InstantiateSceneDocument(scene, parsed.document, error);
        check(entities.size() == 2 && error.empty(), "animation scene instantiates");
        const auto* animation = entities[0].GetComponent<roe::SpriteAnimation>();
        check(animation != nullptr && animation->frames.size() == 3 &&
                  animation->frames[0] == "Assets/run_0.png" &&
                  animation->frames[1] == "Assets/run_1.jpg" &&
                  animation->frames[2] == "Assets/run_2.bmp" &&
                  near(animation->fps, 12.5f) && !animation->loop && !animation->playing &&
                  animation->current_frame == 0 && animation->elapsed_seconds == 0.0,
              "animation component instantiates with document values and frame 0 state");
        check(entities[1].GetComponent<roe::SpriteAnimation>() == nullptr,
              "object without spriteAnimation gets no animation component");
        // Playback position is runtime state: a fresh instantiation starts at frame 0.
        auto* editable = entities[1].GetComponent<roe::Sprite2D>();
        (void)editable;
    }
    const fs::path project = fs::temp_directory_path() / "roe-sprite-animation-doc-tests";
    fs::remove_all(project);
    fs::create_directories(project / "Assets");
    {
        const fs::path scene_path = project / "anim.roe.scene.json";
        std::string error;
        check(roe::SaveSceneDocumentFile(scene_path.string(), parsed.document, error),
              "save animation scene document");
        const auto reloaded = roe::LoadSceneDocumentFile(scene_path.string());
        check(reloaded.success && reloaded.document.objects.size() == 2,
              "reload animation scene document");
        const auto& before = parsed.document.objects[0];
        const auto& after = reloaded.document.objects[0];
        check(after.has_sprite_animation &&
                  after.sprite_animation.frames == before.sprite_animation.frames &&
                  after.sprite_animation.fps == before.sprite_animation.fps &&
                  after.sprite_animation.loop == before.sprite_animation.loop &&
                  after.sprite_animation.playing == before.sprite_animation.playing &&
                  after.has_sprite && after.sprite.texture == before.sprite.texture,
              "animation frames, fps, loop and playing are identical after save/reload");
        std::string once, twice;
        check(roe::SerializeSceneDocument(parsed.document, once, error) &&
                  roe::SerializeSceneDocument(reloaded.document, twice, error) &&
                  once == twice,
              "animation scene serializes identically after reload");
        check(once.find("\"spriteAnimation\"") != std::string::npos &&
                  once.find("\"frames\": [\"Assets/run_0.png\", \"Assets/run_1.jpg\", "
                            "\"Assets/run_2.bmp\"]") != std::string::npos &&
                  once.find("\"futureAnimation\": \"keep\"") != std::string::npos &&
                  once.find("\"version\": 3") != std::string::npos,
              "animation is written, unknown fields survive save and version stays 3");
        // The reloaded scene draws the same frame as before saving.
        roe::Scene before_scene("Before"), after_scene("After");
        roe::InstantiateSceneDocument(before_scene, parsed.document, error);
        roe::InstantiateSceneDocument(after_scene, reloaded.document, error);
        std::vector<roe::SpriteDrawItem> before_draws, after_draws;
        check(roe::CollectSpriteDraws(before_scene, before_draws, &error) &&
                  roe::CollectSpriteDraws(after_scene, after_draws, &error) &&
                  before_draws.size() == 2 && after_draws.size() == 2 &&
                  before_draws[0].texture_reference == after_draws[0].texture_reference &&
                  before_draws[1].texture_reference == after_draws[1].texture_reference,
              "reloaded animation draws the same frames");
    }

    // Old files without animation load unchanged and do not gain the key.
    const auto old = roe::ParseSceneDocument(
        R"({"format":"roe-scene-preview","version":2,"objects":[{"name":"Cube","position":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]}]})");
    check(old.success && !old.document.objects[0].has_sprite_animation,
          "old document without animation loads unchanged");
    std::string old_out, error;
    check(roe::SerializeSceneDocument(old.document, old_out, error) &&
              old_out.find("spriteAnimation") == std::string::npos,
          "old document does not gain an animation on save");

    // A legacy sprite document also stays animation-free.
    const auto old_sprite = roe::ParseSceneDocument(
        R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"S","sprite":{"texture":"Assets/a.png"}}]})");
    check(old_sprite.success && !old_sprite.document.objects[0].has_sprite_animation,
          "existing sprite document without animation loads unchanged");

    // Legacy world-space document with an animation migrates and keeps it.
    const auto legacy = roe::ParseSceneDocument(R"({
      "format":"roe-scene-preview","version":2,"objects":[
        {"name":"Parent","position":[10,0,0],"rotation":[0,0,0],"scale":[1,1,1],"id":1},
        {"name":"Child","position":[12,1,0],"rotation":[0,0,0],"scale":[1,1,1],"id":2,"parent":1,
         "sprite":{"texture":"Assets/f0.png","size":[1,1],"order":0},
         "spriteAnimation":{"frames":["Assets/f0.png","Assets/f1.png"],"fps":6,"loop":true}}]})");
    check(legacy.success && legacy.document.objects[1].has_sprite_animation &&
              legacy.document.objects[1].sprite_animation.frames.size() == 2 &&
              near(legacy.document.objects[1].sprite_animation.fps, 6.0f) &&
              legacy.document.objects[1].sprite_animation.loop &&
              legacy.document.objects[1].sprite_animation.playing &&
              near(legacy.document.objects[1].position.x, 2.0f),
          "legacy v2 document migrates while keeping animation data");

    // Defaults when optional fields are absent.
    const auto defaults = roe::ParseSceneDocument(
        R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"S","sprite":{"texture":"Assets/a.png"},"spriteAnimation":{"frames":["Assets/a.png"]}}]})");
    check(defaults.success && defaults.document.objects[0].has_sprite_animation &&
              near(defaults.document.objects[0].sprite_animation.fps, 12.0f) &&
              defaults.document.objects[0].sprite_animation.loop &&
              defaults.document.objects[0].sprite_animation.playing,
          "animation fps/loop/playing default when omitted");

    // Rejection of broken animation documents.
    auto reject_animation = [](const std::string& animation_text, const char* needle) {
        const std::string text =
            R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"S","sprite":{"texture":"Assets/a.png"},"spriteAnimation":)" +
            animation_text + "}]}";
        const auto result = roe::ParseSceneDocument(text);
        check(!result.success, "broken animation document rejected");
        if (needle) {
            check(result.error.find(needle) != std::string::npos,
                  "animation error names the problem");
        }
    };
    reject_animation(R"({"frames":[]})", "non-empty array");
    reject_animation(R"({"fps":10})", "frames");
    reject_animation(R"({"frames":"Assets/a.png"})", "frames");
    reject_animation(R"({"frames":null})", "frames");
    reject_animation(R"({"frames":["Assets/a.png",5]})", "frame 1");
    reject_animation(R"({"frames":["Assets/a.png",""]})", "frame 1");
    reject_animation(R"({"frames":["Assets/a.png",null]})", "frame 1");
    reject_animation(R"({"frames":["../secret.png"]})", "outside");
    reject_animation(R"({"frames":["/abs/secret.png"]})", "outside");
    reject_animation(R"({"frames":["C:\\secret.png"]})", "outside");
    reject_animation(R"({"frames":["Assets/../secret.png"]})", "outside");
    reject_animation(R"({"frames":["Assets/a.tga"]})", "unsupported");
    reject_animation(R"({"frames":["Assets/a.png"],"fps":0})", "fps");
    reject_animation(R"({"frames":["Assets/a.png"],"fps":-1})", "fps");
    reject_animation(R"({"frames":["Assets/a.png"],"fps":1e300})", "fps");
    reject_animation(R"({"frames":["Assets/a.png"],"fps":1000.1})", "fps");
    reject_animation(R"({"frames":["Assets/a.png"],"fps":"fast"})", "fps");
    {
        const auto at_cap = roe::ParseSceneDocument(
            R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"S","sprite":{"texture":"Assets/a.png"},"spriteAnimation":{"frames":["Assets/a.png"],"fps":1000}}]})");
        check(at_cap.success && near(at_cap.document.objects[0].sprite_animation.fps, 1000.0f),
              "animation fps at the 1000 cap accepted in a document");
    }
    reject_animation(R"({"frames":["Assets/a.png"],"loop":"yes"})", "loop");
    reject_animation(R"({"frames":["Assets/a.png"],"playing":1})", "playing");
    reject_animation(R"({"frames":["Assets/a.png"]}x)", nullptr); // malformed JSON
    {
        const auto non_object = roe::ParseSceneDocument(
            R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"S","sprite":{"texture":"Assets/a.png"},"spriteAnimation":"x"}]})");
        check(!non_object.success && non_object.error.find("spriteAnimation") != std::string::npos,
              "non-object spriteAnimation rejected");
        const auto no_sprite = roe::ParseSceneDocument(
            R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"S","spriteAnimation":{"frames":["Assets/a.png"]}}]})");
        check(!no_sprite.success && no_sprite.error.find("requires a sprite") != std::string::npos,
              "animation without a sprite object rejected");
    }
    {
        // Frame count cap boundary in documents.
        std::string frames = "\"frames\":[";
        for (std::size_t i = 0; i < static_cast<std::size_t>(roe::kMaxSpriteAnimationFrames); ++i) {
            if (i) frames += ",";
            frames += "\"Assets/f.ppm\"";
        }
        frames += "]";
        const auto at_cap = roe::ParseSceneDocument(
            R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"S","sprite":{"texture":"Assets/f.ppm"},"spriteAnimation":{)" +
            frames + "}}]}");
        check(at_cap.success && at_cap.document.objects[0].sprite_animation.frames.size() ==
                                    roe::kMaxSpriteAnimationFrames,
              "1000 animation frames accepted in a document");
        frames.insert(frames.size() - 1, ",\"Assets/f.ppm\"");
        const auto over_cap = roe::ParseSceneDocument(
            R"({"format":"roe-scene-preview","version":3,"objects":[{"name":"S","sprite":{"texture":"Assets/f.ppm"},"spriteAnimation":{)" +
            frames + "}}]}");
        check(!over_cap.success && over_cap.error.find("too many frames") != std::string::npos,
              "1001 animation frames rejected in a document");
    }
    // A broken animation built programmatically is refused on save.
    {
        roe::SceneDocument doc;
        doc.version = 3;
        roe::SceneDocumentObject object;
        object.name = "BadAnimation";
        object.has_sprite = true;
        object.sprite.texture = "Assets/a.png";
        object.has_sprite_animation = true;
        object.sprite_animation.frames = {"Assets/a.png"};
        doc.objects.push_back(object);
        std::string out, save_error;
        object.sprite_animation.frames = {"Assets/a.png", "../outside.png"};
        doc.objects[0] = object;
        check(!roe::SerializeSceneDocument(doc, out, save_error) &&
                  save_error.find("outside") != std::string::npos &&
                  save_error.find("BadAnimation") != std::string::npos,
              "escaping animation frame refused at serialize with object name");
        object.sprite_animation.frames = {"Assets/a.png"};
        object.sprite_animation.fps = std::numeric_limits<float>::infinity();
        doc.objects[0] = object;
        check(!roe::SerializeSceneDocument(doc, out, save_error) &&
                  save_error.find("fps") != std::string::npos,
              "non-finite animation fps refused at serialize");
        object.sprite_animation.fps = 12.0f;
        object.sprite_animation.frames.assign(
            roe::kMaxSpriteAnimationFrames + 1, "Assets/a.png");
        doc.objects[0] = object;
        check(!roe::SerializeSceneDocument(doc, out, save_error) &&
                  save_error.find("too many frames") != std::string::npos,
              "over-cap animation frames refused at serialize");
        object.sprite_animation.frames = {"Assets/a.png"};
        object.has_sprite = false;
        doc.objects[0] = object;
        check(!roe::SerializeSceneDocument(doc, out, save_error) &&
                  save_error.find("requires a sprite") != std::string::npos,
              "animation without a sprite refused at serialize");
    }
    // Failed instantiation of an animation-without-sprite document leaves no ghosts.
    {
        roe::SceneDocument doc;
        doc.version = 3;
        roe::SceneDocumentObject object;
        object.name = "Ghost";
        object.has_sprite_animation = true;
        object.sprite_animation.frames = {"Assets/a.png"};
        doc.objects.push_back(object);
        roe::Scene ghost_scene("Ghost");
        std::string error;
        check(roe::InstantiateSceneDocument(ghost_scene, doc, error).empty() &&
                  !error.empty() && ghost_scene.EntityCount() == 0,
              "animation without a sprite refuses instantiation and leaves no entity");
    }
    fs::remove_all(project);
}

void c_api_tests() {
    RoeSceneHandle handle = RoeScene_Create("AnimApi");
    check(handle != nullptr, "C API scene created");
    const RoeSceneEntity entity = RoeScene_CreateEntity(handle, "Actor");
    check(entity != 0, "C API entity created");
    const char* frames[] = {"Assets/f0.png", "Assets/f1.png", "Assets/f2.png"};
    check(RoeScene_SetSpriteAnimation(handle, entity, frames, 3, 4.0f, 1, 1) == 0,
          "C API rejects an animation on an entity without a sprite");
    check(RoeScene_SetSprite(handle, entity, "Assets/f0.png", 1.0f, 1.0f, 0) == 1,
          "C API sprite set");
    check(RoeScene_SetSpriteAnimation(handle, entity, frames, 3, 4.0f, 1, 1) == 1,
          "C API animation set");
    std::uint32_t count = 0, current = 99;
    float fps = 0.0f;
    int loop = 0, playing = 0;
    check(RoeScene_GetSpriteAnimation(handle, entity, &count, &fps, &loop, &playing, &current) == 1 &&
              count == 3 && near(fps, 4.0f) && loop == 1 && playing == 1 && current == 0,
          "C API animation getter returns frames, fps, loop, playing and frame");
    char frame_text[64] = {};
    check(RoeScene_GetSpriteAnimationFrame(handle, entity, 1, frame_text, sizeof(frame_text)) == 1 &&
              std::string(frame_text) == "Assets/f1.png",
          "C API animation frame getter");
    check(RoeScene_GetSpriteAnimationFrame(handle, entity, 3, frame_text, sizeof(frame_text)) == 0,
          "C API animation frame getter rejects out-of-range index");
    check(RoeScene_AdvanceSpriteAnimations(handle, 0.25f) == 1 &&
              RoeScene_GetSpriteAnimation(handle, entity, nullptr, nullptr, nullptr, nullptr,
                                          &current) == 1 &&
              current == 1,
          "C API advance moves to frame 1");
    check(RoeScene_PauseSpriteAnimation(handle, entity) == 1 &&
              RoeScene_AdvanceSpriteAnimations(handle, 1.0f) == 1 &&
              RoeScene_GetSpriteAnimation(handle, entity, nullptr, nullptr, nullptr, &playing,
                                          &current) == 1 &&
              playing == 0 && current == 1,
          "C API pause holds the frame");
    check(RoeScene_PlaySpriteAnimation(handle, entity) == 1 &&
              RoeScene_AdvanceSpriteAnimations(handle, 0.25f) == 1 &&
              RoeScene_GetSpriteAnimation(handle, entity, nullptr, nullptr, nullptr, nullptr,
                                          &current) == 1 &&
              current == 2,
          "C API play resumes and advances");
    const char* bad_frames[] = {"Assets/f0.png", "../escape.png"};
    check(RoeScene_SetSpriteAnimation(handle, entity, bad_frames, 2, 4.0f, 1, 1) == 0,
          "C API rejects an escaping frame");
    check(RoeScene_SetSpriteAnimation(handle, entity, frames, 3,
                                      std::numeric_limits<float>::quiet_NaN(), 1, 1) == 0,
          "C API rejects NaN fps");
    check(RoeScene_SetSpriteAnimation(handle, entity, frames, 0, 4.0f, 1, 1) == 0,
          "C API rejects an empty frame list");
    check(RoeScene_SetSpriteAnimation(handle, entity, nullptr, 3, 4.0f, 1, 1) == 0,
          "C API rejects null frames");
    const char* null_frame[] = {"Assets/f0.png", nullptr};
    check(RoeScene_SetSpriteAnimation(handle, entity, null_frame, 2, 4.0f, 1, 1) == 0,
          "C API rejects a null frame entry");
    check(RoeScene_GetSpriteAnimation(handle, entity, &count, nullptr, nullptr, nullptr,
                                      &current) == 1 &&
              count == 3 && current == 2,
          "failed C API set keeps the previous animation");
    check(RoeScene_AdvanceSpriteAnimations(handle, std::numeric_limits<float>::quiet_NaN()) == 0,
          "C API rejects NaN delta");
    check(RoeScene_GetSpriteAnimation(handle, 999, nullptr, nullptr, nullptr, nullptr, nullptr) == 0,
          "C API animation getter rejects a missing entity");
    check(RoeScene_ClearSpriteAnimation(handle, entity) == 1 &&
              RoeScene_GetSpriteAnimation(handle, entity, nullptr, nullptr, nullptr, nullptr,
                                          nullptr) == 0,
          "C API clear animation");
    RoeScene_Destroy(handle);
}

} // namespace

int main() {
    validation_tests();
    advancing_tests();
    oneshot_and_pause_tests();
    scene_advance_tests();
    renderer_draw_tests();
    multi_frame_image_tests();
    document_tests();
    c_api_tests();
    std::cout << g_checks << " sprite animation checks passed\n";
    return 0;
}
