#include "roe_play.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#if defined(__unix__) || defined(__APPLE__)
#include <dlfcn.h>
#include <sys/wait.h>
#include <unistd.h>
#define ROE_PLAY_POSIX 1
#endif

namespace roe {
namespace {
constexpr float kMoveSpeed = 6.0f;
constexpr float kMoveAccel = 40.0f;
constexpr float kJumpSpeed = 5.5f;
constexpr float kJumpCooldown = 0.35f;

std::string ExtraField(const SceneDocumentObject& object,
                       const std::string& key) {
    for (const auto& field : object.extra_fields) {
        if (field.key != key) continue;
        std::string value = field.json_value;
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            return value.substr(1, value.size() - 2);
        return value;
    }
    return "";
}

std::string StemFor(const std::string& owner, const std::string& script,
                    std::size_t index) {
    std::string stem = owner + "_" + script + "_" + std::to_string(index);
    for (char& c : stem) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_';
        if (!ok) c = '_';
    }
    return stem;
}

// A script reference must stay inside the project: relative, no drive,
// no ".." segment, .omni only, and the canonical file must remain under
// the canonical project root (symlink escape rejected).
bool ResolveScriptPath(const std::string& project_root,
                       const std::string& reference, std::string& out,
                       std::string& error) {
    namespace fs = std::filesystem;
    if (project_root.empty()) {
        error = "scene attaches script " + reference +
                " but Play was started without a project folder";
        return false;
    }
    const fs::path ref(reference);
    if (reference.empty() || ref.is_absolute() || ref.has_root_name() ||
        ref.extension() != ".omni") {
        error = "script reference must be a relative .omni path inside the "
                "project: " +
                reference;
        return false;
    }
    for (const auto& part : ref) {
        if (part == "..") {
            error = "script reference escapes the project: " + reference;
            return false;
        }
    }
    std::error_code ec;
    const fs::path root = fs::canonical(project_root, ec);
    if (ec) {
        error = "project folder not found: " + project_root;
        return false;
    }
    const fs::path file = fs::canonical(root / ref, ec);
    if (ec || !fs::is_regular_file(file)) {
        error = "script not found: " + reference;
        return false;
    }
    const std::string root_text = root.string();
    const std::string file_text = file.string();
    if (file_text.size() <= root_text.size() ||
        file_text.compare(0, root_text.size(), root_text) != 0 ||
        file_text[root_text.size()] != '/') {
        error = "script reference escapes the project: " + reference;
        return false;
    }
    out = file_text;
    return true;
}

std::string FindOmniInclude(const std::string& project_root) {
    namespace fs = std::filesystem;
    if (const char* env = std::getenv("ROE_OMNI_INCLUDE")) {
        if (fs::is_regular_file(fs::path(env) / "roe_omni.h")) return env;
    }
    // Walk up from the project and from the working directory looking
    // for an engine tree (dev builds and examples inside the repo).
    for (const std::string& start :
         {project_root, fs::current_path().string()}) {
        if (start.empty()) continue;
        fs::path dir = fs::absolute(start);
        for (int depth = 0; depth < 8; ++depth) {
            const fs::path candidate =
                dir / "engine" / "scripting" / "include";
            if (fs::is_regular_file(candidate / "roe_omni.h"))
                return candidate.string();
            if (!dir.has_parent_path() || dir.parent_path() == dir) break;
            dir = dir.parent_path();
        }
    }
    return "";
}

#ifdef ROE_PLAY_POSIX
// Runs the C++ compiler without a shell. Returns false and fills error
// with the compiler output (which carries #line-mapped .omni lines).
bool CompileScriptLibrary(const std::string& cpp_path,
                          const std::string& include_dir,
                          const std::string& library_path,
                          std::string& error) {
    const char* cxx_env = std::getenv("CXX");
    // CXX may carry arguments ("ccache g++" is common in CI); split on
    // whitespace instead of exec'ing the whole string as one program.
    std::vector<std::string> cxx_parts;
    {
        std::stringstream stream(cxx_env && *cxx_env ? cxx_env : "c++");
        std::string part;
        while (stream >> part) cxx_parts.push_back(part);
        if (cxx_parts.empty()) cxx_parts.push_back("c++");
    }
    const std::string& cxx = cxx_parts.front();
    const std::string log_path = library_path + ".log";
    const pid_t pid = fork();
    if (pid < 0) {
        error = "could not start the C++ compiler for Play scripts";
        return false;
    }
    if (pid == 0) {
        FILE* redirected = std::freopen(log_path.c_str(), "w", stderr); (void)redirected;
        redirected = std::freopen(log_path.c_str(), "a", stdout); (void)redirected;
        const std::string include_arg = "-I" + include_dir;
        std::vector<const char*> args;
        for (const std::string& part : cxx_parts) args.push_back(part.c_str());
        args.insert(args.end(), {"-std=c++20", "-O1", "-fPIC"});
#if defined(__APPLE__)
        args.insert(args.end(), {"-dynamiclib", "-undefined", "dynamic_lookup"});
#else
        args.push_back("-shared");
#endif
        args.insert(args.end(), {include_arg.c_str(), cpp_path.c_str(), "-o",
                                 library_path.c_str(), nullptr});
        execvp(cxx.c_str(), const_cast<char* const*>(args.data()));
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        std::ifstream log(log_path);
        std::stringstream buffer;
        buffer << log.rdbuf();
        error = "Play script compile failed (is a C++ compiler "
                "installed?):\n" +
                buffer.str();
        return false;
    }
    return true;
}
#endif

omni::KeyState KeysFor(const PlayInput& input, const PlayInput& previous) {
    omni::KeyState keys;
    const struct {
        const char* name;
        bool now;
        bool before;
    } rows[] = {{"W", input.forward, previous.forward},
                {"S", input.back, previous.back},
                {"A", input.left, previous.left},
                {"D", input.right, previous.right},
                {"Space", input.jump, previous.jump}};
    for (const auto& row : rows) {
        if (row.now) keys.down.insert(row.name);
        if (row.now && !row.before) keys.pressed.insert(row.name);
        if (!row.now && row.before) keys.released.insert(row.name);
    }
    return keys;
}
// Reference shape only (relative .omni, no escape). Static scripts do
// not need the file on disk; dynamic ones resolve it fully below.
bool ValidScriptReference(const std::string& reference, std::string& error) {
    namespace fs = std::filesystem;
    const fs::path ref(reference);
    if (reference.empty() || ref.is_absolute() || ref.has_root_name() ||
        ref.extension() != ".omni") {
        error = "script reference must be a relative .omni path inside the "
                "project: " +
                reference;
        return false;
    }
    for (const auto& part : ref) {
        if (part == "..") {
            error = "script reference escapes the project: " + reference;
            return false;
        }
    }
    return true;
}

std::map<std::string, PlayScriptRegisterFn>& StaticPlayScripts() {
    static std::map<std::string, PlayScriptRegisterFn> scripts;
    return scripts;
}
} // namespace

