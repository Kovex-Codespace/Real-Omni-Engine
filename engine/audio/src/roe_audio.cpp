#include "roe_audio.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <system_error>
#include <thread>

#if defined(__linux__)
#include <dlfcn.h>
#endif

namespace roe {
namespace {

namespace fs = std::filesystem;

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::uint16_t ReadU16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

std::uint32_t ReadU32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::vector<std::string> SplitComponents(const std::string& path) {
    std::vector<std::string> parts;
    std::string current;
    for (char c : path) {
        if (c == '/' || c == '\\') {
            if (!current.empty()) {
                parts.push_back(current);
                current.clear();
            }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty()) parts.push_back(current);
    return parts;
}

bool HasDrivePrefix(const std::string& path) noexcept {
    return path.size() >= 2 && path[1] == ':' &&
           std::isalpha(static_cast<unsigned char>(path[0])) != 0;
}

bool IsPathWithin(const fs::path& base, const fs::path& target) {
    auto b = base.begin();
    auto t = target.begin();
    for (; b != base.end(); ++b, ++t) {
        if (t == target.end() || *b != *t) return false;
    }
    return true;
}

#if defined(__linux__)
// Minimal dynamic binding to ALSA so no development package is required at
// build time. When libasound or a playback device is missing, the engine
// stays silent instead of failing.
struct AlsaApi {
    void* library = nullptr;
    int (*pcm_open)(void**, const char*, int, int) = nullptr;
    int (*pcm_set_params)(void*, int, int, unsigned int, unsigned int,
                          int, unsigned int) = nullptr;
    long (*pcm_writei)(void*, const void*, unsigned long) = nullptr;
    int (*pcm_recover)(void*, int, int) = nullptr;
    int (*pcm_close)(void*) = nullptr;

    bool Load() {
        if (library) return true;
        library = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
        if (!library) library = dlopen("libasound.so", RTLD_NOW | RTLD_LOCAL);
        if (!library) return false;
        pcm_open = reinterpret_cast<int (*)(void**, const char*, int, int)>(
            dlsym(library, "snd_pcm_open"));
        pcm_set_params = reinterpret_cast<int (*)(
            void*, int, int, unsigned int, unsigned int, int, unsigned int)>(
            dlsym(library, "snd_pcm_set_params"));
        pcm_writei = reinterpret_cast<long (*)(void*, const void*, unsigned long)>(
            dlsym(library, "snd_pcm_writei"));
        pcm_recover = reinterpret_cast<int (*)(void*, int, int)>(
            dlsym(library, "snd_pcm_recover"));
        pcm_close = reinterpret_cast<int (*)(void*)>(dlsym(library, "snd_pcm_close"));
        if (!pcm_open || !pcm_set_params || !pcm_writei || !pcm_recover ||
            !pcm_close) {
            dlclose(library);
            library = nullptr;
            pcm_open = nullptr;
            pcm_set_params = nullptr;
            pcm_writei = nullptr;
            pcm_recover = nullptr;
            pcm_close = nullptr;
            return false;
        }
        return true;
    }
};
#endif

} // namespace

bool WriteAllAudioFrames(void* context, const std::int16_t* data,
                         std::size_t frames, std::size_t channels,
                         AudioFrameWriter write, AudioRecover recover) {
    if (!data || channels == 0 || !write) return false;
    std::size_t offset = 0;
    int consecutive_recoveries = 0;
    while (offset < frames) {
        const long written =
            write(context, data + offset * channels, frames - offset);
        if (written > 0) {
            if (static_cast<std::size_t>(written) > frames - offset) {
                return false; // writer claims more than it was given
            }
            offset += static_cast<std::size_t>(written);
            consecutive_recoveries = 0;
            continue;
        }
        if (written == 0) return false; // no progress and no error: do not spin
        // Negative return is an error (XRUN/disconnect): recover is only
        // meaningful here, never for a positive partial write.
        if (!recover || ++consecutive_recoveries > 3 ||
            recover(context, static_cast<int>(written)) != 0) {
            return false;
        }
    }
    return true;
}

bool DecodeWavBytes(const std::uint8_t* data, std::size_t size, WavClip& out,
                    std::string& error) {
    out = WavClip{};
    error.clear();
    if (!data || size < 12) {
        error = "WAV file is too small to contain a RIFF header";
        return false;
    }
    if (size > kMaxWavFileBytes) {
        error = "WAV file is too large: " + std::to_string(size) +
                " bytes (limit " + std::to_string(kMaxWavFileBytes) + " bytes)";
        return false;
    }
    if (std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WAVE", 4) != 0) {
        error = "not a RIFF/WAVE file";
        return false;
    }

    const std::uint8_t* fmt = nullptr;
    std::size_t fmt_size = 0;
    const std::uint8_t* pcm = nullptr;
    std::size_t pcm_size = 0;
    bool have_fmt = false;
    bool have_data = false;

    std::size_t offset = 12;
    while (offset + 8 <= size) {
        const std::uint8_t* chunk = data + offset;
        const std::uint32_t chunk_size = ReadU32(chunk + 4);
        const std::size_t payload = offset + 8;
        if (chunk_size > size - payload) {
            error = "WAV file is truncated or has a corrupt chunk size";
            return false;
        }
        if (std::memcmp(chunk, "fmt ", 4) == 0 && !have_fmt) {
            fmt = data + payload;
            fmt_size = chunk_size;
            have_fmt = true;
        } else if (std::memcmp(chunk, "data", 4) == 0 && !have_data) {
            pcm = data + payload;
            pcm_size = chunk_size;
            have_data = true;
        }
        const std::size_t advance = 8 + static_cast<std::size_t>(chunk_size) +
                                    (chunk_size & 1u);
        if (advance > size - offset) break;
        offset += advance;
    }

    if (!have_fmt || fmt_size < 16) {
        error = "WAV file has no valid fmt chunk";
        return false;
    }
    if (!have_data) {
        error = "WAV file has no data chunk";
        return false;
    }
    const std::uint16_t format = ReadU16(fmt);
    const std::uint16_t channels = ReadU16(fmt + 2);
    const std::uint32_t sample_rate = ReadU32(fmt + 4);
    const std::uint16_t block_align = ReadU16(fmt + 12);
    const std::uint16_t bits = ReadU16(fmt + 14);
    if (format != 1) {
        error = "unsupported WAV encoding: only uncompressed 16-bit PCM is supported";
        return false;
    }
    if (channels < 1 || channels > kMaxWavChannels) {
        error = "unsupported WAV channel count: only mono and stereo are supported";
        return false;
    }
    if (bits != 16) {
        error = "unsupported WAV bit depth: only 16-bit PCM is supported";
        return false;
    }
    if (sample_rate < kMinWavSampleRate || sample_rate > kMaxWavSampleRate) {
        error = "unsupported WAV sample rate: " + std::to_string(sample_rate) +
                " Hz (supported " + std::to_string(kMinWavSampleRate) + "-" +
                std::to_string(kMaxWavSampleRate) + ")";
        return false;
    }
    const std::uint32_t expected_align = static_cast<std::uint32_t>(channels) * 2u;
    if (block_align != expected_align) {
        error = "WAV file has an invalid block alignment";
        return false;
    }
    if (pcm_size % expected_align != 0) {
        error = "WAV data chunk is not a whole number of 16-bit frames";
        return false;
    }
    const std::uint64_t frames = pcm_size / expected_align;
    if (frames == 0) {
        error = "WAV file contains no audio frames";
        return false;
    }
    if (frames > kMaxWavFrames) {
        error = "WAV file is too large: " + std::to_string(frames) +
                " frames (limit " + std::to_string(kMaxWavFrames) + " frames)";
        return false;
    }

    WavClip clip;
    clip.sample_rate = sample_rate;
    clip.channels = channels;
    clip.samples.resize(static_cast<std::size_t>(frames) * channels);
    for (std::size_t i = 0; i < clip.samples.size(); ++i) {
        const std::int16_t sample = static_cast<std::int16_t>(ReadU16(pcm + i * 2));
        clip.samples[i] = static_cast<float>(sample) / 32768.0f;
    }
    out = std::move(clip);
    return true;
}

bool LoadWavFile(const std::string& path, WavClip& out, std::string& error) {
    out = WavClip{};
    error.clear();
    if (path.empty()) {
        error = "no WAV path was provided";
        return false;
    }
    std::error_code ec;
    const fs::path file(path);
    if (!fs::is_regular_file(file, ec) || ec) {
        error = "missing WAV file: " + path;
        return false;
    }
    const std::uintmax_t file_size = fs::file_size(file, ec);
    if (ec) {
        error = "cannot read WAV file size: " + path;
        return false;
    }
    if (file_size > kMaxWavFileBytes) {
        error = "WAV file is too large: " + std::to_string(file_size) +
                " bytes (limit " + std::to_string(kMaxWavFileBytes) + " bytes)";
        return false;
    }
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        error = "cannot open WAV file: " + path;
        return false;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(file_size));
    if (!bytes.empty()) {
        input.read(reinterpret_cast<char*>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()));
        if (!input) {
            error = "cannot read WAV file: " + path;
            return false;
        }
    }
    return DecodeWavBytes(bytes.data(), bytes.size(), out, error);
}

