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
    require(fs::is_regular_file(project / "project.roe"), "manifest written");
    require(fs::is_directory(project / "Assets"), "Assets dir created");
    const fs::path scene = project / "Scenes" / "Main.rsc";
    require(fs::is_regular_file(scene), "starter scene written");
    require(run({"new", project.string()}).code == 1, "new refuses non-empty dir");
    require(!fs::exists(project / "project.roe.json"), "no legacy manifest written");
    require(!fs::exists(project / "Scenes" / "MainScene.roe.scene.json"),
            "no legacy scene written");

    // legacy names: an older project (project.roe.json +
    // MainScene.roe.scene.json) still validates with --project
    const fs::path legacy = base / "LegacyGame";
    fs::create_directories(legacy / "Scenes");
    fs::create_directories(legacy / "Assets");
    fs::copy_file(project / "project.roe", legacy / "project.roe.json");
    const fs::path legacy_scene = legacy / "Scenes" / "MainScene.roe.scene.json";
    fs::copy_file(scene, legacy_scene);
    require(run({"check", legacy_scene.string(), "--project", legacy.string()}).code == 0,
            "legacy-named project checks OK");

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

    // check: material texture references (valid, missing, outside project, unsupported)
    const fs::path valid_tex = project / "Assets" / "albedo.ppm";
    { std::ofstream out(valid_tex, std::ios::binary);
      const char ppm[] = "P6\n1 1\n255\n\xff\x00\x00";
      out.write(ppm, sizeof(ppm) - 1); }
    const fs::path outside_tex = base / "outside.ppm";
    { std::ofstream(outside_tex, std::ios::binary) << "P6\n1 1\n255\n\x00\xff\x00"; }

    const fs::path mat_ok = base / "mat-ok.json";
    { std::ofstream(mat_ok)
        << "{\"format\":\"roe-scene-preview\",\"version\":2,\"objects\":["
           "{\"name\":\"Box\",\"type\":\"Mesh\",\"primitiveType\":\"cube\","
           "\"position\":[0,0,0],\"rotation\":[0,0,0],\"scale\":[1,1,1],"
           "\"source\":null,\"parent\":null,\"id\":1,"
           "\"material\":{\"baseColor\":[1,1,1,1],\"baseColorTexture\":\"Assets/albedo.ppm\"}}]}"; }
    const auto mat_ok_res = run({"check", mat_ok.string(), "--project", project.string()});
    require(mat_ok_res.code == 0, "valid material texture passes roe check");
    require(mat_ok_res.out.find("tex=Assets/albedo.ppm") != std::string::npos,
            "material summary printed by roe check");

    const fs::path mat_missing = base / "mat-missing.json";
    { std::ofstream(mat_missing)
        << "{\"format\":\"roe-scene-preview\",\"version\":2,\"objects\":["
           "{\"name\":\"Box\",\"type\":\"Mesh\",\"primitiveType\":\"cube\","
           "\"id\":1,\"material\":{\"baseColor\":[1,1,1,1],\"baseColorTexture\":\"Assets/nope.ppm\"}}]}"; }
    const auto mat_missing_res = run({"check", mat_missing.string(), "--project", project.string()});
    require(mat_missing_res.code == 1 &&
                mat_missing_res.err.find("missing texture") != std::string::npos,
            "missing texture fails with clear error");

    const fs::path mat_escape = base / "mat-escape.json";
    { std::ofstream(mat_escape)
        << "{\"format\":\"roe-scene-preview\",\"version\":2,\"objects\":["
           "{\"name\":\"Box\",\"type\":\"Mesh\",\"primitiveType\":\"cube\","
           "\"id\":1,\"material\":{\"baseColor\":[1,1,1,1],\"baseColorTexture\":\"../outside.ppm\"}}]}"; }
    const auto mat_escape_res = run({"check", mat_escape.string(), "--project", project.string()});
    require(mat_escape_res.code == 1 &&
                mat_escape_res.err.find("outside the project") != std::string::npos,
            "escaping texture fails with clear error");
    require(run({"check", mat_escape.string()}).code == 1,
            "escaping texture fails even without --project");

    const fs::path mat_abs = base / "mat-abs.json";
    { std::ofstream(mat_abs)
        << "{\"format\":\"roe-scene-preview\",\"version\":2,\"objects\":["
           "{\"name\":\"Box\",\"type\":\"Mesh\",\"primitiveType\":\"cube\","
           "\"id\":1,\"material\":{\"baseColor\":[1,1,1,1],\"baseColorTexture\":\""
        << outside_tex.string() << "\"}}]}"; }
    const auto mat_abs_res = run({"check", mat_abs.string(), "--project", project.string()});
    require(mat_abs_res.code == 1 &&
                mat_abs_res.err.find("outside the project") != std::string::npos,
            "absolute texture path fails with clear error");

    const fs::path mat_tga = base / "mat-tga.json";
    { std::ofstream(mat_tga)
        << "{\"format\":\"roe-scene-preview\",\"version\":2,\"objects\":["
           "{\"name\":\"Box\",\"type\":\"Mesh\",\"primitiveType\":\"cube\","
           "\"id\":1,\"material\":{\"baseColor\":[1,1,1,1],\"baseColorTexture\":\"Assets/pic.tga\"}}]}"; }
    const auto mat_tga_res = run({"check", mat_tga.string(), "--project", project.string()});
    require(mat_tga_res.code == 1 &&
                mat_tga_res.err.find("unsupported texture") != std::string::npos,
            "unsupported texture extension fails clearly");

    // check: a real PNG texture decodes and passes (v0.5).
    const std::uint8_t checker_png[] = {
        137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,2,8,6,0,0,0,
        114,182,13,36,0,0,0,23,73,68,65,84,120,156,5,193,1,1,0,0,0,130,32,166,247,
        220,64,36,67,149,14,66,212,8,121,130,89,202,98,0,0,0,0,73,69,78,68,174,66,96,130};
    { std::ofstream png_file(project / "Assets" / "pic.png", std::ios::binary);
      png_file.write(reinterpret_cast<const char*>(checker_png), sizeof(checker_png)); }
    const fs::path mat_png = base / "mat-png.json";
    { std::ofstream(mat_png)
        << "{\"format\":\"roe-scene-preview\",\"version\":2,\"objects\":["
           "{\"name\":\"Box\",\"type\":\"Mesh\",\"primitiveType\":\"cube\","
           "\"id\":1,\"material\":{\"baseColor\":[1,1,1,1],\"baseColorTexture\":\"Assets/pic.png\"}}]}"; }
    const auto mat_png_res = run({"check", mat_png.string(), "--project", project.string()});
    require(mat_png_res.code == 0, "PNG texture passes roe check");

    // check: a real baseline JPG texture is accepted and decoded (v0.5).
    const std::uint8_t checker_jpg[] = {
        255,216,255,254,0,15,76,97,118,99,54,49,46,51,46,49,
        48,48,0,255,219,0,67,0,8,4,4,4,4,4,5,5,
        5,5,5,5,6,6,6,6,6,6,6,6,6,6,6,6,
        6,7,7,7,8,8,8,7,7,7,6,6,7,7,8,8,
        8,8,9,9,9,8,8,8,8,9,9,10,10,10,12,12,
        11,11,14,14,14,17,17,20,255,196,0,77,0,1,1,0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,6,7,1,
        1,1,1,0,0,0,0,0,0,0,0,0,0,0,0,0,
        7,8,6,16,1,0,0,0,0,0,0,0,0,0,0,0,
        0,0,0,0,0,17,1,0,0,0,0,0,0,0,0,0,
        0,0,0,0,0,0,0,255,192,0,17,8,0,16,0,16,
        3,1,18,0,2,18,0,3,18,0,255,218,0,12,3,1,
        0,2,17,3,17,0,63,0,22,32,202,42,163,250,107,94,
        86,148,88,84,20,154,223,255,217,
    };
    { std::ofstream jpg_file(project / "Assets" / "pic.jpg", std::ios::binary);
      jpg_file.write(reinterpret_cast<const char*>(checker_jpg), sizeof(checker_jpg)); }
    const fs::path mat_jpg = base / "mat-jpg.json";
    { std::ofstream(mat_jpg)
        << "{\"format\":\"roe-scene-preview\",\"version\":2,\"objects\":["
           "{\"name\":\"Box\",\"type\":\"Mesh\",\"primitiveType\":\"cube\","
           "\"id\":1,\"material\":{\"baseColor\":[1,1,1,1],\"baseColorTexture\":\"Assets/pic.jpg\"}}]}"; }
    const auto mat_jpg_res = run({"check", mat_jpg.string(), "--project", project.string()});
    require(mat_jpg_res.code == 0, "JPG texture passes roe check");
    // Broken JPG contents fail even with an allowed extension.
    { std::ofstream(project / "Assets" / "broken.jpg", std::ios::binary)
        << "\xff\xd8not-a-real-jpg"; }
    const fs::path mat_broken_jpg = base / "mat-broken-jpg.json";
    { std::ofstream(mat_broken_jpg)
        << "{\"format\":\"roe-scene-preview\",\"version\":2,\"objects\":["
           "{\"name\":\"Box\",\"type\":\"Mesh\",\"primitiveType\":\"cube\","
           "\"id\":1,\"material\":{\"baseColor\":[1,1,1,1],\"baseColorTexture\":\"Assets/broken.jpg\"}}]}"; }
    const auto mat_broken_jpg_res =
        run({"check", mat_broken_jpg.string(), "--project", project.string()});
    require(mat_broken_jpg_res.code == 1 &&
                mat_broken_jpg_res.err.find("invalid texture image") != std::string::npos,
            "broken JPG texture fails roe check with clear error");

    // check: 2D sprite texture references (valid, missing, outside, broken).
    const fs::path sprite_ok = base / "sprite-ok.json";
    { std::ofstream(sprite_ok)
        << "{\"format\":\"roe-scene-preview\",\"version\":3,\"objects\":["
           "{\"name\":\"Hero\",\"type\":\"Sprite2D\",\"position\":[0,0,0],"
           "\"rotation\":[0,0,0],\"scale\":[1,1,1],\"id\":1,"
           "\"sprite\":{\"texture\":\"Assets/pic.png\",\"size\":[2,1],\"order\":4}}]}"; }
    const auto sprite_ok_res = run({"check", sprite_ok.string(), "--project", project.string()});
    require(sprite_ok_res.code == 0, "valid sprite texture passes roe check");
    require(sprite_ok_res.out.find("sprite=Assets/pic.png, order=4") != std::string::npos,
            "sprite summary printed by roe check");

    const fs::path sprite_missing = base / "sprite-missing.json";
    { std::ofstream(sprite_missing)
        << "{\"format\":\"roe-scene-preview\",\"version\":3,\"objects\":["
           "{\"name\":\"Hero\",\"id\":1,"
           "\"sprite\":{\"texture\":\"Assets/nope.png\",\"size\":[1,1],\"order\":0}}]}"; }
    const auto sprite_missing_res =
        run({"check", sprite_missing.string(), "--project", project.string()});
    require(sprite_missing_res.code == 1 &&
                sprite_missing_res.err.find("missing texture") != std::string::npos,
            "missing sprite texture fails with clear error");

    const fs::path sprite_escape = base / "sprite-escape.json";
    { std::ofstream(sprite_escape)
        << "{\"format\":\"roe-scene-preview\",\"version\":3,\"objects\":["
           "{\"name\":\"Hero\",\"id\":1,"
           "\"sprite\":{\"texture\":\"../outside.ppm\",\"size\":[1,1],\"order\":0}}]}"; }
    const auto sprite_escape_res =
        run({"check", sprite_escape.string(), "--project", project.string()});
    require(sprite_escape_res.code == 1 &&
                sprite_escape_res.err.find("outside the project") != std::string::npos,
            "escaping sprite texture fails with clear error");

    const fs::path sprite_broken = base / "sprite-broken.json";
    { std::ofstream(sprite_broken)
        << "{\"format\":\"roe-scene-preview\",\"version\":3,\"objects\":["
           "{\"name\":\"Hero\",\"id\":1,"
           "\"sprite\":{\"texture\":\"Assets/broken.jpg\",\"size\":[1,1],\"order\":0}}]}"; }
    const auto sprite_broken_res =
        run({"check", sprite_broken.string(), "--project", project.string()});
    require(sprite_broken_res.code == 1 &&
                sprite_broken_res.err.find("invalid sprite texture image") != std::string::npos,
            "broken sprite image fails roe check with clear error");

