#include "roe_audio.h"
#include "roe_audio_c_api.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::abort();
    }
}

bool near(float lhs, float rhs, float epsilon = 0.002f) {
    return std::fabs(lhs - rhs) <= epsilon;
}

void put_u16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xff));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xff));
}

void put_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xff));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xff));
    out.push_back(static_cast<std::uint8_t>((value >> 16) & 0xff));
    out.push_back(static_cast<std::uint8_t>((value >> 24) & 0xff));
}

void put_tag(std::vector<std::uint8_t>& out, const char* tag) {
    out.insert(out.end(), tag, tag + 4);
}

// Builds a canonical 16-bit PCM WAV buffer.
std::vector<std::uint8_t> make_wav(std::uint32_t sample_rate, std::uint16_t channels,
                                   const std::vector<std::int16_t>& samples,
                                   std::uint16_t format = 1,
                                   std::uint16_t bits = 16) {
    const std::uint32_t data_size =
        static_cast<std::uint32_t>(samples.size() * 2);
    const std::uint16_t block_align = static_cast<std::uint16_t>(channels * bits / 8);
    std::vector<std::uint8_t> bytes;
    put_tag(bytes, "RIFF");
    put_u32(bytes, 36 + data_size);
    put_tag(bytes, "WAVE");
    put_tag(bytes, "fmt ");
    put_u32(bytes, 16);
    put_u16(bytes, format);
    put_u16(bytes, channels);
    put_u32(bytes, sample_rate);
    put_u32(bytes, sample_rate * block_align);
    put_u16(bytes, block_align);
    put_u16(bytes, bits);
    put_tag(bytes, "data");
    put_u32(bytes, data_size);
    for (std::int16_t s : samples) put_u16(bytes, static_cast<std::uint16_t>(s));
    return bytes;
}

void test_decode_mono_and_stereo() {
    roe::WavClip clip;
    std::string error;
    const auto mono = make_wav(44100, 1, {0, 16384, -16384, 32767});
    require(roe::DecodeWavBytes(mono.data(), mono.size(), clip, error),
            "16-bit mono WAV decodes");
    require(clip.IsValid(), "decoded mono clip validates");
    require(clip.sample_rate == 44100 && clip.channels == 1, "mono header fields");
    require(clip.FrameCount() == 4, "mono frame count");
    require(near(clip.samples[0], 0.0f) && near(clip.samples[1], 0.5f) &&
                near(clip.samples[2], -0.5f),
            "mono samples normalize to [-1, 1]");

    const auto stereo = make_wav(48000, 2, {16384, -16384, 8192, 4096});
    require(roe::DecodeWavBytes(stereo.data(), stereo.size(), clip, error),
            "16-bit stereo WAV decodes");
    require(clip.IsValid() && clip.channels == 2 && clip.FrameCount() == 2,
            "stereo header fields and frame count");
    require(near(clip.samples[0], 0.5f) && near(clip.samples[1], -0.5f) &&
                near(clip.samples[2], 0.25f) && near(clip.samples[3], 0.125f),
            "stereo channels stay interleaved");
}