bool IsSupportedAudioExtension(const std::string& path) noexcept {
    const auto dot = path.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= path.size()) return false;
    return Lower(path.substr(dot + 1)) == "wav";
}

bool IsPortableAudioReference(const std::string& reference, std::string& error_out) {
    if (reference.empty()) {
        error_out = "audio reference is empty";
        return false;
    }
    for (unsigned char c : reference) {
        if (c == '\0' || c < 0x20) {
            error_out =
                "audio reference contains invalid control characters: " + reference;
            return false;
        }
    }
    if (reference.front() == '/' || reference.front() == '\\' ||
        HasDrivePrefix(reference)) {
        error_out =
            "audio reference points outside the project (absolute path): " + reference;
        return false;
    }
    const auto parts = SplitComponents(reference);
    if (parts.empty()) {
        error_out = "audio reference is empty";
        return false;
    }
    for (const auto& part : parts) {
        if (part == "..") {
            error_out =
                "audio reference points outside the project (parent traversal): " +
                reference;
            return false;
        }
    }
    error_out.clear();
    return true;
}

AudioRefCheck ResolveAudioAssetPath(const std::string& project_root,
                                    const std::string& reference) {
    AudioRefCheck result;
    if (reference.empty()) {
        result.status = AudioRefStatus::Empty;
        result.error = "audio reference is empty";
        return result;
    }
    if (!IsPortableAudioReference(reference, result.error)) {
        result.status = AudioRefStatus::OutsideProject;
        return result;
    }
    if (!IsSupportedAudioExtension(reference)) {
        result.status = AudioRefStatus::UnsupportedFormat;
        result.error = "unsupported audio format (supported: .wav): " + reference;
        return result;
    }
    if (project_root.empty()) {
        result.status = AudioRefStatus::InvalidProjectRoot;
        result.error = "project directory is not specified for audio: " + reference;
        return result;
    }

    std::error_code ec;
    const fs::path root_path(project_root);
    if (!fs::is_directory(root_path, ec) || ec) {
        result.status = AudioRefStatus::InvalidProjectRoot;
        result.error = "project directory does not exist: " + project_root;
        return result;
    }
    const fs::path canonical_root = fs::canonical(root_path, ec);
    if (ec) {
        result.status = AudioRefStatus::InvalidProjectRoot;
        result.error = "cannot resolve project directory: " + project_root;
        return result;
    }
    const fs::path assets_dir = canonical_root / "Assets";
    const auto parts = SplitComponents(reference);
    fs::path candidate = canonical_root;
    if (parts.size() >= 2 && parts[0] == "Assets") {
        for (const auto& part : parts) candidate /= part;
    } else {
        candidate /= "Assets";
        for (const auto& part : parts) candidate /= part;
    }

    const fs::path canonical_assets = fs::weakly_canonical(assets_dir, ec);
    if (ec) {
        result.status = AudioRefStatus::InvalidProjectRoot;
        result.error = "cannot resolve project Assets directory: " + assets_dir.string();
        return result;
    }
    if (!IsPathWithin(canonical_root, canonical_assets) ||
        canonical_assets == canonical_root) {
        result.status = AudioRefStatus::OutsideProject;
        result.error = "project Assets/ directory resolves outside the project: " +
                       reference;
        return result;
    }
    const fs::path canonical_candidate = fs::weakly_canonical(candidate, ec);
    if (ec) {
        result.status = AudioRefStatus::OutsideProject;
        result.error =
            "audio reference cannot be resolved safely inside project: " + reference;
        return result;
    }
    if (!IsPathWithin(canonical_assets, canonical_candidate) ||
        canonical_candidate == canonical_assets) {
        result.status = AudioRefStatus::OutsideProject;
        result.error =
            "audio reference resolves outside project Assets/ directory: " + reference;
        return result;
    }
    if (!fs::is_regular_file(canonical_candidate, ec) || ec) {
        result.status = AudioRefStatus::MissingFile;
        result.error = "missing audio file: " + reference + " (looked for " +
                       candidate.string() + ")";
        return result;
    }
    result.status = AudioRefStatus::Valid;
    result.resolved_path = canonical_candidate.string();
    result.error.clear();
    return result;
}

