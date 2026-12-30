// Offscreen Metal screenshot: renders the same demo scene the Mac
// native viewport shows (ground + rotating cube) through
// RenderMetalScene at the Recommended tier (contact shadow -> GTAO ->
// volumetric fog with shadow occlusion -> bloom -> ACES) and writes
// the read-back pixels as a PNG. No window, no display: this is how CI
// on a macOS runner produces a picture a human can actually look at,
// instead of only pixel assertions. It proves the offscreen picture,
// not a shown window on a real Mac screen.
//
// Usage: roe_metal_screenshot <output.png> [--width N] [--height N]
//        [--profile recommended|fast] [--time SECONDS]
// Exit code is nonzero when no Metal device exists or rendering
// fails; it never writes a fake/blank image in that case.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "roe_camera.h"
#include "roe_metal.h"
#include "roe_metal_scene.h"

namespace {

// Minimal PNG writer: 8-bit RGBA, filter-none rows, stored (uncom-
// pressed) DEFLATE blocks inside a zlib stream. Zero dependencies,
// identical on every platform; files are larger but exact.
std::uint32_t Crc32(const std::uint8_t* data, std::size_t size) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc ^ 0xFFFFFFFFu;
}

void AppendU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value >> 24));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value));
}

void AppendChunk(std::vector<std::uint8_t>& out, const char type[4],
                 const std::vector<std::uint8_t>& payload) {
    AppendU32(out, static_cast<std::uint32_t>(payload.size()));
    const std::size_t crc_start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), payload.begin(), payload.end());
    AppendU32(out, Crc32(out.data() + crc_start, 4 + payload.size()));
}

bool WritePng(const std::string& path, std::uint32_t width,
              std::uint32_t height, const std::vector<std::uint8_t>& rgba) {
    if (width == 0 || height == 0 ||
        rgba.size() != static_cast<std::size_t>(width) * height * 4)
        return false;
    // Raw scanlines: filter byte 0 before each RGBA row.
    std::vector<std::uint8_t> raw;
    raw.reserve((static_cast<std::size_t>(width) * 4 + 1) * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        raw.push_back(0);
        const std::uint8_t* row =
            rgba.data() + static_cast<std::size_t>(y) * width * 4;
        raw.insert(raw.end(), row, row + static_cast<std::size_t>(width) * 4);
    }
    // zlib stream of stored blocks (max 65535 bytes each) + Adler-32.
    std::vector<std::uint8_t> idat{0x78, 0x01};
    std::size_t offset = 0;
    while (offset < raw.size() || offset == 0) {
        const std::size_t block =
            std::min<std::size_t>(raw.size() - offset, 65535);
        const bool last = offset + block >= raw.size();
        idat.push_back(last ? 0x01 : 0x00);
        idat.push_back(static_cast<std::uint8_t>(block & 0xFF));
        idat.push_back(static_cast<std::uint8_t>((block >> 8) & 0xFF));
        const std::uint16_t nlen = static_cast<std::uint16_t>(~block);
        idat.push_back(static_cast<std::uint8_t>(nlen & 0xFF));
        idat.push_back(static_cast<std::uint8_t>((nlen >> 8) & 0xFF));
        idat.insert(idat.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset),
                    raw.begin() + static_cast<std::ptrdiff_t>(offset + block));
        offset += block;
        if (last) break;
    }
    std::uint32_t a = 1, b = 0;
    for (std::uint8_t byte : raw) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    AppendU32(idat, (b << 16) | a);

    std::vector<std::uint8_t> png{137, 80, 78, 71, 13, 10, 26, 10};
    std::vector<std::uint8_t> ihdr;
    AppendU32(ihdr, width);
    AppendU32(ihdr, height);
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});  // 8-bit RGBA
    AppendChunk(png, "IHDR", ihdr);
    AppendChunk(png, "IDAT", idat);
    AppendChunk(png, "IEND", {});

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file.write(reinterpret_cast<const char*>(png.data()),
               static_cast<std::streamsize>(png.size()));
    return static_cast<bool>(file);
}

}  // namespace