void test_reject_broken_and_oversized() {
    roe::WavClip clip;
    std::string error;
    require(!roe::DecodeWavBytes(nullptr, 0, clip, error) && !error.empty(),
            "empty buffer rejected");
    auto good = make_wav(48000, 1, {0, 100});
    {
        auto broken = good;
        broken[0] = 'X';
        require(!roe::DecodeWavBytes(broken.data(), broken.size(), clip, error) &&
                    error.find("RIFF/WAVE") != std::string::npos,
                "invalid RIFF magic rejected");
    }
    {
        auto truncated = good;
        truncated.resize(truncated.size() - 1);
        require(!roe::DecodeWavBytes(truncated.data(), truncated.size(), clip, error) &&
                    !error.empty(),
                "truncated WAV rejected");
    }
    {
        auto compressed = make_wav(48000, 1, {0, 100}, 3, 16);
        require(!roe::DecodeWavBytes(compressed.data(), compressed.size(), clip, error) &&
                    error.find("PCM") != std::string::npos,
                "non-PCM WAV rejected");
    }
    {
        auto eight_bit = make_wav(48000, 1, {0, 100}, 1, 8);
        require(!roe::DecodeWavBytes(eight_bit.data(), eight_bit.size(), clip, error) &&
                    error.find("16-bit") != std::string::npos,
                "8-bit WAV rejected");
    }
    {
        auto three_channels = make_wav(48000, 3, {0, 0, 0});
        require(!roe::DecodeWavBytes(three_channels.data(), three_channels.size(), clip,
                                     error) &&
                    error.find("mono and stereo") != std::string::npos,
                "3-channel WAV rejected");
    }
    {
        auto bad_rate = make_wav(100, 1, {0, 100});
        require(!roe::DecodeWavBytes(bad_rate.data(), bad_rate.size(), clip, error) &&
                    error.find("sample rate") != std::string::npos,
                "out-of-range sample rate rejected");
    }
    {
        auto empty_data = make_wav(48000, 1, {});
        require(!roe::DecodeWavBytes(empty_data.data(), empty_data.size(), clip, error),
                "empty data chunk rejected");
    }
    {
        // Stereo data with an odd trailing byte: not a whole frame.
        auto odd = make_wav(48000, 2, {0, 0});
        odd.pop_back();
        // Keep chunk size consistent with the remaining bytes so the failure
        // is the alignment, not the chunk bounds.
        const std::uint32_t new_size = static_cast<std::uint32_t>(3);
        odd[odd.size() - 7] = static_cast<std::uint8_t>(new_size & 0xff);
        odd[odd.size() - 6] = static_cast<std::uint8_t>((new_size >> 8) & 0xff);
        odd[odd.size() - 5] = static_cast<std::uint8_t>((new_size >> 16) & 0xff);
        odd[odd.size() - 4] = static_cast<std::uint8_t>((new_size >> 24) & 0xff);
        require(!roe::DecodeWavBytes(odd.data(), odd.size(), clip, error) &&
                    error.find("frame") != std::string::npos,
                "misaligned data chunk rejected");
    }
    {
        // Missing data chunk.
        auto no_data = make_wav(48000, 1, {0, 100});
        no_data.resize(36);
        require(!roe::DecodeWavBytes(no_data.data(), no_data.size(), clip, error) &&
                    error.find("data chunk") != std::string::npos,
                "missing data chunk rejected");
    }
    {
        // Declared frame count above the documented cap (mono, 8 MiB+ data).
        auto huge = make_wav(48000, 1, {});
        const std::uint32_t huge_frames = roe::kMaxWavFrames + 1;
        const std::uint32_t huge_data = huge_frames * 2;
        // Patch the data chunk size (last 4 bytes written by make_wav).
        const std::size_t data_size_offset = huge.size() - 4;
        for (int i = 0; i < 4; ++i) {
            huge[data_size_offset + static_cast<std::size_t>(i)] =
                static_cast<std::uint8_t>((huge_data >> (8 * i)) & 0xff);
        }
        huge.resize(huge.size() + huge_data, 0);
        require(!roe::DecodeWavBytes(huge.data(), huge.size(), clip, error) &&
                    error.find("too large") != std::string::npos,
                "too many frames rejected with a clear error");
    }
    {
        // File size cap is checked before reading the file into memory.
        const auto project = std::filesystem::temp_directory_path() /
                             "roe-audio-size-test";
        std::error_code ec;
        std::filesystem::remove_all(project, ec);
        std::filesystem::create_directories(project / "Assets");
        const auto big = project / "Assets" / "big.wav";
        { std::ofstream f(big, std::ios::binary); f.put('R'); }
        std::filesystem::resize_file(big, roe::kMaxWavFileBytes + 1, ec);
        require(!ec, "sparse oversized test file created");
        require(!roe::LoadWavFile(big.string(), clip, error) &&
                    error.find("too large") != std::string::npos,
                "oversized WAV file rejected with a clear error");
        std::filesystem::remove_all(project, ec);
    }
}

