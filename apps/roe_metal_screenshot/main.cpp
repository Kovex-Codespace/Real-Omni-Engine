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
//        [--scene demo|fog-shadow-test] [--fog on|off] [--shadow on|off]
//        [--compare]
// --scene fog-shadow-test renders the pillar scene built to make
// volumetric shafts and their shadow occlusion readable at a glance
// (strong test fog, not shipping defaults). --compare writes one
// labeled 3-panel image: fog off / fog on shadow off / fog on shadow
// on, each panel --width x --height.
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

// Tiny 3x5 labels for the compare panels, so the artifact explains
// itself without a caption. Only the glyphs the labels need.
void DrawLabel(std::vector<std::uint8_t>& rgba, std::uint32_t width,
               std::uint32_t x0, const char* text) {
    static const char* glyphs[][2] = {
        {"1", "010110010010111"}, {"2", "111001111100111"},
        {"3", "111001111001111"}, {"F", "111100110100100"},
        {"O", "111101101101111"}, {"G", "111100101101111"},
        {"N", "101111111101101"}, {"S", "111100111001111"},
        {"H", "101101111101101"}, {"A", "111101111101101"},
        {"D", "110101101101110"}, {"W", "101101101111101"},
        {"/", "001001010100100"}, {" ", "000000000000000"},
    };
    const int scale = 4;
    std::uint32_t cx = x0 + 14;
    for (const char* t = text; *t; ++t) {
        const char* bits = glyphs[13][1];
        for (const auto& g : glyphs)
            if (g[0][0] == *t) bits = g[1];
        for (int row = 0; row < 5; ++row)
            for (int col = 0; col < 3; ++col) {
                if (bits[row * 3 + col] != '1') continue;
                for (int dy = 0; dy < scale; ++dy)
                    for (int dx = 0; dx < scale; ++dx) {
                        const std::uint32_t x =
                            cx + static_cast<std::uint32_t>(col * scale + dx);
                        const std::uint32_t y =
                            12 + static_cast<std::uint32_t>(row * scale + dy);
                        if (x >= width) continue;
                        std::uint8_t* px =
                            rgba.data() + (static_cast<std::size_t>(y) * width + x) * 4;
                        px[0] = 255; px[1] = 220; px[2] = 170; px[3] = 255;
                    }
            }
        cx += 4 * scale;
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::string output;
    std::uint32_t width = 1280, height = 720;
    float time_seconds = 0.8f;  // fixed: same picture every run
    roe::RuntimeProfile profile = roe::RuntimeProfile::Recommended;
    bool fog_test_scene = false;
    bool compare = false;
    bool fog_on = true;
    bool shadow_on = true;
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
        } else if (std::strcmp(argv[i], "--scene") == 0) {
            const char* v = next("--scene");
            if (!v) return 2;
            if (std::strcmp(v, "demo") == 0)
                fog_test_scene = false;
            else if (std::strcmp(v, "fog-shadow-test") == 0)
                fog_test_scene = true;
            else {
                std::fprintf(stderr, "unknown scene: %s\n", v);
                return 2;
            }
        } else if (std::strcmp(argv[i], "--compare") == 0) {
            compare = true;
        } else if (std::strcmp(argv[i], "--fog") == 0 ||
                   std::strcmp(argv[i], "--shadow") == 0) {
            const bool is_fog = std::strcmp(argv[i], "--fog") == 0;
            const char* v = next(is_fog ? "--fog" : "--shadow");
            if (!v) return 2;
            if (std::strcmp(v, "on") != 0 && std::strcmp(v, "off") != 0) {
                std::fprintf(stderr, "expected on|off, got: %s\n", v);
                return 2;
            }
            (is_fog ? fog_on : shadow_on) = std::strcmp(v, "on") == 0;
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
                     "[--profile recommended|fast] [--time SECONDS] "
                     "[--scene demo|fog-shadow-test] "
                     "[--fog on|off] [--shadow on|off] [--compare]\n");
        return 2;
    }

    const roe::MetalDeviceInfo device = roe::ProbeMetalDevice();
    if (!device.available) {
        std::fprintf(stderr,
                     "roe_metal_screenshot: no Metal device on this "
                     "machine; no picture written\n");
        return 1;
    }

    // Demo framing matches the Mac native viewport; the fog test
    // scene uses its documented pillar framing.
    roe::Camera camera;
    if (fog_test_scene) {
        camera.position = {0.0f, 3.0f, 7.5f};
        camera.target = {0.0f, 2.7f, -6.0f};
        camera.vertical_fov_degrees = 52.0f;
    } else {
        camera.position = {0.0f, 1.6f, 4.2f};
        camera.target = {0.0f, 0.0f, 0.0f};
    }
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

    const roe::MetalSceneDrawList scene =
        fog_test_scene ? roe::BuildMetalFogShadowTestDraws()
                       : roe::BuildMetalDemoDraws(time_seconds);
    const roe::MetalColor clear{0.05f, 0.06f, 0.08f, 1.0f};
    auto render_panel = [&](bool panel_fog, bool panel_shadow) {
        if (fog_test_scene)
            return roe::RenderMetalScene(
                width, height, clear, scene.draws.data(),
                static_cast<std::uint32_t>(scene.draws.size()),
                view_projection_array, camera_position,
                roe::FogShadowTestQuality(panel_fog, panel_shadow));
        return roe::RenderMetalScene(
            width, height, clear, scene.draws.data(),
            static_cast<std::uint32_t>(scene.draws.size()),
            view_projection_array, camera_position, profile);
    };

    roe::MetalFrame frame;
    if (compare) {
        if (!fog_test_scene) {
            std::fprintf(stderr,
                         "roe_metal_screenshot: --compare needs "
                         "--scene fog-shadow-test\n");
            return 2;
        }
        const bool panels[3][2] = {{false, true}, {true, false}, {true, true}};
        const char* labels[3] = {"1 FOG OFF", "2 FOG ON / SHADOW OFF",
                                 "3 FOG ON / SHADOW ON"};
        const std::uint32_t strip = 54, gap = 8;
        frame.width = width * 3 + gap * 2;
        frame.height = height + strip;
        frame.rgba.assign(static_cast<std::size_t>(frame.width) *
                              frame.height * 4,
                          0);
        for (std::size_t i = 0; i + 3 < frame.rgba.size(); i += 4) {
            frame.rgba[i] = 12; frame.rgba[i + 1] = 12;
            frame.rgba[i + 2] = 16; frame.rgba[i + 3] = 255;
        }
        for (int panel = 0; panel < 3; ++panel) {
            const roe::MetalFrame one =
                render_panel(panels[panel][0], panels[panel][1]);
            if (!one.rendered) {
                std::fprintf(stderr,
                             "roe_metal_screenshot: render failed: %s\n",
                             one.error.c_str());
                return 1;
            }
            const std::uint32_t x0 =
                static_cast<std::uint32_t>(panel) * (width + gap);
            for (std::uint32_t y = 0; y < height; ++y)
                std::memcpy(frame.rgba.data() +
                                (static_cast<std::size_t>(y + strip) *
                                     frame.width +
                                 x0) * 4,
                            one.rgba.data() +
                                static_cast<std::size_t>(y) * width * 4,
                            static_cast<std::size_t>(width) * 4);
            DrawLabel(frame.rgba, frame.width, x0, labels[panel]);
            frame.draw_count = one.draw_count;
        }
        frame.rendered = true;
    } else {
        frame = render_panel(fog_on, shadow_on);
        if (!frame.rendered) {
            std::fprintf(stderr, "roe_metal_screenshot: render failed: %s\n",
                         frame.error.c_str());
            return 1;
        }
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
