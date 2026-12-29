// Sample game proof: examples/pin-push loads, plays, and the player
// box knocks the pin stack over. This is the smallest end-to-end check
// that a game made with ROE alone actually plays: scene document ->
// PlaySession -> WASD input -> physics -> pins displaced.
//
// Win rule (also in examples/pin-push/README.md): every pin counts as
// knocked down when it has moved at least 1m horizontally from where it
// started or dropped at least 0.75m. The same rule now lives in
// Scripts/game.omni (see omni_pin_game_tests.cpp); this test keeps the
// raw physics proof.
#include "roe_play.h"
#include "roe_scene_document.h"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#ifndef ROE_SAMPLE_PIN_GAME_SCENE
#define ROE_SAMPLE_PIN_GAME_SCENE \
    "examples/pin-push/Scenes/MainScene.roe.scene.json"
#endif
#ifndef ROE_SAMPLE_PIN_GAME_PROJECT
#define ROE_SAMPLE_PIN_GAME_PROJECT "examples/pin-push"
#endif

namespace {
int failures = 0;
void require(bool ok, const char* what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}
const roe::SceneDocumentObject* Find(const roe::SceneDocument& doc,
                                     const std::string& name) {
    for (const auto& object : doc.objects)
        if (object.name == name) return &object;
    return nullptr;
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
    require(document.objects.size() == 14, "sample has 14 objects");
    const auto* player = Find(document, "Player");
    require(player != nullptr && player->has_physics &&
                !player->physics.is_static,
            "player is a dynamic physics box");
    std::vector<roe::Vec3> pin_starts;
    for (int i = 1; i <= 6; ++i) {
        const auto* pin = Find(document, "Pin" + std::to_string(i));
        require(pin != nullptr && pin->has_physics &&
                    !pin->physics.is_static,
                "pin is a dynamic physics sphere");
        if (pin) pin_starts.push_back(pin->position);
    }
    require(pin_starts.size() == 6, "six pins stacked");

    // Save -> reload keeps every object and its physics.
    std::string text;
    std::string error;
    require(roe::SerializeSceneDocument(document, text, error),
            "sample scene serializes");
    const auto reparsed = roe::ParseSceneDocument(text);
    require(reparsed.success, "sample scene reparses");
    require(reparsed.document.objects.size() == document.objects.size(),
            "round-trip keeps object count");
    const auto* reparsed_player = Find(reparsed.document, "Player");
    require(reparsed_player != nullptr && reparsed_player->has_physics,
            "round-trip keeps player physics");

    // Play: hold D (+X) and drive into the pin stack.
    roe::PlaySession session;
    // The scene attaches Scripts/game.omni, so Play needs the project
    // folder to transpile and run it (v0.7 Play wiring).
    require(session.Start(document, 0, ROE_SAMPLE_PIN_GAME_PROJECT, error),
            "play starts");
    if (!error.empty()) std::cerr << error << "\n";
    require(session.InputTargetId() == player->id,
            "player is the input target");
    roe::PlayInput input;
    input.right = true;
    for (int i = 0; i < 60 * 6; ++i)
        require(session.Step(1.0f / 60.0f, input), "play step");
    const roe::SceneDocument& played = session.Document();
    const auto* played_player = Find(played, "Player");
    require(played_player != nullptr &&
                played_player->position.x > player->position.x + 3.0f,
            "player drove forward into the pins");

    int knocked = 0;
    for (int i = 1; i <= 6; ++i) {
        const auto* pin = Find(played, "Pin" + std::to_string(i));
        if (!pin) continue;
        const roe::Vec3 start = pin_starts[static_cast<std::size_t>(i - 1)];
        const float dx = pin->position.x - start.x;
        const float dz = pin->position.z - start.z;
        const float horizontal = std::sqrt(dx * dx + dz * dz);
        const float dropped = start.y - pin->position.y;
        if (horizontal >= 1.0f || dropped >= 0.75f) ++knocked;
        std::cout << "Pin" << i << " moved " << horizontal << "m, dropped "
                  << dropped << "m\n";
    }
    std::cout << "pins knocked down: " << knocked << "/6\n";
    require(knocked >= 4, "player knocks most pins down");

    session.Stop();
    const auto* original_player = Find(document, "Player");
    require(original_player != nullptr &&
                original_player->position.x == player->position.x,
            "stop leaves the original scene untouched");

    if (failures != 0) return 1;
    std::cout << "sample pin game tests passed\n";
    return 0;
}