void test_assets_reference_rules() {
    const auto project = std::filesystem::temp_directory_path() /
                         "roe-audio-ref-test";
    std::error_code ec;
    std::filesystem::remove_all(project, ec);
    std::filesystem::create_directories(project / "Assets" / "sfx");
    const auto wav_bytes = make_wav(48000, 1, {0, 16384});
    { std::ofstream f(project / "Assets" / "sfx" / "coin.wav", std::ios::binary);
      f.write(reinterpret_cast<const char*>(wav_bytes.data()),
              static_cast<std::streamsize>(wav_bytes.size())); }
    { std::ofstream f(project / "outside.wav", std::ios::binary);
      f.write(reinterpret_cast<const char*>(wav_bytes.data()),
              static_cast<std::streamsize>(wav_bytes.size())); }

    auto valid = roe::ResolveAudioAssetPath(project.string(), "Assets/sfx/coin.wav");
    require(valid.Ok(), "Assets/ reference resolves");
    require(valid.resolved_path ==
                (std::filesystem::canonical(project) / "Assets" / "sfx" / "coin.wav")
                    .string(),
            "resolved audio path is inside Assets/");
    require(roe::ResolveAudioAssetPath(project.string(), "sfx/coin.wav").Ok(),
            "bare relative reference resolves under Assets/");
    require(!roe::ResolveAudioAssetPath(project.string(), "").Ok(),
            "empty audio reference rejected");
    require(!roe::ResolveAudioAssetPath(project.string(), "../outside.wav").Ok(),
            "parent traversal rejected");
    require(!roe::ResolveAudioAssetPath(project.string(), "Assets/../outside.wav").Ok(),
            "traversal inside Assets/ rejected");
    require(!roe::ResolveAudioAssetPath(project.string(), "/etc/outside.wav").Ok(),
            "absolute path rejected");
    require(!roe::ResolveAudioAssetPath(project.string(), "C:\\sound.wav").Ok(),
            "drive-letter path rejected");
    require(!roe::ResolveAudioAssetPath(project.string(), "Assets\\coin.wav").Ok(),
            "missing backslash path rejected cleanly");
    require(!roe::ResolveAudioAssetPath(project.string(), "Assets/missing.wav").Ok(),
            "missing audio file rejected");
    require(!roe::ResolveAudioAssetPath(project.string(), "Assets/coin.mp3").Ok(),
            "unsupported audio format rejected");
    std::string control_ref("Assets/bad");
    control_ref.push_back('\0');
    control_ref += ".wav";
    require(!roe::ResolveAudioAssetPath(project.string(), control_ref).Ok(),
            "control characters rejected");
#ifndef _WIN32
    std::filesystem::create_symlink(project / "outside.wav",
                                    project / "Assets" / "escape.wav", ec);
    if (!ec) {
        auto link = roe::ResolveAudioAssetPath(project.string(), "Assets/escape.wav");
        require(!link.Ok() && link.status == roe::AudioRefStatus::OutsideProject,
                "symlink escaping Assets/ rejected");
    }
#endif

    roe::AudioEngine engine(false);
    roe::SoundId sound = 0;
    std::string error;
    require(engine.LoadSound(project.string(), "Assets/sfx/coin.wav", sound, error) &&
                sound != 0 && engine.SoundCount() == 1,
            "AudioEngine loads a portable Assets/ WAV");
    roe::SoundId bad = 0;
    require(!engine.LoadSound(project.string(), "../outside.wav", bad, error) &&
                bad == 0 && !error.empty(),
            "AudioEngine rejects references outside Assets/");
    require(!engine.LoadSound(project.string(), "Assets/missing.wav", bad, error),
            "AudioEngine rejects missing WAV");
    std::filesystem::remove_all(project, ec);
}