struct AudioEngine::Impl {
    struct Sound {
        SoundId id = 0;
        WavClip clip;
    };
    struct MixVoice {
        VoiceId id = 0;
        SoundId sound = 0;
        float volume = 1.0f;
        double cursor = 0.0;
        bool active = true;
    };

    mutable std::mutex mutex;
    std::vector<Sound> sounds;
    std::vector<MixVoice> voices;
    SoundId next_sound = 1;
    VoiceId next_voice = 1;
    float master_volume = 1.0f;

    bool has_device = false;
    std::string backend = "silent";
    std::atomic<bool> running{false};
    std::thread thread;

#if defined(__linux__)
    AlsaApi alsa;
    void* pcm = nullptr;
#endif

    Impl(bool start_output) {
        if (!start_output) return;
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        // Single-threaded Web build: no output thread can start, so
        // playback stays silent instead of throwing. Sounds still
        // load and voices still count, matching the no-device path.
        backend = "silent (web, no audio thread)";
        return;
#else
        running = true;
        OpenDevice();
        thread = std::thread([this] { OutputLoop(); });
#endif
    }

    ~Impl() {
        running = false;
        if (thread.joinable()) thread.join();
#if defined(__linux__)
        if (pcm && alsa.pcm_close) alsa.pcm_close(pcm);
        pcm = nullptr;
#endif
    }

