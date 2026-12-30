// Real Omni Engine CLI: the GUI editor is the main way to build a game,
// but the same engine core is reachable from a terminal. `roe new`,
// `roe import`, `roe check` and `roe run` cover the smallest honest
// game-making loop without opening the editor.
#include "roe_cli.h"
#include "roe_build_targets.h"

#include "roe_image.h"
#include "roe_scene.h"
#include "roe_omni.h"
#include "roe_scene_document.h"

#ifdef ROE_CLI_HAS_ASSETS
#include "roe_model_scene.h"
#endif

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ostream>
#include <sstream>
#include <system_error>
#ifndef _WIN32
#include <sys/wait.h>
#endif

#ifndef ROE_CLI_VERSION
#define ROE_CLI_VERSION "0.1.0-dev"
#endif

namespace roe::cli {
namespace {

namespace fs = std::filesystem;

constexpr const char* kUsage =
    "Real Omni Engine CLI\n"
    "\n"
    "usage:\n"
    "  roe version\n"
    "  roe new <dir>\n"
    "  roe check <scene-file> [--project <dir>]\n"
    "  roe run <scene-file> [--project <dir>] [--frames N]\n"
    "  roe import <model-file> --project <dir>\n"
    "  roe script check <file.omni>\n"
    "  roe script build <file.omni> [-o <out.cpp>]\n"
    "  roe build --target <linux|windows|mac|android|web|iphone|ipad> --project <dir> [--out <dir>]\n"
    "  roe build --target linux --project <dir> --package --engine-dir <engine> [--out <dir>]\n"
    "  roe --help\n"
    "\n"
    "The GUI editor is the main way to build a game; this CLI shares the\n"
    "same engine core and scene format, so a project made here opens in\n"
    "the editor and vice versa.\n";

int UsageError(std::ostream& err, const std::string& message) {
    err << "roe: " << message << "\n\n" << kUsage;
    return 2;
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool WriteFile(const fs::path& path, const std::string& content, std::string& error) {
    // Same atomic replace as scene saving: a failure mid-write must not
    // destroy a file that was already there.
    if (!WriteTextFileAtomically(path.string(), content, error)) {
        error = "cannot write " + path.string();
        return false;
    }
    return true;
}

bool PathWithin(const fs::path& base, const fs::path& target) {
    auto b = base.begin();
    auto t = target.begin();
    for (; b != base.end(); ++b, ++t) {
        if (t == target.end() || *b != *t) return false;
    }
    return true;
}

// Resolve a portable "Assets/<name>" (or bare "<name>") reference only
// when Assets/ and the file itself resolve inside the project, so a
// symlink cannot point the CLI at files outside it. Same rule as the
// texture/model resolvers in the engine.
bool ResolveProjectAsset(const std::string& project, const std::string& reference,
                         fs::path& out) {
    std::error_code ec;
    const fs::path canonical_root = fs::canonical(fs::path(project), ec);
    if (ec) return false;
    const fs::path canonical_assets =
        fs::weakly_canonical(canonical_root / "Assets", ec);
    if (ec || !PathWithin(canonical_root, canonical_assets) ||
        canonical_assets == canonical_root) {
        return false;
    }
    const fs::path source(reference);
    fs::path candidate = canonical_root;
    if (source.parent_path().filename() == "Assets" || source.has_parent_path()) {
        candidate /= source;
    } else {
        candidate /= "Assets";
        candidate /= source;
    }
    const fs::path canonical_candidate = fs::weakly_canonical(candidate, ec);
    if (ec || !PathWithin(canonical_assets, canonical_candidate) ||
        canonical_candidate == canonical_assets) {
        return false;
    }
    out = candidate;
    return true;
}

std::string JsonEscape(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) >= 0x20) out += c;
    }
    return out;
}

// Parses [--project <dir>] [--frames N] style options after the positional
// argument. Unknown options are usage errors, never silently ignored.
struct Options {
    std::string project;
    long frames = 0;
    bool has_frames = false;
};