void test_play_volume_overlap_stop() {
    const auto project = std::filesystem::temp_directory_path() /
                         "roe-audio-play-test";
    std::error_code ec;
    std::filesystem::remove_all(project, ec);
    std::filesystem::create_directories(project / "Assets");
    // 10 ms mono at the output rate: 480 frames of constant 0.25.
    const auto wav_quarter = make_wav(48000, 1, std::vector<std::int16_t>(480, 8192));
    const auto wav_half_stereo = make_wav(48000, 2,
                                          std::vector<std::int16_t>(960, 16384));
    // 10 ms at 24 kHz: 240 frames; plays for 480 output frames.
    const auto wav_24k = make_wav(24000, 1, std::vector<std::int16_t>(240, 16384));
    auto write = [&](const char* name, const std::vector<std::uint8_t>& bytes) {
        std::ofstream f(project / "Assets" / name, std::ios::binary);
        f.write(reinterpret_cast<const char*>(bytes.data()),
                static_cast<std::streamsize>(bytes.size()));
    };
    write("quarter.wav", wav_quarter);
    write("stereo.wav", wav_half_stereo);
    write("rate24k.wav", wav_24k);

    roe::AudioEngine engine(false);
    roe::SoundId quarter = 0, stereo = 0, rate24k = 0;
    std::string error;
    require(engine.LoadSound(project.string(), "Assets/quarter.wav", quarter, error),
            "quarter sound loads");
    require(engine.LoadSound(project.string(), "Assets/stereo.wav", stereo, error),
            "stereo sound loads");
    require(engine.LoadSound(project.string(), "Assets/rate24k.wav", rate24k, error),
            "24 kHz sound loads");

    std::vector<float> out(100 * roe::kAudioOutputChannels, 0.0f);
    // Basic play and volume.
    require(engine.Play(9999) == 0, "unknown sound rejected");
    require(engine.Play(quarter, -1.0f) == 0, "negative volume rejected");
    require(engine.Play(quarter, std::numeric_limits<float>::quiet_NaN()) == 0,
            "non-finite volume rejected");
    const auto voice = engine.Play(quarter, 1.0f);
    require(voice != 0 && engine.ActiveVoiceCount() == 1, "voice starts");
    engine.Mix(out.data(), 100);
    require(near(out[0], 0.25f) && near(out[1], 0.25f),
            "mono sound plays on both stereo outputs");
    require(near(out[2 * 50], 0.25f), "playback continues across frames");
    require(engine.ActiveVoiceCount() == 1, "voice still active mid-clip");

    // Per-voice volume.
    engine.StopAll();
    require(engine.ActiveVoiceCount() == 0, "StopAll clears voices");
    require(engine.Play(quarter, 0.5f) != 0, "voice with 0.5 volume starts");
    engine.Mix(out.data(), 20);
    require(near(out[0], 0.125f), "voice volume scales the sample");
    engine.StopAll();

    // Master volume.
    require(engine.SetMasterVolume(0.5f), "master volume accepted");
    require(near(engine.MasterVolume(), 0.5f), "master volume stored");
    require(!engine.SetMasterVolume(-0.1f) && !engine.SetMasterVolume(1.5f),
            "invalid master volume rejected");
    require(engine.Play(quarter, 1.0f) != 0, "voice starts at master volume");
    engine.Mix(out.data(), 20);
    require(near(out[0], 0.125f) && near(out[1], 0.125f),
            "master volume scales mixed output");
    engine.StopAll();

    // Overlapping effects: two voices of the same sound sum together.
    const auto v1 = engine.Play(quarter, 1.0f);
    const auto v2 = engine.Play(quarter, 1.0f);
    require(v1 != 0 && v2 != 0 && v1 != v2 && engine.ActiveVoiceCount() == 2,
            "same sound can play on overlapping voices");
    engine.Mix(out.data(), 20);
    // 0.25 per voice x 2 voices x 0.5 master = 0.25.
    require(near(out[0], 0.25f), "overlapping voices respect the master volume");
    require(engine.SetMasterVolume(1.0f), "master volume restored");
    engine.StopAll();
    engine.Play(quarter, 1.0f);
    engine.Play(quarter, 1.0f);
    engine.Mix(out.data(), 20);
    require(near(out[0], 0.5f), "overlapping voices sum their samples");
    engine.StopAll();

    // Stereo channel separation.
    engine.SetMasterVolume(1.0f);
    engine.Play(stereo, 1.0f);
    engine.Mix(out.data(), 10);
    require(near(out[0], 0.5f) && near(out[1], 0.5f), "stereo sound plays both channels");
    engine.StopAll();

    // Stop removes a voice and the next mix is silent.
    const auto stopped = engine.Play(quarter, 1.0f);
    require(stopped != 0, "voice to stop starts");
    require(engine.Stop(stopped), "Stop succeeds for an active voice");
    require(!engine.Stop(stopped), "Stop is false for an already stopped voice");
    require(engine.ActiveVoiceCount() == 0, "stopped voice is gone");
    std::fill(out.begin(), out.end(), 1.0f);
    engine.Mix(out.data(), 100);
    require(near(out[0], 0.0f) && near(out[1], 0.0f), "stopped voice renders silence");

    // Resampling: 24 kHz clip lasts twice as many output frames.
    engine.Play(rate24k, 1.0f);
    std::vector<float> rate_out(300 * roe::kAudioOutputChannels, 0.0f);
    engine.Mix(rate_out.data(), 300);
    require(near(rate_out[0], 0.5f) && engine.ActiveVoiceCount() == 1,
            "resampled voice still active at 300 output frames");
    std::vector<float> tail(180 * roe::kAudioOutputChannels, 0.0f);
    engine.Mix(tail.data(), 180);
    require(engine.ActiveVoiceCount() == 0, "resampled voice finishes after 480 frames");
    std::vector<float> after(roe::kAudioOutputChannels, 1.0f);
    engine.Mix(after.data(), 1);
    require(near(after[0], 0.0f), "finished voice renders no tail");

    // Natural completion removes the voice.
    engine.Play(quarter, 1.0f);
    std::vector<float> full(480 * roe::kAudioOutputChannels, 0.0f);
    engine.Mix(full.data(), 480);
    require(engine.ActiveVoiceCount() == 0, "voice retires after its last frame");

    // Voice limit rejects excess voices instead of growing without bound.
    std::size_t started = 0;
    for (std::size_t i = 0; i < roe::kMaxAudioVoices + 8; ++i) {
        if (engine.Play(quarter, 0.0f) != 0) ++started;
    }
    require(started == roe::kMaxAudioVoices, "voice limit caps active voices");
    engine.StopAll();

    std::filesystem::remove_all(project, ec);
}