    void OpenDevice() {
#if defined(__linux__)
        if (!alsa.Load()) {
            backend = "silent (no audio library)";
            has_device = false;
            return;
        }
        void* handle = nullptr;
        // SND_PCM_STREAM_PLAYBACK = 0
        if (alsa.pcm_open(&handle, "default", 0, 0) != 0 || !handle) {
            backend = "silent (no audio device)";
            has_device = false;
            pcm = nullptr;
            return;
        }
        // SND_PCM_FORMAT_S16_LE = 2, SND_PCM_ACCESS_RW_INTERLEAVED = 3
        const int err = alsa.pcm_set_params(handle, 2, 3, kAudioOutputSampleRate,
                                            kAudioOutputChannels, 1, 100000);
        if (err != 0) {
            alsa.pcm_close(handle);
            backend = "silent (device rejected format)";
            has_device = false;
            pcm = nullptr;
            return;
        }
        pcm = handle;
        has_device = true;
        backend = "alsa";
#else
        backend = "silent (no audio backend on this platform)";
        has_device = false;
#endif
    }

    void OutputLoop() {
        constexpr std::size_t kFrames = 512;
        std::vector<float> mix(kFrames * kAudioOutputChannels, 0.0f);
        std::vector<std::int16_t> pcm16(kFrames * kAudioOutputChannels, 0);
        while (running.load()) {
            std::fill(mix.begin(), mix.end(), 0.0f);
            Mix(mix.data(), kFrames);
            bool wrote = false;
#if defined(__linux__)
            if (pcm && alsa.pcm_writei) {
                for (std::size_t i = 0; i < mix.size(); ++i) {
                    const float clamped = std::clamp(mix[i], -1.0f, 1.0f);
                    const float scaled = clamped * 32767.0f;
                    pcm16[i] = static_cast<std::int16_t>(
                        scaled >= 32767.0f ? 32767 : (scaled <= -32768.0f ? -32768
                                                                          : scaled));
                }
                // snd_pcm_writei may accept only part of the buffer:
                // keep writing the remainder, and recover only on
                // negative errors. If recovery fails, drop to silent
                // output instead of crashing or spinning.
                struct WriteContext {
                    void* pcm;
                    const AlsaApi* alsa;
                } write_context{pcm, &alsa};
                wrote = WriteAllAudioFrames(
                    &write_context, pcm16.data(), kFrames,
                    kAudioOutputChannels,
                    [](void* context, const std::int16_t* data,
                       std::size_t frames) -> long {
                        auto* ctx = static_cast<WriteContext*>(context);
                        return ctx->alsa->pcm_writei(
                            ctx->pcm, data,
                            static_cast<unsigned long>(frames));
                    },
                    [](void* context, int error) -> int {
                        auto* ctx = static_cast<WriteContext*>(context);
                        return ctx->alsa->pcm_recover(ctx->pcm, error, 1);
                    });
                if (!wrote) {
                    alsa.pcm_close(pcm);
                    pcm = nullptr;
                    std::lock_guard<std::mutex> lock(mutex);
                    has_device = false;
                    backend = "silent (audio device lost)";
                }
            }
#endif
            if (!wrote) {
                std::this_thread::sleep_for(std::chrono::microseconds(
                    kFrames * 1000000 / kAudioOutputSampleRate));
            }
        }
    }

