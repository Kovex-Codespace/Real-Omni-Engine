// Omni Script proof: examples/pin-push/Scripts/game.omni is transpiled
// to C++ at build time (roe_omnic) and compiled into this test. The
// script runs against the real PlaySession physics: hold D, the player
// box knocks the pins over, the script counts them and writes the
// score / WIN into ScoreText. This is the end-to-end check that a
// .omni script attached to a scene actually runs.
#include "roe_omni.h"
#include "roe_play.h"
#include "roe_scene_document.h"

#include <iostream>
#include <string>

#ifndef ROE_SAMPLE_PIN_GAME_SCENE
#define ROE_SAMPLE_PIN_GAME_SCENE \
    "examples/pin-push/Scenes/MainScene.roe.scene.json"
#endif
#ifndef ROE_SAMPLE_PIN_GAME_PROJECT
#define ROE_SAMPLE_PIN_GAME_PROJECT "examples/pin-push"
#endif

namespace roe::omni::generated {
void RegisterGame(Host& host, const std::string& owner);
}
extern "C" void RoeOmniRegister_Game(void* host, const char* owner);

namespace {
int failures = 0;
void require(bool ok, const char* what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}
std::string ExtraField(const roe::SceneDocumentObject& object,
                       const std::string& key) {
    for (const auto& field : object.extra_fields) {
        if (field.key == key) {
            std::string value = field.json_value;
            if (value.size() >= 2 && value.front() == '"')
                return value.substr(1, value.size() - 2);
            return value;
        }
    }
    return "";
}
void SyncToHost(const roe::SceneDocument& document, roe::omni::Host& host) {
    for (const auto& object : document.objects) {
        if (!host.FindObject(object.name))
            host.AddObject(object.name, object.position.x, object.position.y,
                           object.position.z, ExtraField(object, "group"));
        host.SetPosition(object.name, object.position.x, object.position.y,
                         object.position.z);
    }
}
} // namespace

int main() {
    const auto loaded = roe::LoadSceneDocumentFile(ROE_SAMPLE_PIN_GAME_SCENE);
    require(loaded.success, "sample scene loads");
    if (!loaded.success) {
        std::cerr << loaded.error << "\n";
        return 1;
    }
    const roe::SceneDocument document = loaded.document;

    // The script is attached on the Player object, so on hit other
    // means Player contact.
    bool attached = false;
    for (const auto& object : document.objects)
        if (object.name == "Player" &&
            ExtraField(object, "script") == "Scripts/game.omni")
            attached = true;
    require(attached, "Player object carries Scripts/game.omni");

    roe::PlaySession session;
    std::string error;
    // The scene attaches Scripts/game.omni, so Play needs the project
    // folder to transpile and run it (v0.7 Play wiring).
    require(session.Start(document, 0, ROE_SAMPLE_PIN_GAME_PROJECT, error),
            "play starts");
    if (!error.empty()) std::cerr << error << "\n";

    roe::omni::Host host;
    SyncToHost(document, host);
    if (auto* player = host.FindObject("Player")) {
        player->facing_x = 1;
        player->facing_z = 0;
    }
    roe::omni::generated::RegisterGame(host, "Player");
    host.Start();
    require(host.TextOf("ScoreText") != "WIN", "not won at start");

    roe::PlayInput input;
    input.right = true;
    roe::omni::KeyState keys;
    keys.down.insert("D");
    for (int i = 0; i < 60 * 8; ++i) {
        require(session.Step(1.0f / 60.0f, input), "play step");
        SyncToHost(session.Document(), host);
        host.Update(1.0 / 60.0, keys);
        if (host.TextOf("ScoreText") == "WIN") break;
    }

    std::cout << "ScoreText: " << host.TextOf("ScoreText") << "\n";
    for (const auto& log : host.Logs()) std::cout << "log: " << log << "\n";
    require(host.TextOf("ScoreText") == "WIN",
            "script counts all pins and shows WIN");
    const auto* game = host.FindObject("Game");
    require(game != nullptr && game->fields.count("score") == 1 &&
                game->fields.at("score").AsNumber() == 6,
            "Game.score is 6");
    bool saw_hit = false;
    for (const auto& log : host.Logs())
        if (log.rfind("hit", 0) == 0) saw_hit = true;
    require(saw_hit, "on hit other fired");

    session.Stop();

    // Exported-player path (Web): the script is registered statically
    // under a reference that does not exist on disk, so Play can only
    // succeed through the compiled-in registration -- no compiler, no
    // script file. This is exactly how the wasm player runs it.
    roe::RegisterStaticPlayScript("Scripts/static-only.omni",
                                 &RoeOmniRegister_Game);
    roe::SceneDocument static_document = document;
    for (auto& object : static_document.objects)
        for (auto& field : object.extra_fields)
            if (field.key == "script")
                field.json_value = "\"Scripts/static-only.omni\"";
    roe::PlaySession static_session;
    std::string static_error;
    require(static_session.Start(static_document, 0,
                                 ROE_SAMPLE_PIN_GAME_PROJECT, static_error),
            "play starts from static script registration");
    if (!static_error.empty()) std::cerr << static_error << "\n";
    require(static_session.HasScripts(), "static script attached");
    for (int i = 0; i < 60 * 8; ++i) {
        require(static_session.Step(1.0f / 60.0f, input),
                "static play step");
        if (static_session.ScriptTextOf("ScoreText") == "WIN") break;
    }
    std::cout << "static ScoreText: "
              << static_session.ScriptTextOf("ScoreText") << "\n";
    require(static_session.ScriptTextOf("ScoreText") == "WIN",
            "static script counts pins and shows WIN");
    require(static_session.ScriptError().empty(), "no static script error");
    static_session.Stop();

    // Pause freezes physics, scripts and time; resume continues.
    roe::PlaySession pause_session;
    std::string pause_error;
    require(pause_session.Start(static_document, 0,
                                ROE_SAMPLE_PIN_GAME_PROJECT, pause_error),
            "pause play starts");
    for (int i = 0; i < 30; ++i)
        require(pause_session.Step(1.0f / 60.0f, input), "pre-pause step");
    const auto frozen = pause_session.Positions();
    pause_session.SetPaused(true);
    require(pause_session.IsPaused(), "paused flag");
    for (int i = 0; i < 60 * 4; ++i)
        require(pause_session.Step(1.0f / 60.0f, input), "paused step");
    const auto still = pause_session.Positions();
    bool unchanged = frozen.size() == still.size();
    for (std::size_t i = 0; unchanged && i < frozen.size(); ++i)
        unchanged = frozen[i].local_position.x == still[i].local_position.x &&
                    frozen[i].local_position.y == still[i].local_position.y &&
                    frozen[i].local_position.z == still[i].local_position.z;
    require(unchanged, "pause freezes every body");
    require(pause_session.ScriptTextOf("ScoreText") != "WIN",
            "pause freezes scripts");
    pause_session.SetPaused(false);
    for (int i = 0; i < 60 * 8; ++i) {
        require(pause_session.Step(1.0f / 60.0f, input), "resumed step");
        if (pause_session.ScriptTextOf("ScoreText") == "WIN") break;
    }
    require(pause_session.ScriptTextOf("ScoreText") == "WIN",
            "resume reaches WIN");
    pause_session.Stop();

    if (failures != 0) return 1;
    std::cout << "omni pin game tests passed\n";
    return 0;
}