void test_silent_environment_and_c_api() {
    // Default engine opens a device when present and stays silent otherwise;
    // either way construction, playback and shutdown must not fail.
    {
        roe::AudioEngine engine(true);
        require(engine.IsSilent() == !engine.HasAudioDevice(),
                "silent mode matches device availability");
        require(!engine.BackendName().empty(), "backend name is reported");
        const auto project = std::filesystem::temp_directory_path() /
                             "roe-audio-silent-test";
        std::error_code ec;
        std::filesystem::remove_all(project, ec);
        std::filesystem::create_directories(project / "Assets");
        // One second long so the output thread cannot finish it before Stop.
        const auto bytes = make_wav(48000, 1, std::vector<std::int16_t>(48000, 8192));
        { std::ofstream f(project / "Assets" / "blip.wav", std::ios::binary);
          f.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size())); }
        roe::SoundId sound = 0;
        std::string error;
        require(engine.LoadSound(project.string(), "Assets/blip.wav", sound, error),
                "sound loads with live output enabled");
        const auto voice = engine.Play(sound, 1.0f);
        require(voice != 0, "play works with live output enabled");
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        require(engine.Stop(voice) && engine.ActiveVoiceCount() == 0,
                "stop works while output thread runs");
        std::filesystem::remove_all(project, ec);
    }

    const auto project = std::filesystem::temp_directory_path() /
                         "roe-audio-capi-test";
    std::error_code ec;
    std::filesystem::remove_all(project, ec);
    std::filesystem::create_directories(project / "Assets");
    const auto bytes = make_wav(48000, 1, std::vector<std::int16_t>(480, 8192));
    { std::ofstream f(project / "Assets" / "blip.wav", std::ios::binary);
      f.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size())); }

    require(RoeAudio_Initialize(project.string().c_str()) == 1,
            "C API initializes with a project root");
    require(RoeAudio_BackendName() != nullptr && RoeAudio_BackendName()[0] != '\0',
            "C API reports a backend name");
    (void)RoeAudio_HasAudioDevice();
    uint32_t sound = 0;
    char error[256] = {};
    require(RoeAudio_LoadSound("Assets/blip.wav", &sound, error, sizeof(error)) == 1 &&
                sound != 0,
            "C API loads a sound");
    uint32_t bad_sound = 123;
    require(RoeAudio_LoadSound("../escape.wav", &bad_sound, error, sizeof(error)) == 0 &&
                error[0] != '\0' && bad_sound == 0,
            "C API rejects an escaping reference with an error");
    const uint32_t voice = RoeAudio_Play(sound, 0.5f);
    require(voice != 0, "C API plays a sound");
    require(RoeAudio_SetMasterVolume(0.5f) == 1, "C API sets master volume");
    require(RoeAudio_SetMasterVolume(2.0f) == 0, "C API rejects invalid master volume");
    require(RoeAudio_Stop(voice) == 1, "C API stops a voice");
    RoeAudio_StopAll();
    RoeAudio_Shutdown();
    require(RoeAudio_Play(1, 1.0f) == 0, "C API play after shutdown returns 0");
    std::filesystem::remove_all(project, ec);
}