    const Sound* FindSound(SoundId id) const {
        for (const auto& sound : sounds) {
            if (sound.id == id) return &sound;
        }
        return nullptr;
    }

    void Mix(float* out, std::size_t frames) {
        if (!out) return;
        std::fill(out, out + frames * kAudioOutputChannels, 0.0f);
        std::lock_guard<std::mutex> lock(mutex);
        const double output_rate = static_cast<double>(kAudioOutputSampleRate);
        for (auto& voice : voices) {
            if (!voice.active) continue;
            const Sound* sound = FindSound(voice.sound);
            if (!sound || !sound->clip.IsValid()) {
                voice.active = false;
                continue;
            }
            const WavClip& clip = sound->clip;
            const std::size_t clip_frames = clip.FrameCount();
            const double step = static_cast<double>(clip.sample_rate) / output_rate;
            for (std::size_t f = 0; f < frames; ++f) {
                if (voice.cursor >= static_cast<double>(clip_frames)) break;
                const std::size_t i0 = static_cast<std::size_t>(voice.cursor);
                const std::size_t i1 = std::min(i0 + 1, clip_frames - 1);
                const float frac = static_cast<float>(voice.cursor -
                                                      static_cast<double>(i0));
                float left = 0.0f;
                float right = 0.0f;
                if (clip.channels == 1) {
                    const float a = clip.samples[i0];
                    const float b = clip.samples[i1];
                    left = right = a + (b - a) * frac;
                } else {
                    const float al = clip.samples[i0 * 2];
                    const float bl = clip.samples[i1 * 2];
                    const float ar = clip.samples[i0 * 2 + 1];
                    const float br = clip.samples[i1 * 2 + 1];
                    left = al + (bl - al) * frac;
                    right = ar + (br - ar) * frac;
                }
                const float gain = voice.volume * master_volume;
                const std::size_t out_base = f * kAudioOutputChannels;
                out[out_base] += left * gain;
                out[out_base + 1] += right * gain;
                voice.cursor += step;
            }
            if (voice.cursor >= static_cast<double>(clip_frames)) {
                voice.active = false;
            }
        }
        for (std::size_t i = 0; i < frames * kAudioOutputChannels; ++i) {
            out[i] = std::clamp(out[i], -1.0f, 1.0f);
        }
        voices.erase(std::remove_if(voices.begin(), voices.end(),
                                    [](const MixVoice& v) { return !v.active; }),
                     voices.end());
    }
};