bool ParseOptions(const std::vector<std::string>& args, std::size_t first,
                  bool allow_project, bool allow_frames, Options& options,
                  std::string& error) {
    for (std::size_t i = first; i < args.size(); ++i) {
        if (args[i] == "--project" && allow_project) {
            if (i + 1 >= args.size()) { error = "--project needs a directory"; return false; }
            options.project = args[++i];
        } else if (args[i] == "--frames" && allow_frames) {
            if (i + 1 >= args.size()) { error = "--frames needs a number"; return false; }
            char* end = nullptr;
            options.frames = std::strtol(args[++i].c_str(), &end, 10);
            if (end == args[i].c_str() || *end != '\0' || options.frames <= 0) {
                error = "--frames must be a positive number";
                return false;
            }
            options.has_frames = true;
        } else {
            error = "unknown option: " + args[i];
            return false;
        }
    }
    return true;
}

std::string StarterScene() {
    return "{\n"
           "  \"format\": \"roe-scene-preview\",\n"
           "  \"version\": 3,\n"
           "  \"viewport\": {\"cameraPosition\": [8, 6, 10], "
           "\"orbitTarget\": [0, 0.7, 0], \"gridVisible\": true},\n"
           "  \"objects\": [\n"
           "    {\"name\": \"Ground\", \"type\": \"Mesh\", \"primitiveType\": \"plane\",\n"
           "     \"position\": [0, 0, 0], \"rotation\": [-1.5707963, 0, 0],\n"
           "     \"scale\": [1, 1, 1], \"source\": null, \"parent\": null, \"id\": 1},\n"
           "    {\"name\": \"Cube\", \"type\": \"Mesh\", \"primitiveType\": \"cube\",\n"
           "     \"position\": [0, 0.75, 0], \"rotation\": [0, 0.6, 0],\n"
           "     \"scale\": [1, 1, 1], \"source\": null, \"parent\": null, \"id\": 2},\n"
           "    {\"name\": \"Ball\", \"type\": \"Mesh\", \"primitiveType\": \"sphere\",\n"
           "     \"position\": [2.2, 0.8, 0], \"rotation\": [0, 0, 0],\n"
           "     \"scale\": [1, 1, 1], \"source\": null, \"parent\": null, \"id\": 3}\n"
           "  ]\n"
           "}\n";
}

int CommandNew(const std::vector<std::string>& args, std::ostream& out,
               std::ostream& err) {
    if (args.size() != 2) return UsageError(err, "new needs exactly one directory");
    const fs::path root = args[1];
    std::error_code ec;
    if (fs::exists(root, ec)) {
        if (!fs::is_directory(root, ec) || !fs::is_empty(root, ec)) {
            err << "roe: refusing to overwrite non-empty path: " << root.string() << "\n";
            return 1;
        }
    }
    const std::string name = root.filename().empty() ? "MyGame" : root.filename().string();
    for (const char* dir : {"Assets", "Scenes", "Scripts"}) {
        if (!fs::create_directories(root / dir, ec) && ec) {
            err << "roe: cannot create " << (root / dir).string() << ": " << ec.message()
                << "\n";
            return 1;
        }
    }
    std::string error;
    const std::string manifest =
        "{\n  \"formatVersion\": 1,\n  \"engine\": \"Real Omni Engine\",\n"
        "  \"name\": \"" + JsonEscape(name) + "\",\n  \"template\": \"3d\",\n"
        "  \"startScene\": \"Scenes/Main.rsc\"\n}\n";
    if (!WriteFile(root / "project.roe", manifest, error) ||
        !WriteFile(root / "Scenes" / "Main.rsc", StarterScene(), error)) {
        err << "roe: " << error << "\n";
        return 1;
    }
    const std::string readme =
        "# " + name + "\n\nA Real Omni Engine project. Open it in the GUI editor,\n"
        "or keep working from the terminal:\n\n"
        "    roe check Scenes/Main.rsc --project .\n"
        "    roe import path/to/model.glb --project .\n"
        "    roe run Scenes/Main.rsc --project .\n";
    if (!WriteFile(root / "README.md", readme, error)) {
        err << "roe: " << error << "\n";
        return 1;
    }
    out << "Created project " << name << " in " << root.string() << "\n"
        << "Next:\n"
        << "  roe check " << (root / "Scenes" / "Main.rsc").string()
        << " --project " << root.string() << "\n"
        << "  roe run " << (root / "Scenes" / "Main.rsc").string()
        << " --project " << root.string() << "\n";
    return 0;
}