void RegisterStaticPlayScript(const std::string& reference,
                              PlayScriptRegisterFn register_fn) {
    if (register_fn) StaticPlayScripts()[reference] = register_fn;
}

bool PlaySession::Start(const SceneDocument& document,
                        std::uint64_t input_target_id, std::string& error) {
    return Start(document, input_target_id, "", error);
}

bool PlaySession::Start(const SceneDocument& document,
                        std::uint64_t input_target_id,
                        const std::string& project_root, std::string& error) {
    Stop();
    document_ = document;
    project_root_ = project_root;
    if (!BuildPhysicsWorldFromDocument(document_, world_, error)) {
        document_ = SceneDocument{};
        return false;
    }
    input_index_.reset();
    input_target_id_ = 0;
    const auto& bodies = world_.Bodies();
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        if (bodies[i].rigid.is_static) continue;
        if (input_target_id != 0 && bodies[i].object_id == input_target_id) {
            input_index_ = i;
            break;
        }
        if (!input_index_.has_value()) input_index_ = i;
    }
    if (input_index_.has_value())
        input_target_id_ = bodies[*input_index_].object_id;
    jump_cooldown_ = 0.0f;
    previous_input_ = PlayInput{};
    if (!LoadScripts(project_root, error)) {
        Stop();
        return false;
    }
    playing_ = true;
    return true;
}