int main(int argc, char** argv) {
    std::string output;
    std::uint32_t width = 1280, height = 720;
    float time_seconds = 0.8f;  // fixed: same picture every run
    roe::RuntimeProfile profile = roe::RuntimeProfile::Recommended;
    for (int i = 1; i < argc; ++i) {
        auto next = [&](const char* flag) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "missing value for %s\n", flag);
                return nullptr;
            }
            return argv[++i];
        };
        if (std::strcmp(argv[i], "--width") == 0) {
            const char* v = next("--width");
            if (!v) return 2;
            width = static_cast<std::uint32_t>(std::strtoul(v, nullptr, 10));
        } else if (std::strcmp(argv[i], "--height") == 0) {
            const char* v = next("--height");
            if (!v) return 2;
            height = static_cast<std::uint32_t>(std::strtoul(v, nullptr, 10));
        } else if (std::strcmp(argv[i], "--time") == 0) {
            const char* v = next("--time");
            if (!v) return 2;
            time_seconds = std::strtof(v, nullptr);
        } else if (std::strcmp(argv[i], "--profile") == 0) {
            const char* v = next("--profile");
            if (!v) return 2;
            if (std::strcmp(v, "recommended") == 0)
                profile = roe::RuntimeProfile::Recommended;
            else if (std::strcmp(v, "fast") == 0)
                profile = roe::RuntimeProfile::FastTest;
            else {
                std::fprintf(stderr, "unknown profile: %s\n", v);
                return 2;
            }
        } else if (argv[i][0] != '-' && output.empty()) {
            output = argv[i];
        } else {
            std::fprintf(stderr, "unknown argument: %s\n", argv[i]);
            return 2;
        }
    }
    if (output.empty() || width == 0 || height == 0 || width > 4096 ||
        height > 4096) {
        std::fprintf(stderr,
                     "usage: roe_metal_screenshot <output.png> "
                     "[--width N] [--height N] "
                     "[--profile recommended|fast] [--time SECONDS]\n");
        return 2;
    }

    const roe::MetalDeviceInfo device = roe::ProbeMetalDevice();
    if (!device.available) {
        std::fprintf(stderr,
                     "roe_metal_screenshot: no Metal device on this "
                     "machine; no picture written\n");
        return 1;
    }

    // Same framing and clear color as the Mac native viewport demo.
    roe::Camera camera;
    camera.position = {0.0f, 1.6f, 4.2f};
    camera.target = {0.0f, 0.0f, 0.0f};
    const float aspect =
        static_cast<float>(width) / static_cast<float>(height);
    roe::Mat4 view{}, projection{};
    if (!camera.ViewMatrix(view) || !camera.ProjectionMatrix(aspect, projection)) {
        std::fprintf(stderr, "roe_metal_screenshot: bad camera\n");
        return 1;
    }
    const roe::Mat4 view_projection = projection * view;
    std::array<float, 16> view_projection_array{};
    for (int i = 0; i < 16; ++i)
        view_projection_array[static_cast<std::size_t>(i)] =
            view_projection.values[i];
    const std::array<float, 3> camera_position{
        camera.position.x, camera.position.y, camera.position.z};

    const roe::MetalSceneDrawList demo = roe::BuildMetalDemoDraws(time_seconds);
    const roe::MetalColor clear{0.05f, 0.06f, 0.08f, 1.0f};
    const roe::MetalFrame frame = roe::RenderMetalScene(
        width, height, clear, demo.draws.data(),
        static_cast<std::uint32_t>(demo.draws.size()), view_projection_array,
        camera_position, profile);
    if (!frame.rendered) {
        std::fprintf(stderr, "roe_metal_screenshot: render failed: %s\n",
                     frame.error.c_str());
        return 1;
    }
    if (!WritePng(output, frame.width, frame.height, frame.rgba)) {
        std::fprintf(stderr, "roe_metal_screenshot: cannot write %s\n",
                     output.c_str());
        return 1;
    }

    // Log proof the picture is not blank: count pixels that differ
    // from the corner (background) color.
    std::uint64_t differing = 0;
    for (std::size_t i = 4; i + 3 < frame.rgba.size(); i += 4) {
        if (std::abs(static_cast<int>(frame.rgba[i]) - frame.rgba[0]) > 8 ||
            std::abs(static_cast<int>(frame.rgba[i + 1]) - frame.rgba[1]) > 8 ||
            std::abs(static_cast<int>(frame.rgba[i + 2]) - frame.rgba[2]) > 8)
            ++differing;
    }
    std::printf(
        "roe_metal_screenshot: %s %ux%u, device %s, %u draw(s), "
        "%llu non-background pixel(s)\n",
        output.c_str(), frame.width, frame.height, device.name.c_str(),
        frame.draw_count, static_cast<unsigned long long>(differing));
    return differing > 0 ? 0 : 1;
}