void PrintHierarchy(const SceneDocument& document, std::ostream& out) {
    // Roots first, children indented under their parent (document order).
    std::vector<std::size_t> order;
    std::vector<bool> placed(document.objects.size(), false);
    std::function<void(std::uint64_t, int)> walk = [&](std::uint64_t parent, int depth) {
        for (std::size_t i = 0; i < document.objects.size(); ++i) {
            const auto& object = document.objects[i];
            const bool is_child = object.has_parent && object.parent == parent;
            const bool is_root = depth == 0 && !object.has_parent;
            if (placed[i] || (!is_child && !is_root)) continue;
            placed[i] = true;
            out << "  " << std::string(static_cast<std::size_t>(depth) * 2, ' ')
                << (object.name.empty() ? "(unnamed)" : object.name);
            if (!object.primitive_type.empty()) out << " [" << object.primitive_type << "]";
            if (!object.source.empty()) out << " <" << object.source << ">";
            if (object.has_material) {
                const auto& c = object.material.base_color;
                out << " {color=" << c[0] << "," << c[1] << "," << c[2] << "," << c[3];
                if (object.material.HasTexture())
                    out << ", tex=" << object.material.base_color_texture;
                out << "}";
            }
            if (object.has_sprite) {
                out << " {sprite=" << object.sprite.texture << ", order="
                    << object.sprite.sort_order << "}";
            }
            if (object.has_sprite_animation) {
                out << " {animation=" << object.sprite_animation.frames.size() << " frames, fps="
                    << object.sprite_animation.fps
                    << (object.sprite_animation.loop ? ", loop" : ", once")
                    << (object.sprite_animation.playing ? "" : ", stopped") << "}";
            }
            out << "\n";
            if (object.has_id) walk(object.id, depth + 1);
        }
    };
    walk(0, 0);
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        if (!placed[i]) out << "  " << document.objects[i].name << " (unplaced)\n";
    }
}