AudioEngine::AudioEngine(bool start_output)
    : impl_(std::make_unique<Impl>(start_output)) {}

AudioEngine::~AudioEngine() = default;

bool AudioEngine::LoadSound(const std::string& project_root,
                            const std::string& reference, SoundId& out_id,
                            std::string& error) {
    out_id = 0;
    error.clear();
    const AudioRefCheck ref = ResolveAudioAssetPath(project_root, reference);
    if (!ref.Ok()) {
        error = ref.error;
        return false;
    }
    WavClip clip;
    if (!LoadWavFile(ref.resolved_path, clip, error)) return false;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    Impl::Sound sound;
    sound.id = impl_->next_sound++;
    if (impl_->next_sound == 0) impl_->next_sound = 1;
    sound.clip = std::move(clip);
    out_id = sound.id;
    impl_->sounds.push_back(std::move(sound));
    return true;
}

VoiceId AudioEngine::Play(SoundId sound_id, float volume) {
    if (!std::isfinite(volume) || volume < 0.0f || volume > kMaxVoiceVolume) return 0;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const Impl::Sound* sound = impl_->FindSound(sound_id);
    if (!sound) return 0;
    if (impl_->voices.size() >= kMaxAudioVoices) return 0;
    Impl::MixVoice voice;
    voice.id = impl_->next_voice++;
    if (impl_->next_voice == 0) impl_->next_voice = 1;
    voice.sound = sound_id;
    voice.volume = volume;
    voice.active = true;
    const VoiceId id = voice.id;
    impl_->voices.push_back(voice);
    return id;
}

bool AudioEngine::Stop(VoiceId voice_id) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    for (auto& voice : impl_->voices) {
        if (voice.id == voice_id && voice.active) {
            voice.active = false;
            impl_->voices.erase(
                std::remove_if(impl_->voices.begin(), impl_->voices.end(),
                               [](const Impl::MixVoice& v) { return !v.active; }),
                impl_->voices.end());
            return true;
        }
    }
    return false;
}

void AudioEngine::StopAll() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->voices.clear();
}

bool AudioEngine::SetMasterVolume(float volume) {
    if (!std::isfinite(volume) || volume < 0.0f || volume > 1.0f) return false;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->master_volume = volume;
    return true;
}

float AudioEngine::MasterVolume() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->master_volume;
}

std::size_t AudioEngine::ActiveVoiceCount() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->voices.size();
}

std::size_t AudioEngine::SoundCount() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->sounds.size();
}

void AudioEngine::Mix(float* interleaved_stereo, std::size_t frames) {
    impl_->Mix(interleaved_stereo, frames);
}

bool AudioEngine::HasAudioDevice() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->has_device;
}

bool AudioEngine::IsSilent() const { return !HasAudioDevice(); }

std::string AudioEngine::BackendName() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->backend;
}

} // namespace roe