struct FakeDevice {
    // Script of write results: positive = frames accepted, negative = error.
    std::vector<long> script;
    std::size_t next = 0;
    std::size_t total_written = 0;
    int recover_calls = 0;
    int recover_result = 0;
    std::vector<std::int16_t> received;
};

long fake_write(void* context, const std::int16_t* data, std::size_t frames) {
    auto* device = static_cast<FakeDevice*>(context);
    if (device->next >= device->script.size()) {
        return static_cast<long>(frames);
    }
    const long result = device->script[device->next++];
    if (result > 0) {
        const std::size_t accepted =
            std::min(static_cast<std::size_t>(result), frames);
        device->received.insert(device->received.end(), data,
                                data + accepted * roe::kAudioOutputChannels);
        device->total_written += accepted;
        return static_cast<long>(accepted);
    }
    return result;
}

int fake_recover(void* context, int /*error*/) {
    auto* device = static_cast<FakeDevice*>(context);
    ++device->recover_calls;
    return device->recover_result;
}

void test_partial_write_and_recover() {
    std::vector<std::int16_t> pcm(512 * roe::kAudioOutputChannels);
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        pcm[i] = static_cast<std::int16_t>(i);
    }
    // Partial writes: remainder must be written, recover never called.
    FakeDevice partial;
    partial.script = {100, 200, 212};
    require(roe::WriteAllAudioFrames(&partial, pcm.data(), 512,
                                     roe::kAudioOutputChannels, fake_write,
                                     fake_recover),
            "partial writes complete the buffer");
    require(partial.total_written == 512 && partial.recover_calls == 0,
            "positive partial write never calls recover");
    require(partial.received == pcm, "partial writes preserve sample order");
    // Error then successful recover: retry the same offset.
    FakeDevice xrun;
    xrun.script = {100, -32, 412};
    require(roe::WriteAllAudioFrames(&xrun, pcm.data(), 512,
                                     roe::kAudioOutputChannels, fake_write,
                                     fake_recover),
            "recover after error completes the buffer");
    require(xrun.recover_calls == 1 && xrun.received == pcm,
            "recover retries without losing or repeating frames");
    // Failed recover: give up (caller drops to silent output).
    FakeDevice lost;
    lost.script = {-19};
    lost.recover_result = -19;
    require(!roe::WriteAllAudioFrames(&lost, pcm.data(), 512,
                                      roe::kAudioOutputChannels, fake_write,
                                      fake_recover),
            "failed recover reports device lost");
    // Repeated errors are bounded instead of spinning forever.
    FakeDevice stuck;
    stuck.script = {-32, -32, -32, -32, -32};
    require(!roe::WriteAllAudioFrames(&stuck, pcm.data(), 512,
                                      roe::kAudioOutputChannels, fake_write,
                                      fake_recover),
            "repeated errors give up after bounded recoveries");
    require(stuck.recover_calls <= 4, "recover attempts are bounded");
}

} // namespace

int main() {
    test_decode_mono_and_stereo();
    test_reject_broken_and_oversized();
    test_assets_reference_rules();
    test_play_volume_overlap_stop();
    test_silent_environment_and_c_api();
    test_partial_write_and_recover();
    return 0;
}