int CommandCheck(const std::vector<std::string>& args, std::ostream& out,
                 std::ostream& err) {
    if (args.size() < 2) return UsageError(err, "check needs a scene file");
    Options options;
    std::string error;
    if (!ParseOptions(args, 2, true, false, options, error)) return UsageError(err, error);

    const auto loaded = LoadSceneDocumentFile(args[1]);
    if (!loaded.success) {
        err << "roe: invalid scene: " << loaded.error << "\n";
        return 1;
    }
    Scene scene("CliCheck");
    const auto entities = InstantiateSceneDocument(scene, loaded.document, error);
    if (!error.empty() || entities.size() != loaded.document.objects.size()) {
        err << "roe: invalid scene: " << error << "\n";
        return 1;
    }
    bool ok = true;
    for (const auto& object : loaded.document.objects) {
        if (!object.source.empty()) {
            const fs::path source(object.source);
            bool escapes = source.is_absolute();
            for (const auto& part : source) {
                if (part == "..") escapes = true;
            }
            if (escapes) {
                err << "roe: model source outside project: " << object.source << "\n";
                ok = false;
            } else if (options.project.empty()) {
                out << "note: source not verified (pass --project): " << object.source << "\n";
            } else {
                fs::path resolved;
                std::error_code ec;
                if (!ResolveProjectAsset(options.project, object.source, resolved)) {
                    err << "roe: model source outside project: " << object.source
                        << "\n";
                    ok = false;
                } else if (!fs::is_regular_file(resolved, ec)) {
                    err << "roe: missing model source: " << object.source << " (looked for "
                        << resolved.string() << ")\n";
                    ok = false;
                }
#ifdef ROE_CLI_HAS_ASSETS
                else {
                    // Import the model and validate its material textures:
                    // embedded images must decode, bundled images must stay
                    // inside Assets/ and decode.
                    ModelAsset asset;
                    const auto imported = ImportModel(resolved.string(), asset);
                    if (!imported.success) {
                        err << "roe: model import failed: " << object.source << " ("
                            << imported.error << ")\n";
                        ok = false;
                    } else {
                        for (const auto& model_material : asset.materials) {
                            if (model_material.embedded_texture_index >= 0) {
                                const auto& texture = asset.textures[static_cast<std::size_t>(
                                    model_material.embedded_texture_index)];
                                if (!texture.IsRawRgba()) {
                                    ImageData image;
                                    std::string image_error;
                                    if (!DecodeImageBytes(texture.bytes.data(),
                                                          texture.bytes.size(), image,
                                                          image_error)) {
                                        err << "roe: invalid embedded texture in "
                                            << object.source << " (" << image_error << ")\n";
                                        ok = false;
                                    }
                                }
                            } else if (!model_material.base_color_texture.empty()) {
                                std::string reference;
                                if (!ResolveModelTextureReference(
                                        object.source, model_material.base_color_texture,
                                        reference)) {
                                    err << "roe: model texture reference outside project: "
                                        << model_material.base_color_texture << " (in "
                                        << object.source << ")\n";
                                    ok = false;
                                } else {
                                    const auto check =
                                        ResolveTextureAssetPath(options.project, reference);
                                    ImageData image;
                                    std::string image_error;
                                    if (!check.Ok()) {
                                        err << "roe: " << check.error << " (in "
                                            << object.source << ")\n";
                                        ok = false;
                                    } else if (!LoadImageFile(check.resolved_path, image,
                                                              image_error)) {
                                        err << "roe: invalid texture image: " << reference
                                            << " (" << image_error << ")\n";
                                        ok = false;
                                    }
                                }
                            }
                        }
                    }
                }
#endif
            }
        }
        if (object.has_material && object.material.HasTexture()) {
            const std::string& tex = object.material.base_color_texture;
            std::string ref_error;
            if (!IsPortableTextureReference(tex, ref_error)) {
                err << "roe: invalid texture reference on '" << object.name << "': " << ref_error
                    << "\n";
                ok = false;
            } else if (!IsSupportedTextureExtension(tex)) {
                err << "roe: unsupported texture format on '" << object.name
                    << "' (supported: .png, .jpg, .jpeg, .bmp, .ppm): " << tex << "\n";
                ok = false;
            } else if (options.project.empty()) {
                out << "note: texture not verified (pass --project): " << tex << "\n";
            } else {
                const auto check = ResolveTextureAssetPath(options.project, tex);
                if (!check.Ok()) {
                    err << "roe: " << check.error << " (object '" << object.name << "')\n";
                    ok = false;
                } else {
                    // Existence is not enough: decode the image so a broken
                    // PNG/JPEG/BMP/PPM fails here instead of at render time.
                    ImageData image;
                    std::string image_error;
                    if (!LoadImageFile(check.resolved_path, image, image_error)) {
                        err << "roe: invalid texture image: " << tex << " (" << image_error
                            << ") (object '" << object.name << "')\n";
                        ok = false;
                    }
                }
            }
        }
        if (object.has_sprite) {
            const std::string& tex = object.sprite.texture;
            std::string ref_error;
            if (!IsPortableSpriteTextureReference(tex, ref_error)) {
                err << "roe: " << ref_error << " on '" << object.name << "'\n";
                ok = false;
            } else if (options.project.empty()) {
                out << "note: sprite texture not verified (pass --project): " << tex
                    << "\n";
            } else {
                const auto check = ResolveTextureAssetPath(options.project, tex);
                if (!check.Ok()) {
                    err << "roe: " << check.error << " (sprite texture on '"
                        << object.name << "')\n";
                    ok = false;
                } else {
                    ImageData image;
                    std::string image_error;
                    if (!LoadImageFile(check.resolved_path, image, image_error)) {
                        err << "roe: invalid sprite texture image: " << tex << " ("
                            << image_error << ") (object '" << object.name << "')\n";
                        ok = false;
                    }
                }
            }
        }
        if (object.has_sprite_animation) {
            const auto& animation = object.sprite_animation;
            for (std::size_t f = 0; f < animation.frames.size(); ++f) {
                const std::string& tex = animation.frames[f];
                std::string ref_error;
                if (!IsPortableSpriteTextureReference(tex, ref_error)) {
                    err << "roe: " << ref_error << " (sprite animation frame " << f
                        << " on '" << object.name << "')\n";
                    ok = false;
                } else if (options.project.empty()) {
                    out << "note: sprite animation frame not verified (pass --project): "
                        << tex << "\n";
                } else {
                    const auto check = ResolveTextureAssetPath(options.project, tex);
                    if (!check.Ok()) {
                        err << "roe: " << check.error << " (sprite animation frame " << f
                            << " on '" << object.name << "')\n";
                        ok = false;
                    } else {
                        ImageData image;
                        std::string image_error;
                        if (!LoadImageFile(check.resolved_path, image, image_error)) {
                            err << "roe: invalid sprite animation frame image: " << tex
                                << " (" << image_error << ") (sprite animation frame " << f
                                << " on '" << object.name << "')\n";
                            ok = false;
                        }
                    }
                }
            }
        }
    }
    if (ok) {
        out << "Scene OK: " << args[1] << "\n"
            << "  version " << loaded.document.version << ", "
            << loaded.document.objects.size() << " object(s), " << scene.EntityCount()
            << " native entit" << (scene.EntityCount() == 1 ? "y" : "ies") << "\n";
        PrintHierarchy(loaded.document, out);
        return 0;
    }
    err << "roe: scene check failed: " << args[1] << "\n";
    return 1;
}