bool PlaySession::LoadScripts(const std::string& project_root,
                              std::string& error) {
    struct Attachment {
        std::string owner;
        std::string reference;
    };
    std::vector<Attachment> attachments;
    for (const auto& object : document_.objects) {
        const std::string script = ExtraField(object, "script");
        if (!script.empty()) attachments.push_back({object.name, script});
    }
    has_scripts_ = !attachments.empty();
    if (!has_scripts_) return true;

    host_ = omni::Host{};
    SyncDocumentToHost();
    // Player facing: scripts push forward; the proof game faces +X.
    if (auto* player = host_.FindObject("Player")) {
        player->facing_x = 1;
        player->facing_z = 0;
    }
    audio_ = std::make_unique<AudioEngine>();
    sounds_.clear();
    sound_play_count_ = 0;
    host_.SetSoundPlayer([this](const std::string& reference,
                                std::string& sound_error) {
        const auto cached = sounds_.find(reference);
        SoundId id = cached == sounds_.end() ? 0 : cached->second;
        if (id == 0) {
            if (!audio_->LoadSound(project_root_, reference, id,
                                   sound_error))
                return false;
            sounds_[reference] = id;
        }
        // Voice limit full is not a script error; the sound is dropped.
        if (audio_->Play(id) != 0) ++sound_play_count_;
        return true;
    });

    // Dynamic compilation setup is lazy: an exported player whose
    // scripts are all registered statically (Web) never needs a
    // compiler, a temp folder, or the scripting header on disk.
    bool dynamic_ready = false;
    std::string include_dir;
    auto prepare_dynamic = [&]() -> bool {
#ifndef ROE_PLAY_POSIX
        (void)dynamic_ready;
        (void)include_dir;
        error = "Play scripts need dynamic C++ compilation, which this "
                "platform build does not support yet (Linux/macOS first); "
                "exported players register scripts statically instead";
        return false;
#else
        if (dynamic_ready) return true;
        include_dir = FindOmniInclude(project_root);
        if (include_dir.empty()) {
            error = "Play scripts need the engine scripting header "
                    "(set ROE_OMNI_INCLUDE to engine/scripting/include)";
            return false;
        }
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path temp = fs::temp_directory_path(ec);
        if (ec) temp = "/tmp";
        std::string pattern = (temp / "roe-play-scripts-XXXXXX").string();
        std::vector<char> pattern_buffer(pattern.begin(), pattern.end());
        pattern_buffer.push_back('\0');
        if (!mkdtemp(pattern_buffer.data())) {
            error = "could not create a temporary folder for Play scripts";
            return false;
        }
        script_temp_dir_ = pattern_buffer.data();
        dynamic_ready = true;
        return true;
#endif
    };

    for (std::size_t i = 0; i < attachments.size(); ++i) {
        const auto& attachment = attachments[i];
        if (!ValidScriptReference(attachment.reference, error))
            return false;
        const auto static_it =
            StaticPlayScripts().find(attachment.reference);
        if (static_it != StaticPlayScripts().end()) {
            try {
                static_it->second(&host_, attachment.owner.c_str());
            } catch (const omni::OmniError& e) {
                error = attachment.reference + " line " +
                        std::to_string(e.line) + ": " + e.what();
                return false;
            }
            continue;
        }
        if (!prepare_dynamic()) return false;
#ifdef ROE_PLAY_POSIX
        std::string script_path;
        if (!ResolveScriptPath(project_root, attachment.reference,
                               script_path, error))
            return false;
        std::ifstream in(script_path);
        std::stringstream buffer;
        buffer << in.rdbuf();
        const std::string stem =
            StemFor(attachment.owner, attachment.reference, i);
        const omni::TranspileResult result = omni::TranspileOmni(
            buffer.str(), attachment.reference, stem);
        if (!result.success) {
            error = attachment.reference + " line " +
                    std::to_string(result.error_line) + ": " + result.error;
            return false;
        }
        namespace fs = std::filesystem;
        const std::string cpp_path =
            (fs::path(script_temp_dir_) / (stem + ".cpp")).string();
        const std::string library_path =
            (fs::path(script_temp_dir_) /
#if defined(__APPLE__)
             (stem + ".dylib"))
#else
             (stem + ".so"))
#endif
                .string();
        {
            std::ofstream out(cpp_path);
            out << result.cpp;
            if (!out) {
                error = "could not write generated C++ for " +
                        attachment.reference;
                return false;
            }
        }
        if (!CompileScriptLibrary(cpp_path, include_dir, library_path,
                                  error))
            return false;
        void* library = dlopen(library_path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!library) {
            error = "could not load compiled Play script " +
                    attachment.reference + ": " + dlerror();
            return false;
        }
        script_libraries_.push_back(library);
        const std::string symbol = "RoeOmniRegister_" + stem;
        using RegisterFn = void (*)(void*, const char*);
        const auto* raw = dlsym(library, symbol.c_str());
        if (!raw) {
            error = "compiled Play script " + attachment.reference +
                    " has no register entry";
            return false;
        }
        RegisterFn register_fn = nullptr;
        static_assert(sizeof(register_fn) == sizeof(raw));
        std::memcpy(&register_fn, &raw, sizeof(raw));
        try {
            register_fn(&host_, attachment.owner.c_str());
        } catch (const omni::OmniError& e) {
            error = attachment.reference + " line " +
                    std::to_string(e.line) + ": " + e.what();
            return false;
        }
#endif
    }
    try {
        host_.Start();
    } catch (const omni::OmniError& e) {
        error = "script line " + std::to_string(e.line) + ": " + e.what();
        return false;
    }
    SyncHostToDocumentAndPhysics();
    return true;
}