#ifndef _WIN32
    std::error_code sym_ec;
    fs::create_symlink(outside_tex, project / "Assets" / "escape-link.ppm", sym_ec);
    if (!sym_ec) {
        const fs::path mat_link = base / "mat-link.json";
        { std::ofstream(mat_link)
            << "{\"format\":\"roe-scene-preview\",\"version\":2,\"objects\":["
               "{\"name\":\"Box\",\"type\":\"Mesh\",\"primitiveType\":\"cube\","
               "\"id\":1,\"material\":{\"baseColor\":[1,1,1,1],\"baseColorTexture\":\"Assets/escape-link.ppm\"}}]}"; }
        const auto mat_link_res = run({"check", mat_link.string(), "--project", project.string()});
        require(mat_link_res.code == 1 &&
                    mat_link_res.err.find("outside project Assets/") != std::string::npos,
                "symlink escaping project fails with clear error");
    }
#endif

    // check: a broken image file fails even though it exists with a
    // supported extension (contents are decoded, not just stat'ed).
    { std::ofstream(project / "Assets" / "broken.bmp", std::ios::binary)
        << "BMnot-a-real-bmp"; }
    const fs::path mat_broken = base / "mat-broken.json";
    { std::ofstream(mat_broken)
        << "{\"format\":\"roe-scene-preview\",\"version\":2,\"objects\":["
           "{\"name\":\"Box\",\"type\":\"Mesh\",\"primitiveType\":\"cube\","
           "\"id\":1,\"material\":{\"baseColor\":[1,1,1,1],\"baseColorTexture\":\"Assets/broken.bmp\"}}]}"; }
    const auto mat_broken_res =
        run({"check", mat_broken.string(), "--project", project.string()});
    require(mat_broken_res.code == 1 &&
                mat_broken_res.err.find("invalid texture image") != std::string::npos,
            "broken texture image fails roe check with clear error");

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