std::string Quote(const std::string& text) {
    std::string out = "\"";
    for (char c : text) {
        if (c == '"' || c == '\\' || c == '$' || c == '`') out += '\\';
        out += c;
    }
    return out + "\"";
}

fs::path LocateViewport(const std::string& self_path) {
    std::error_code ec;
    if (const char* env = std::getenv("ROE_NATIVE_VIEWPORT"); env && *env) {
        // An explicit override is authoritative: a wrong path is an error,
        // not a silent fallback to some other binary.
        return fs::is_regular_file(env, ec) ? fs::path(env) : fs::path{};
    }
    const std::string exe =
#ifdef _WIN32
        "roe_native_viewport.exe";
#else
        "roe_native_viewport";
#endif
    std::vector<fs::path> candidates;
    if (!self_path.empty()) candidates.push_back(fs::path(self_path).parent_path() / exe);
    candidates.push_back(fs::current_path(ec) / "build" / exe);
    candidates.push_back(fs::current_path(ec) / exe);
    for (const auto& candidate : candidates) {
        if (fs::is_regular_file(candidate, ec)) return candidate;
    }
    if (const char* path_env = std::getenv("PATH")) {
        std::stringstream stream(path_env);
        std::string dir;
        while (std::getline(stream, dir,
#ifdef _WIN32
                             ';'
#else
                             ':'
#endif
                             )) {
            if (!dir.empty() && fs::is_regular_file(fs::path(dir) / exe, ec)) {
                return fs::path(dir) / exe;
            }
        }
    }
    return {};
}

int CommandRun(const std::vector<std::string>& args, const std::string& self_path,
               std::ostream& out, std::ostream& err) {
    if (args.size() < 2) return UsageError(err, "run needs a scene file");
    Options options;
    std::string error;
    if (!ParseOptions(args, 2, true, true, options, error)) return UsageError(err, error);

    // Validate first so a broken scene fails here, not inside the window.
    const auto loaded = LoadSceneDocumentFile(args[1]);
    if (!loaded.success) {
        err << "roe: invalid scene: " << loaded.error << "\n";
        return 1;
    }
    const fs::path viewport = LocateViewport(self_path);
    if (viewport.empty()) {
        err << "roe: roe_native_viewport executable not found.\n"
            << "Build it with the Vulkan renderer and GLFW enabled, e.g.:\n"
            << "  cmake -S . -B build -DROE_ENABLE_VULKAN=ON\n"
            << "  cmake --build build --target roe_native_viewport\n"
            << "then put it next to the roe executable, in ./build, on PATH,\n"
            << "or point ROE_NATIVE_VIEWPORT at it.\n";
        return 1;
    }
    std::string command = Quote(viewport.string()) + " --scene " + Quote(args[1]);
    if (!options.project.empty()) command += " --project " + Quote(options.project);
    if (options.has_frames) command += " --frames " + std::to_string(options.frames);
    out << "Launching native viewport: " << viewport.string() << "\n";
    out.flush();
    const int status = std::system(command.c_str());
    if (status == -1) {
        err << "roe: failed to launch " << viewport.string() << "\n";
        return 1;
    }
#ifdef _WIN32
    return status;
#else
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    err << "roe: native viewport ended abnormally\n";
    return 1;
#endif
}

bool SameBytes(const fs::path& a, const fs::path& b) {
    std::ifstream left(a, std::ios::binary), right(b, std::ios::binary);
    if (!left || !right) return false;
    std::ostringstream la, lb;
    la << left.rdbuf();
    lb << right.rdbuf();
    return la.str() == lb.str();
}

