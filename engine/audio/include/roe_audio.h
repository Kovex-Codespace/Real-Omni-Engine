#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace roe {

// Audio foundation (v0.7): 16-bit PCM WAV playback, no external libraries.
// Only portable references inside the project Assets/ folder are accepted.
// WAV clips are decoded into normalized float samples (-1..1); the mixer
// renders stereo float frames at kAudioOutputSampleRate. When no audio
// device is available the engine keeps running in silent mode: playback
// state, mixing and stop still work, only no sound leaves the process.

inline constexpr std::size_t kMaxWavFileBytes = 32u * 1024u * 1024u;
inline constexpr std::uint32_t kMaxWavFrames = 4000000u;
inline constexpr std::uint32_t kMinWavSampleRate = 4000u;
inline constexpr std::uint32_t kMaxWavSampleRate = 192000u;
inline constexpr std::uint32_t kMaxWavChannels = 2u;
inline constexpr std::uint32_t kAudioOutputSampleRate = 48000u;
inline constexpr std::uint32_t kAudioOutputChannels = 2u;
inline constexpr std::size_t kMaxAudioVoices = 64u;
inline constexpr float kMaxVoiceVolume = 4.0f;

// Writes interleaved frames through a device writer that may accept only
// part of the buffer per call (ALSA snd_pcm_writei behaves this way).
// Positive returns advance the offset and the remainder is written by
// further calls; recover is called only for negative error returns, and
// a bounded number of consecutive recoveries is attempted before giving
// up. Returns false when the device is lost or the writer misbehaves.
using AudioFrameWriter = long (*)(void* context, const std::int16_t* data,
                                  std::size_t frames);
using AudioRecover = int (*)(void* context, int error);
bool WriteAllAudioFrames(void* context, const std::int16_t* data,
                         std::size_t frames, std::size_t channels,
                         AudioFrameWriter write, AudioRecover recover);

struct WavClip {
    std::uint32_t sample_rate = 0;
    std::uint32_t channels = 0;
    // Interleaved samples normalized to [-1, 1].
    std::vector<float> samples;

    std::size_t FrameCount() const noexcept {
        return channels == 0 ? 0 : samples.size() / channels;
    }
    double DurationSeconds() const noexcept {
        return sample_rate == 0 ? 0.0
                                : static_cast<double>(FrameCount()) / sample_rate;
    }
    bool IsValid() const noexcept {
        return sample_rate >= kMinWavSampleRate &&
               sample_rate <= kMaxWavSampleRate && channels >= 1 &&
               channels <= kMaxWavChannels && !samples.empty() &&
               samples.size() % channels == 0;
    }
};

// Decodes a RIFF/WAVE buffer. Only uncompressed 16-bit PCM with 1 or 2
// channels is accepted. Oversized, truncated, malformed, compressed or
// non-16-bit files are rejected with a clear error message.
bool DecodeWavBytes(const std::uint8_t* data, std::size_t size, WavClip& out,
                    std::string& error);
bool LoadWavFile(const std::string& path, WavClip& out, std::string& error);

enum class AudioRefStatus {
    Valid,
    Empty,
    OutsideProject,
    UnsupportedFormat,
    MissingFile,
    InvalidProjectRoot,
};

struct AudioRefCheck {
    AudioRefStatus status = AudioRefStatus::Empty;
    std::string resolved_path;
    std::string error;

    bool Ok() const noexcept { return status == AudioRefStatus::Valid; }
};

bool IsSupportedAudioExtension(const std::string& path) noexcept;
bool IsPortableAudioReference(const std::string& reference, std::string& error_out);
// Resolves a portable reference against <project_root>/Assets/. Accepts
// "Assets/<name>.wav" and bare "<name>.wav" (resolved under Assets/).
// Rejects absolute paths, drive prefixes, ".." traversal, symlinks that
// escape Assets/, non-.wav formats and missing files.
AudioRefCheck ResolveAudioAssetPath(const std::string& project_root,
                                    const std::string& reference);

using SoundId = std::uint32_t;
using VoiceId = std::uint32_t;

class AudioEngine {
public:
    // When start_output is false no audio device is opened and no output
    // thread runs; Mix() can then be called directly (offline mixing/tests).
    // The default opens a device when one is available and falls back to
    // silent output otherwise.
    explicit AudioEngine(bool start_output = true);
    ~AudioEngine();
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    // Loads a .wav referenced from the project Assets/ folder.
    bool LoadSound(const std::string& project_root, const std::string& reference,
                   SoundId& out_id, std::string& error);
    // Starts a new voice for an already loaded sound. Returns 0 when the
    // sound is unknown, the volume is invalid, or the voice limit is full.
    VoiceId Play(SoundId sound, float volume = 1.0f);
    bool Stop(VoiceId voice);
    void StopAll();
    bool SetMasterVolume(float volume);
    float MasterVolume() const;
    std::size_t ActiveVoiceCount() const;
    std::size_t SoundCount() const;

    // Renders stereo interleaved float frames (master volume, all active
    // voices mixed and clamped to [-1, 1]) and advances playback. Voice
    // state that finishes during this call is retired.
    void Mix(float* interleaved_stereo, std::size_t frames);

    bool HasAudioDevice() const;
    bool IsSilent() const;
    std::string BackendName() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace roe
