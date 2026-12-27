#include "roe_cli.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

void require(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::abort(); }
}

struct Result { int code; std::string out; std::string err; };
Result run(std::vector<std::string> args) {
    std::ostringstream out, err;
    const int code = roe::cli::RunCli(args, out, err);
    return {code, out.str(), err.str()};
}

int main() {
    const fs::path base = fs::temp_directory_path() / "roe-cli-tests";
    fs::remove_all(base);
    fs::create_directories(base);

    // version / help / usage errors
    require(run({"version"}).code == 0, "version exits 0");
    require(run({"--help"}).out.find("roe new") != std::string::npos, "help lists new");
    require(run({}).code == 2, "no command is usage error");
    require(run({"bogus"}).code == 2, "unknown command is usage error");
    require(run({"check"}).code == 2, "check without file is usage error");
    require(run({"check", "x.json", "--bogus"}).code == 2, "unknown option rejected");
    require(run({"import", "m.glb"}).code == 2, "import needs --project");

    // new: creates an editor-openable project, refuses overwrite
    const fs::path project = base / "MyGame";
    const auto created = run({"new", project.string()});
    require(created.code == 0, "new succeeds");
    require(fs::is_regular_file(project / "project.roe.json"), "manifest written");
    require(fs::is_directory(project / "Assets"), "Assets dir created");
    const fs::path scene = project / "Scenes" / "MainScene.roe.scene.json";
    require(fs::is_regular_file(scene), "starter scene written");
    require(run({"new", project.string()}).code == 1, "new refuses non-empty dir");

    // check: starter scene validates with hierarchy summary
    const auto checked = run({"check", scene.string(), "--project", project.string()});
    require(checked.code == 0, "starter scene checks OK");
    require(checked.out.find("3 object(s)") != std::string::npos, "entity count printed");
    require(checked.out.find("Cube") != std::string::npos, "hierarchy printed");

    // check: invalid scene and missing file fail nonzero
    const fs::path bad = base / "bad.json";
    { std::ofstream(bad) << "{\"format\":\"other\",\"version\":2,\"objects\":[]}"; }
    require(run({"check", bad.string()}).code == 1, "invalid scene rejected");
    require(run({"check", (base / "missing.json").string()}).code == 1,
            "missing scene rejected");

    // check: missing model source is an error when project is known
    const fs::path with_model = base / "model-scene.json";
    { std::ofstream(with_model)
        << "{\"format\":\"roe-scene-preview\",\"version\":2,\"objects\":["
           "{\"name\":\"Robot\",\"type\":\"Imported Model\",\"primitiveType\":null,"
           "\"position\":[0,0,0],\"rotation\":[0,0,0],\"scale\":[1,1,1],"
           "\"source\":\"Assets/robot.glb\",\"parent\":null,\"id\":1}]}"; }
    require(run({"check", with_model.string(), "--project", project.string()}).code == 1,
            "missing model source rejected");

    // import: error cases
    require(run({"import", (base / "nope.glb").string(), "--project",
                 project.string()}).code == 1,
            "missing model rejected");
    const fs::path txt = base / "notes.txt";
    { std::ofstream(txt) << "hello"; }
    require(run({"import", txt.string(), "--project", project.string()}).code == 1,
            "unsupported format rejected");
    const fs::path glb = base / "robot.glb";
    { std::ofstream(glb, std::ios::binary) << "not-a-real-glb"; }
    require(run({"import", glb.string(), "--project", base.string()}).code == 1,
            "non-project dir rejected");

    // import: copies into Assets with a portable reference. Without the
    // Assimp importer linked this is copy-only with a clear note; with it,
    // a bogus .glb must be rejected and not left behind.
    const auto imported = run({"import", glb.string(), "--project", project.string()});
#ifdef ROE_CLI_HAS_ASSETS
    require(imported.code == 1, "bogus glb rejected by importer");
    require(!fs::exists(project / "Assets" / "robot.glb"),
            "rejected import leaves no copy");
#else
    require(imported.code == 0, "copy-only import succeeds without Assimp");
    require(fs::is_regular_file(project / "Assets" / "robot.glb"), "model copied");
    require(imported.out.find("Assets/robot.glb") != std::string::npos,
            "portable reference printed");
    require(imported.out.find("not validated") != std::string::npos,
            "fallback is explicit");
    // Re-import of identical bytes reuses; different bytes get a suffix.
    require(run({"import", glb.string(), "--project", project.string()}).code == 0,
            "identical re-import reuses");
    { std::ofstream(glb, std::ios::binary) << "different-bytes"; }
    const auto second = run({"import", glb.string(), "--project", project.string()});
    require(second.code == 0 &&
                second.out.find("Assets/robot-2.glb") != std::string::npos,
            "collision gets suffix");
#endif

    // run: invalid scene fails before launching; missing viewport is a
    // clear error, never fake success.
    require(run({"run", bad.string()}).code == 1, "run rejects invalid scene");
#ifndef _WIN32
    setenv("ROE_NATIVE_VIEWPORT", "/nonexistent/roe_native_viewport", 1);
    const auto no_viewport = run({"run", scene.string(), "--project", project.string()});
    require(no_viewport.code == 1, "missing viewport fails");
    require(no_viewport.err.find("not found") != std::string::npos,
            "missing viewport error is clear");
    // A stand-in executable proves the spawn path and exit-code plumbing.
    setenv("ROE_NATIVE_VIEWPORT", "/bin/true", 1);
    require(run({"run", scene.string(), "--frames", "5"}).code == 0,
            "run spawns viewport and propagates exit 0");
    setenv("ROE_NATIVE_VIEWPORT", "/bin/false", 1);
    require(run({"run", scene.string()}).code == 1, "viewport failure propagates");
    unsetenv("ROE_NATIVE_VIEWPORT");
#endif
    require(run({"run", scene.string(), "--frames", "0"}).code == 2,
            "frames must be positive");

    fs::remove_all(base);
    std::cout << "cli tests passed\n";
    return 0;
}