int CommandImport(const std::vector<std::string>& args, std::ostream& out,
                  std::ostream& err) {
    if (args.size() < 2) return UsageError(err, "import needs a model file");
    Options options;
    std::string error;
    if (!ParseOptions(args, 2, true, false, options, error)) return UsageError(err, error);
    if (options.project.empty()) return UsageError(err, "import needs --project <dir>");

    const fs::path model = args[1];
    const std::string ext = Lower(model.extension().string());
    if (ext != ".glb" && ext != ".gltf" && ext != ".fbx") {
        err << "roe: unsupported model format " << ext
            << " (supported: .glb, .gltf, .fbx)\n";
        return 1;
    }
    std::error_code ec;
    if (!fs::is_regular_file(model, ec)) {
        err << "roe: model file not found: " << model.string() << "\n";
        return 1;
    }
    const fs::path project = options.project;
    if (!fs::is_regular_file(project / "project.roe", ec) &&
        !fs::is_regular_file(project / "project.roe.json", ec)) {
        err << "roe: not a Real Omni project (no project.roe): "
            << project.string() << "\n";
        return 1;
    }
    const fs::path assets = project / "Assets";
    fs::create_directories(assets, ec);
    {
        // Assets/ itself must resolve inside the project; copying into
        // a symlinked Assets/ would write outside it.
        const fs::path canonical_project = fs::canonical(project, ec);
        const fs::path canonical_assets = fs::weakly_canonical(assets, ec);
        if (ec || !PathWithin(canonical_project, canonical_assets) ||
            canonical_assets == canonical_project) {
            err << "roe: project Assets folder resolves outside the project: "
                << assets.string() << "\n";
            return 1;
        }
    }
    fs::path dest = assets / model.filename();
    for (int suffix = 2;
         fs::exists(dest, ec) && (fs::is_symlink(dest, ec) || !SameBytes(model, dest));
         ++suffix) {
        dest = assets / (model.stem().string() + "-" + std::to_string(suffix) + ext);
    }
    const bool reused = fs::exists(dest, ec) && !fs::is_symlink(dest, ec);
    if (!reused && !fs::copy_file(model, dest, ec)) {
        err << "roe: cannot copy model into " << dest.string() << ": " << ec.message()
            << "\n";
        return 1;
    }
    const std::string reference = "Assets/" + dest.filename().string();

#ifdef ROE_CLI_HAS_ASSETS
    Scene scene("CliImportCheck");
    const auto result =
        InstantiateModelFromSource(scene, project.string(), reference, "Imported Model");
    if (!result.success) {
        if (!reused) fs::remove(dest, ec);
        err << "roe: model failed to import: " << result.error << "\n";
        return 1;
    }
    out << "Imported " << reference << " (" << scene.EntityCount()
        << " native entities: root, nodes, meshes)\n";
#else
    out << "Copied " << reference << "\n"
        << "note: this roe build has no Assimp importer, so the model was\n"
        << "copied but not validated. Build with Assimp available to validate\n"
        << "imports, or open the project in the GUI editor.\n";
#endif
    out << "Add it to a scene object with:\n"
        << "  \"source\": \"" << JsonEscape(reference) << "\"\n";
    return 0;
}


std::string ScriptStem(const fs::path& path) {
    std::string stem;
    for (char c : path.stem().string())
        if (std::isalnum(static_cast<unsigned char>(c))) stem += c;
    if (stem.empty()) stem = "Script";
    stem[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(stem[0])));
    return stem;
}