void PlaySession::SyncDocumentToHost() {
    for (const auto& object : document_.objects) {
        if (!host_.FindObject(object.name))
            host_.AddObject(object.name, object.position.x,
                            object.position.y, object.position.z,
                            ExtraField(object, "group"));
        host_.SetPosition(object.name, object.position.x, object.position.y,
                          object.position.z);
        if (object.has_text && host_.TextOf(object.name).empty())
            host_.SetText(object.name, object.text.text);
    }
}

void PlaySession::SyncHostToDocumentAndPhysics() {
    for (auto& object : document_.objects) {
        const omni::HostObject* host_object = host_.FindObject(object.name);
        if (!host_object) continue;
        object.position = {static_cast<float>(host_object->x),
                           static_cast<float>(host_object->y),
                           static_cast<float>(host_object->z)};
        if (object.has_text) object.text.text = host_object->text;
    }
    for (std::size_t i = 0; i < world_.Bodies().size(); ++i) {
        const PhysicsBody& body = world_.Bodies()[i];
        if (body.document_index >= document_.objects.size()) continue;
        const Vec3 wanted =
            document_.objects[body.document_index].position;
        if (std::fabs(wanted.x - body.position.x) > 1e-6f ||
            std::fabs(wanted.y - body.position.y) > 1e-6f ||
            std::fabs(wanted.z - body.position.z) > 1e-6f)
            world_.Teleport(i, wanted);
    }
}

