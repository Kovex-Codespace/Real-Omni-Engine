// Play wiring (v0.7 finishing slice): pressing Play transpiles the
// attached .omni script to C++, compiles and loads it, and runs it
// against the real PlaySession physics. The proof game must reach WIN,
// its `play sound "hit.wav"` must go through the audio foundation
// (silent without a device), script logs must drain, and script errors
// must carry the original .omni line.
#include "roe_play.h"
#include "roe_scene_document.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#ifndef ROE_SAMPLE_PIN_GAME_PROJECT
#define ROE_SAMPLE_PIN_GAME_PROJECT "examples/pin-push"
#endif
#ifndef ROE_SAMPLE_PIN_GAME_SCENE
#define ROE_SAMPLE_PIN_GAME_SCENE \
    "examples/pin-push/Scenes/MainScene.roe.scene.json"
#endif

namespace {
int failures = 0;
void require(bool ok, const char* what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}

roe::SceneDocument OneObjectScene(const std::string& script) {
    roe::SceneDocument document;
    document.version = 3;
    roe::SceneDocumentObject object;
    object.id = 1;
    object.has_id = true;
    object.name = "Player";
    object.type = "Empty";
    object.extra_fields.push_back({"script", "\"" + script + "\""});
    document.objects.push_back(object);
    return document;
}

void WriteFile(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path);
    out << text;
}
} // namespace

int main() {
    namespace fs = std::filesystem;
    const auto loaded = roe::LoadSceneDocumentFile(ROE_SAMPLE_PIN_GAME_SCENE);
    require(loaded.success, "sample scene loads");
    if (!loaded.success) return 1;

    {
        roe::PlaySession session;
        std::string error;
        require(session.Start(loaded.document, 0,
                              ROE_SAMPLE_PIN_GAME_PROJECT, error),
                "play starts with attached script");
        if (!error.empty()) std::cerr << error << "\n";
        require(session.HasScripts(), "script attached");
        roe::PlayInput input;
        input.right = true;
        bool saw_hit_log = false;
        bool saw_voice = false;
        for (int i = 0; i < 60 * 8; ++i) {
            require(session.Step(1.0f / 60.0f, input), "play step");
            for (const auto& line : session.DrainScriptLogs())
                if (line.rfind("hit", 0) == 0) saw_hit_log = true;
            // hit.wav is only a few milliseconds long; polling active
            // voices races the audio thread, so count started sounds.
            if (session.SoundPlayCount() > 0) saw_voice = true;
            if (session.ScriptTextOf("ScoreText") == "WIN") break;
        }
        std::cout << "ScoreText: " << session.ScriptTextOf("ScoreText")
                  << "\n";
        require(session.ScriptTextOf("ScoreText") == "WIN",
                "play-compiled script counts pins and shows WIN");
        require(saw_hit_log, "script log drained");
        require(saw_voice, "play sound started a voice (silent ok)");
        require(session.ScriptError().empty(), "no script error");
        session.Stop();
        require(!session.IsPlaying(), "stop cleans up");
        require(session.ActiveSoundVoices() == 0, "stop silences sound");
    }

    // Script errors carry the original .omni line, at Play start and
    // during a step; missing sounds name the line too.
    const fs::path project =
        fs::temp_directory_path() / "roe-play-script-tests";
    fs::remove_all(project);
    WriteFile(project / "Scripts" / "bad.omni",
              "score = 0\nscore = score + missing_name +\n");
    WriteFile(project / "Scripts" / "loud.omni",
              "on update:\n    play sound \"nope.wav\"\n");
    WriteFile(project / "Scripts" / "escape.omni", "log \"x\"\n");
    {
        roe::PlaySession session;
        std::string error;
        require(!session.Start(OneObjectScene("Scripts/bad.omni"), 0,
                               project.string(), error),
                "broken script fails Play start");
        std::cout << "bad script error: " << error << "\n";
        require(error.find("line 2") != std::string::npos,
                "error carries .omni line");
    }
    {
        roe::PlaySession session;
        std::string error;
        require(session.Start(OneObjectScene("Scripts/loud.omni"), 0,
                              project.string(), error),
                "missing-sound script starts");
        require(session.Step(1.0f / 60.0f, roe::PlayInput{}),
                "step survives script error");
        std::cout << "missing sound error: " << session.ScriptError()
                  << "\n";
        require(session.ScriptError().find("line 2") != std::string::npos,
                "missing sound error carries .omni line");
        session.Stop();
    }
    {
        roe::PlaySession session;
        std::string error;
        require(!session.Start(OneObjectScene("../escape.omni"), 0,
                               project.string(), error),
                "script escape rejected");
    }
    fs::remove_all(project);

    if (failures != 0) return 1;
    std::cout << "play script tests passed\n";
    return 0;
}