int CommandScript(const std::vector<std::string>& args, std::ostream& out,
                  std::ostream& err) {
    if (args.size() < 3)
        return UsageError(err, "script needs check|build and a .omni file");
    const std::string& action = args[1];
    if (action != "check" && action != "build")
        return UsageError(err, "script action must be check or build");
    const fs::path script_path = args[2];
    std::ifstream in(script_path);
    if (!in) {
        err << "roe: cannot read " << script_path.string() << "\n";
        return 1;
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    const auto result = omni::TranspileOmni(buffer.str(), script_path.string(),
                                            ScriptStem(script_path));
    if (!result.success) {
        err << script_path.string() << ":" << result.error_line << ": "
            << result.error << "\n";
        return 1;
    }
    for (const auto& import : result.imports) {
        if (!fs::exists(script_path.parent_path() / import)) {
            err << script_path.string() << ": imported script not found: "
                << import << "\n";
            return 1;
        }
    }
    if (action == "check") {
        out << "ok: " << script_path.string() << "\n";
        return 0;
    }
    fs::path output = script_path;
    output.replace_extension(".omni.cpp");
    for (std::size_t i = 3; i < args.size(); ++i) {
        if (args[i] == "-o" && i + 1 < args.size()) output = args[++i];
        else return UsageError(err, "unknown script build option: " + args[i]);
    }
    std::string error;
    if (!WriteFile(output, result.cpp, error)) {
        err << "roe: " << error << "\n";
        return 1;
    }
    out << "wrote " << output.string() << "\n";
    return 0;
}

int CommandBuild(const std::vector<std::string>& args, std::ostream& out,
                 std::ostream& err) {
    std::string target_name, project, out_dir = "build-targets", engine_dir;
    bool package = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--target" && i + 1 < args.size()) target_name = args[++i];
        else if (args[i] == "--project" && i + 1 < args.size()) project = args[++i];
        else if (args[i] == "--out" && i + 1 < args.size()) out_dir = args[++i];
        else if (args[i] == "--engine-dir" && i + 1 < args.size()) engine_dir = args[++i];
        else if (args[i] == "--package") package = true;
        else return UsageError(err, "unknown build option: " + args[i]);
    }
    if (target_name.empty() || project.empty())
        return UsageError(err, "build needs --target and --project");
    BuildTarget target;
    if (!ParseBuildTarget(target_name, target)) {
        err << "roe: unknown target: " << target_name << " (use";
        for (const auto& n : BuildTargetNames()) err << " " << n;
        err << ")\n";
        return 2;
    }
    std::string error, summary;
    if (!GenerateBuildTarget(target, project, out_dir, error, summary)) {
        err << "roe: " << error << "\n";
        return 1;
    }
    out << "generated " << summary << "\n";
    if (!package) return 0;
    // Packaging runs the generated build script. Linux is the finished
    // package today; other targets stay generated trees until their own
    // packaging lands, and say so instead of faking a finished app.
    if (target != BuildTarget::Linux) {
        err << "roe: --package is only finished for linux today; "
            << target_name << " is a generated tree only\n";
        return 1;
    }
    if (engine_dir.empty()) {
        if (const char* env = std::getenv("ROE_ENGINE_DIR"); env && *env)
            engine_dir = env;
    }
    if (engine_dir.empty())
        return UsageError(err, "--package needs --engine-dir <engine> (or ROE_ENGINE_DIR)");
    const fs::path script = fs::path(out_dir) / "linux" / "build.sh";
    const std::string command = "sh " + Quote(script.string()) + " " + Quote(engine_dir);
    out << "packaging linux: " << command << "\n";
    out.flush();
    const int status = std::system(command.c_str());
    if (status == -1) {
        err << "roe: failed to launch " << script.string() << "\n";
        return 1;
    }
#ifdef _WIN32
    return status;
#else
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    err << "roe: linux packaging ended abnormally\n";
    return 1;
#endif
}

} // namespace

const char* Version() noexcept { return ROE_CLI_VERSION; }

int RunCli(const std::vector<std::string>& args, std::ostream& out, std::ostream& err) {
    // args[0] is the program path when called from main; tests pass the
    // command as args[0] with an empty program slot convention below.
    if (args.empty()) return UsageError(err, "no command given");
    const std::string& command = args[0];
    if (command == "--help" || command == "-h" || command == "help") {
        out << kUsage;
        return 0;
    }
    if (command == "version" || command == "--version") {
        out << "roe " << Version() << " (Real Omni Engine)\n";
        return 0;
    }
    if (command == "new") return CommandNew(args, out, err);
    if (command == "check") return CommandCheck(args, out, err);
    if (command == "import") return CommandImport(args, out, err);
    if (command == "script") return CommandScript(args, out, err);
    if (command == "build") return CommandBuild(args, out, err);
    if (command == "run") {
        const char* self = std::getenv("ROE_CLI_SELF_PATH");
        return CommandRun(args, self ? self : "", out, err);
    }
    return UsageError(err, "unknown command: " + command);
}

} // namespace roe::cli