bool PlaySession::Step(float dt, const PlayInput& input) noexcept {
    if (!playing_) return false;
    if (paused_) return true;  // frozen: no physics, scripts or time
    if (jump_cooldown_ > 0.0f) jump_cooldown_ -= dt;
    if (input_index_.has_value() && dt > 0.0f && std::isfinite(dt)) {
        const PhysicsBody& body = world_.Bodies()[*input_index_];
        Vec3 wish{};
        // 2D target: A/D + Space only; W/S must not move it in depth.
        if (!body.plane2d && input.forward) wish.z -= 1.0f;
        if (!body.plane2d && input.back) wish.z += 1.0f;
        if (input.left) wish.x -= 1.0f;
        if (input.right) wish.x += 1.0f;
        const float length = std::sqrt(wish.x * wish.x + wish.z * wish.z);
        if (length > 0.0f) {
            wish.x = wish.x / length * kMoveSpeed;
            wish.z = wish.z / length * kMoveSpeed;
            const float max_delta = kMoveAccel * dt;
            const float dvx = std::clamp(wish.x - body.rigid.velocity.x,
                                         -max_delta, max_delta);
            const float dvz = std::clamp(wish.z - body.rigid.velocity.z,
                                         -max_delta, max_delta);
            world_.ApplyImpulse(*input_index_,
                                {dvx * body.rigid.mass, 0.0f,
                                 dvz * body.rigid.mass});
        }
        if (input.jump && jump_cooldown_ <= 0.0f &&
            std::fabs(body.rigid.velocity.y) < 0.5f) {
            world_.ApplyImpulse(
                *input_index_,
                {0.0f, (kJumpSpeed - body.rigid.velocity.y) * body.rigid.mass,
                 0.0f});
            jump_cooldown_ = kJumpCooldown;
        }
    }
    if (!world_.Step(dt)) return false;
    SyncPhysicsWorldToDocument(world_, document_);
    if (has_scripts_ && !scripts_failed_) {
        try {
            SyncDocumentToHost();
            host_.Update(dt, KeysFor(input, previous_input_));
            SyncHostToDocumentAndPhysics();
        } catch (const omni::OmniError& e) {
            scripts_failed_ = true;
            script_error_ = "script line " + std::to_string(e.line) + ": " +
                            e.what();
            host_.Log(script_error_);
        } catch (const std::exception& e) {
            scripts_failed_ = true;
            script_error_ = e.what();
            host_.Log(script_error_);
        }
    }
    previous_input_ = input;
    return true;
}

void PlaySession::ReleaseScripts() noexcept {
    if (audio_) audio_->StopAll();
    audio_.reset();
    sounds_.clear();
    host_ = omni::Host{};
#ifdef ROE_PLAY_POSIX
    for (void* library : script_libraries_) dlclose(library);
#endif
    script_libraries_.clear();
    if (!script_temp_dir_.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(script_temp_dir_, ec);
        script_temp_dir_.clear();
    }
    has_scripts_ = false;
    scripts_failed_ = false;
    script_error_.clear();
}

void PlaySession::Stop() noexcept {
    playing_ = false;
    paused_ = false;
    ReleaseScripts();
    world_.Clear();
    document_ = SceneDocument{};
    project_root_.clear();
    input_index_.reset();
    input_target_id_ = 0;
    jump_cooldown_ = 0.0f;
    previous_input_ = PlayInput{};
}

std::vector<PlayBodyPosition> PlaySession::Positions() const {
    std::vector<PlayBodyPosition> out;
    for (const PhysicsBody& body : world_.Bodies()) {
        if (body.document_index >= document_.objects.size()) continue;
        out.push_back({body.object_id,
                       document_.objects[body.document_index].position});
    }
    return out;
}

std::vector<std::string> PlaySession::DrainScriptLogs() {
    return host_.DrainLogs();
}

std::string PlaySession::ScriptTextOf(const std::string& name) const {
    return host_.TextOf(name);
}

std::size_t PlaySession::ActiveSoundVoices() const {
    return audio_ ? audio_->ActiveVoiceCount() : 0;
}

} // namespace roe
