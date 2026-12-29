#include "roe_image.h"
#include "roe_renderer.h"
#include "roe_material.h"
#include "roe_scene.h"
#include "roe_sprite.h"
#include "roe_sprite_renderer.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <algorithm>
#include <vector>

void require(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::abort(); }
}

void resource_lifecycle() {
    roe::RenderResourceRegistry resources;
    const auto vertex = resources.Create(roe::RenderResourceDesc::Buffer(4096));
    const auto texture = resources.Create(roe::RenderResourceDesc::Texture2D(256, 256, roe::TextureFormat::RGBA8));
    require(resources.Size() == 2, "resource count");
    require(resources.IsAlive(vertex) && resources.IsAlive(texture), "created handles are alive");
    require(resources.GetDesc(vertex)->byte_size == 4096, "buffer descriptor query");
    require(!resources.Destroy({vertex.index, vertex.generation + 1, vertex.kind}), "stale generation rejected");
    require(resources.Destroy(vertex), "destroy buffer");
    require(!resources.IsAlive(vertex), "destroyed handle invalidated");
    const auto replacement = resources.Create(roe::RenderResourceDesc::Buffer(128));
    require(replacement.index == vertex.index && replacement.generation != vertex.generation,
            "reused slot receives a new generation");
    resources.Clear();
    require(resources.Size() == 0 && !resources.IsAlive(texture) && !resources.IsAlive(replacement),
            "clear invalidates all resources");
}

void invalid_descriptors() {
    roe::RenderResourceRegistry resources;
    bool rejected = false;
    try { (void)resources.Create(roe::RenderResourceDesc::Buffer(0)); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "zero-byte buffer rejected");
    rejected = false;
    try { (void)resources.Create(roe::RenderResourceDesc::Texture2D(64, 64, roe::TextureFormat::Unknown)); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "unknown texture format rejected");
}

void command_recording() {
    roe::RenderResourceRegistry resources;
    const auto vertex = resources.Create(roe::RenderResourceDesc::Buffer(1024));
    roe::RenderCommandList commands;
    require(!commands.ClearColor(0, 0, 0), "commands rejected outside recording");
    require(commands.Begin(), "begin recording");
    require(!commands.Begin(), "nested begin rejected");
    require(commands.ClearColor(0.1f, 0.2f, 0.3f, 1.0f), "record clear");
    require(!commands.ClearColor(2.0f, 0, 0), "out-of-range clear rejected");
    require(commands.Draw(resources, vertex, 3), "record draw");
    require(!commands.Draw(resources, vertex, 0), "zero-vertex draw rejected");
    require(commands.End(), "end recording");
    require(!commands.End(), "duplicate end rejected");
    require(commands.Commands().size() == 2, "recorded command count");
    require(commands.Commands()[1].vertex_count == 3, "draw arguments preserved");
    require(resources.Destroy(vertex), "destroy referenced buffer");
    require(commands.Begin(), "begin next command list");
    require(!commands.Draw(resources, vertex, 3), "destroyed resource cannot be recorded");
    require(commands.End(), "finish next command list");
}

void ppm_crlf_header() {
    // Windows-written PPM: CRLF line endings must not shift pixel data.
    const std::string header = "P6\r\n2 1\r\n255\r\n";
    std::vector<std::uint8_t> bytes(header.begin(), header.end());
    const std::uint8_t pixels[] = {255, 0, 0, 0, 255, 0};
    bytes.insert(bytes.end(), pixels, pixels + sizeof(pixels));
    roe::ImageData image;
    std::string error;
    require(roe::DecodeImageBytes(bytes.data(), bytes.size(), image, error),
            "CRLF PPM decodes");
    require(image.width == 2 && image.height == 1, "CRLF PPM dimensions");
    require(image.pixels.size() == 8 && image.pixels[0] == 255 && image.pixels[1] == 0 &&
                image.pixels[2] == 0 && image.pixels[4] == 0 && image.pixels[5] == 255,
            "CRLF PPM pixels are not shifted");
}

void png_decoding() {
    // Real 2x2 RGBA PNG (generated with PIL): red, green(50%), blue, yellow.
    const std::uint8_t rgba_png[] = {
        137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,2,8,6,0,0,0,
        114,182,13,36,0,0,0,23,73,68,65,84,120,156,5,193,1,1,0,0,0,130,32,166,247,
        220,64,36,67,149,14,66,212,8,121,130,89,202,98,0,0,0,0,73,69,78,68,174,66,96,130};
    roe::ImageData image;
    std::string error;
    require(roe::DecodeImageBytes(rgba_png, sizeof(rgba_png), image, error),
            "RGBA PNG decodes");
    require(image.width == 2 && image.height == 2, "RGBA PNG dimensions");
    const std::uint8_t expected[] = {255,0,0,255, 0,255,0,128, 0,0,255,255, 255,255,0,255};
    require(image.pixels.size() == sizeof(expected) &&
                std::equal(image.pixels.begin(), image.pixels.end(), expected),
            "RGBA PNG pixels match");
    // Palette PNG with tRNS alpha: red opaque, blue alpha 64.
    const std::uint8_t palette_png[] = {
        137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,1,8,3,0,0,0,
        195,252,143,184,0,0,0,6,80,76,84,69,255,0,0,0,0,255,108,161,253,142,0,0,0,2,
        116,82,78,83,255,64,147,107,113,218,0,0,0,11,73,68,65,84,120,156,99,96,96,4,
        0,0,4,0,2,191,122,63,74,0,0,0,0,73,69,78,68,174,66,96,130};
    require(roe::DecodeImageBytes(palette_png, sizeof(palette_png), image, error),
            "palette PNG decodes");
    const std::uint8_t palette_expected[] = {255,0,0,255, 0,0,255,64};
    require(image.pixels.size() == sizeof(palette_expected) &&
                std::equal(image.pixels.begin(), image.pixels.end(), palette_expected),
            "palette PNG pixels and tRNS alpha match");
    // Interlaced (Adam7) 8x8 RGBA PNG: pixel(x,y) = (x*30, y*30, 128, 255).
    const std::uint8_t interlaced_png[] = {
        137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,8,0,0,0,8,8,6,0,0,0,
        196,15,190,139,0,0,0,27,73,68,65,84,120,156,99,100,96,104,248,47,199,192,192,
        128,11,179,48,200,49,224,5,195,67,1,0,203,92,3,65,101,224,101,177,0,0,0,0,
        73,69,78,68,174,66,96,130};
    require(roe::DecodeImageBytes(interlaced_png, sizeof(interlaced_png), image, error),
            "interlaced PNG decodes");
    require(image.width == 8 && image.height == 8, "interlaced PNG dimensions");
    require(image.pixels[0] == 0 && image.pixels[1] == 0 && image.pixels[2] == 128,
            "interlaced PNG first pixel");
    const std::size_t last = (7 * 8 + 7) * 4;
    require(image.pixels[last] == 210 && image.pixels[last + 1] == 210 &&
                image.pixels[last + 2] == 128 && image.pixels[last + 3] == 255,
            "interlaced PNG last pixel");
    // Truncated and corrupted PNGs are rejected, never partially decoded.
    require(!roe::DecodeImageBytes(rgba_png, sizeof(rgba_png) - 20, image, error),
            "truncated PNG rejected");
    std::vector<std::uint8_t> corrupt(rgba_png, rgba_png + sizeof(rgba_png));
    corrupt[45] ^= 0xFF; // inside IDAT: CRC or Adler must catch it
    require(!roe::DecodeImageBytes(corrupt.data(), corrupt.size(), image, error),
            "corrupt PNG rejected");
    // Absurd dimensions are rejected by the caps before any allocation.
    const std::uint8_t huge_png[] = {
        137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,1,134,160,0,1,134,160,8,6,
        0,0,0,168,82,11,200,0,0,0,8,73,68,65,84,120,156,3,0,0,0,0,1,72,6,137,210,0,
        0,0,0,73,69,78,68,174,66,96,130};
    require(!roe::DecodeImageBytes(huge_png, sizeof(huge_png), image, error),
            "huge-dimension PNG rejected");
}

void jpg_decoding() {
    // Real 16x16 baseline JPEG (ffmpeg mjpeg, 4:4:4): TL red, TR green,
    // BL blue, BR white.
    const std::uint8_t quad_jpg[] = {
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
    auto corner_near = [](const roe::ImageData& image, std::uint32_t x, std::uint32_t y,
                          int r, int g, int b, int tol = 25) {
        const std::uint8_t* p = image.pixels.data() +
            (static_cast<std::size_t>(y) * image.width + x) * 4;
        return std::abs(static_cast<int>(p[0]) - r) <= tol &&
               std::abs(static_cast<int>(p[1]) - g) <= tol &&
               std::abs(static_cast<int>(p[2]) - b) <= tol && p[3] == 255;
    };
    roe::ImageData image;
    std::string error;
    require(roe::DecodeImageBytes(quad_jpg, sizeof(quad_jpg), image, error),
            "baseline JPEG decodes");
    require(image.IsValid() && image.width == 16 && image.height == 16,
            "baseline JPEG dimensions and buffer size");
    require(corner_near(image, 2, 2, 255, 0, 0), "JPEG top-left quadrant is red");
    require(corner_near(image, 13, 2, 0, 255, 0), "JPEG top-right quadrant is green");
    require(corner_near(image, 2, 13, 0, 0, 255), "JPEG bottom-left quadrant is blue");
    require(corner_near(image, 13, 13, 255, 255, 255), "JPEG bottom-right quadrant is white");

    // Same image with 4:2:0 chroma subsampling (2x2 Y sampling).
    const std::uint8_t quad420_jpg[] = {
        255,216,255,254,0,15,76,97,118,99,54,49,46,51,46,49,
        48,48,0,255,219,0,67,0,8,4,4,4,4,4,5,5,
        5,5,5,5,6,6,6,6,6,6,6,6,6,6,6,6,
        6,7,7,7,8,8,8,7,7,7,6,6,7,7,8,8,
        8,8,9,9,9,8,8,8,8,9,9,10,10,10,12,12,
        11,11,14,14,14,17,17,20,255,196,0,95,0,1,1,1,
        0,0,0,0,0,0,0,0,0,0,0,0,0,7,6,8,
        1,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        0,0,16,1,0,0,0,0,0,0,0,0,0,0,0,0,
        0,0,0,0,17,0,1,3,2,2,11,1,0,0,0,0,
        0,0,0,0,0,20,17,21,18,7,19,98,0,4,66,68,
        97,65,5,37,23,22,2,100,35,255,192,0,17,8,0,16,
        0,16,3,1,34,0,2,17,0,3,17,0,255,218,0,12,
        3,1,0,2,17,3,17,0,63,0,139,37,1,155,136,169,
        148,55,199,26,186,241,36,25,176,91,133,171,31,95,186,172,
        247,34,101,88,57,151,122,25,63,38,54,115,245,141,32,225,
        176,232,240,182,54,41,79,130,103,255,217,
    };
    require(roe::DecodeImageBytes(quad420_jpg, sizeof(quad420_jpg), image, error),
            "subsampled 4:2:0 JPEG decodes");
    require(image.IsValid() && image.width == 16 && image.height == 16,
            "subsampled JPEG dimensions");
    require(corner_near(image, 2, 2, 255, 0, 0), "4:2:0 JPEG top-left quadrant is red");
    require(corner_near(image, 13, 2, 0, 255, 0), "4:2:0 JPEG top-right quadrant is green");
    require(corner_near(image, 2, 13, 0, 0, 255), "4:2:0 JPEG bottom-left quadrant is blue");
    require(corner_near(image, 13, 13, 255, 255, 255), "4:2:0 JPEG bottom-right quadrant is white");

    // Broken JPEGs are rejected and never partially decoded.
    require(!roe::DecodeImageBytes(quad_jpg, sizeof(quad_jpg) - 25, image, error) &&
                error.find("truncated") != std::string::npos,
            "truncated JPEG rejected");
    std::vector<std::uint8_t> corrupt(quad_jpg, quad_jpg + sizeof(quad_jpg));
    corrupt[200] ^= 0xFF; // inside entropy-coded scan data
    require(!roe::DecodeImageBytes(corrupt.data(), corrupt.size(), image, error),
            "corrupt JPEG scan data rejected");
    const std::uint8_t bad_marker_jpg[] = {255, 216, 0, 0, 0, 0};
    require(!roe::DecodeImageBytes(bad_marker_jpg, sizeof(bad_marker_jpg), image, error),
            "malformed JPEG marker stream rejected");
    const std::uint8_t empty_jpeg[] = {255, 216, 255, 217};
    require(!roe::DecodeImageBytes(empty_jpeg, sizeof(empty_jpeg), image, error),
            "JPEG without frame or scan rejected");
    // Absurd dimensions are rejected by the shared 8192-pixel cap before any
    // pixel allocation.
    const std::uint8_t huge_jpg[] = {
        255, 216, 255, 192, 0, 17, 8, 0x40, 0x00, 0x40, 0x00, 3,
        1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1, 255, 217};
    error.clear();
    require(!roe::DecodeImageBytes(huge_jpg, sizeof(huge_jpg), image, error),
            "huge-dimension JPEG rejected");
    require(error.find("maximum supported size") != std::string::npos,
            "huge JPEG rejected by the existing dimension cap");
}

void sprites2d() {
    // Model matrix: translate * rotateZ * scale(width, height, 1).
    std::array<float, 16> model{};
    std::string error;
    require(roe::BuildSpriteModelMatrix({1.0f, 2.0f, 0.0f}, 2.0f, 4.0f, 0.0f, model, &error),
            "sprite model matrix builds");
    require(model[0] == 2.0f && model[5] == 4.0f && model[12] == 1.0f &&
                model[13] == 2.0f && model[14] == 0.0f,
            "sprite model matrix carries position and size");
    require(roe::BuildSpriteModelMatrix({0.0f, 0.0f, 0.0f}, 2.0f, 4.0f, 90.0f, model, &error),
            "rotated sprite model matrix builds");
    require(std::fabs(model[0]) < 1e-5f && std::fabs(model[1] - 2.0f) < 1e-5f &&
                std::fabs(model[4] + 4.0f) < 1e-5f && std::fabs(model[5]) < 1e-5f,
            "sprite rotation rotates the quad around Z");
    error.clear();
    require(!roe::BuildSpriteModelMatrix({0.0f, 0.0f, 0.0f}, 0.0f, 1.0f, 0.0f, model, &error) &&
                error.find("sprite size") != std::string::npos,
            "sprite model matrix rejects zero size");
    error.clear();
    require(!roe::BuildSpriteModelMatrix({NAN, 0.0f, 0.0f}, 1.0f, 1.0f, 0.0f, model, &error),
            "sprite model matrix rejects NaN position");
    error.clear();
    require(!roe::BuildSpriteModelMatrix({0.0f, 0.0f, 0.0f}, 1.0f, 1.0f, 1e9f, model, &error),
            "sprite model matrix rejects out-of-range rotation");

    const auto quad = roe::MakeSpriteQuadVertices();
    const auto indices = roe::MakeSpriteQuadIndices();
    require(quad[0].u == 0.0f && quad[0].v == 0.0f && quad[0].y == 0.5f &&
                quad[2].u == 1.0f && quad[2].v == 1.0f && quad[2].x == 0.5f &&
                indices.size() == 6 && indices[0] == 0 && indices[5] == 3,
            "sprite quad geometry and UVs are defined");

    // Collection and z-order: ascending sort_order draws back to front; tie
    // keeps scene order so overlapping sprites composite deterministically.
    roe::Scene scene("SpriteRender");
    auto front = scene.CreateEntity("Front");
    auto back = scene.CreateEntity("Back");
    auto same = scene.CreateEntity("SameOrder");
    auto plain = scene.CreateEntity("NoSprite");
    (void)plain;
    front.LocalTransform()->position = {0.0f, 0.0f, 0.0f};
    back.LocalTransform()->position = {0.0f, 0.0f, 0.0f};
    same.LocalTransform()->position = {0.0f, 0.0f, 0.0f};
    roe::Sprite2D front_sprite;
    front_sprite.texture = "Assets/front.png";
    front_sprite.width = 1.0f;
    front_sprite.height = 1.0f;
    front_sprite.sort_order = 10;
    roe::Sprite2D back_sprite = front_sprite;
    back_sprite.texture = "Assets/back.png";
    back_sprite.sort_order = 1;
    roe::Sprite2D tie_sprite = front_sprite;
    tie_sprite.texture = "Assets/tie.png";
    tie_sprite.sort_order = 10;
    front.AddComponent<roe::Sprite2D>(front_sprite);
    back.AddComponent<roe::Sprite2D>(back_sprite);
    same.AddComponent<roe::Sprite2D>(tie_sprite);
    std::vector<roe::SpriteDrawItem> draws;
    require(roe::CollectSpriteDraws(scene, draws, &error), "sprites collected from scene");
    require(draws.size() == 3, "only Sprite2D entities are collected");
    require(draws[0].sort_order == 1 && draws[0].texture_reference == "Assets/back.png",
            "lowest order sprite draws first (behind)");
    require(draws[1].sort_order == 10 && draws[1].texture_reference == "Assets/front.png" &&
                draws[2].sort_order == 10 && draws[2].texture_reference == "Assets/tie.png",
            "higher order sprite draws last (in front); ties keep scene order");
    require(draws[1].entity == front.Id() && draws[2].entity == same.Id(),
            "z-order draw list maps back to entity ids");
    require(std::fabs(draws[0].model[12]) < 1e-5f && draws[0].model[0] == 1.0f,
            "collected sprite model matrix matches transform");
    // A swapped order puts the previously back sprite in front.
    front.GetComponent<roe::Sprite2D>()->sort_order = -3;
    require(roe::CollectSpriteDraws(scene.Entities(), draws, &error) &&
                draws[0].texture_reference == "Assets/front.png" &&
                draws[1].texture_reference == "Assets/back.png" &&
                draws[2].texture_reference == "Assets/tie.png",
            "changing sort_order changes draw order");

    // Invalid sprite data stops collection with a clear error.
    roe::Scene bad_scene("BadSprites");
    auto bad = bad_scene.CreateEntity("Bad");
    roe::Sprite2D bad_sprite = front_sprite;
    bad_sprite.width = NAN;
    bad.AddComponent<roe::Sprite2D>(bad_sprite);
    error.clear();
    require(!roe::CollectSpriteDraws(bad_scene, draws, &error) &&
                error.find("sprite size") != std::string::npos,
            "collection rejects NaN sprite size with a clear error");
    roe::Sprite2D escape_sprite = front_sprite;
    escape_sprite.texture = "../outside.png";
    bad.GetComponent<roe::Sprite2D>()->texture = escape_sprite.texture;
    bad.GetComponent<roe::Sprite2D>()->width = 1.0f;
    error.clear();
    require(!roe::CollectSpriteDraws(bad_scene, draws, &error) &&
                error.find("outside") != std::string::npos,
            "collection rejects escaping sprite texture with a clear error");
    bad.GetComponent<roe::Sprite2D>()->texture = "Assets/a.png";
    bad.LocalTransform()->rotation = {0.0f, 0.0f, 1e9f};
    error.clear();
    require(!roe::CollectSpriteDraws(bad_scene, draws, &error) &&
                error.find("rotation") != std::string::npos,
            "collection rejects out-of-range sprite rotation");

    // Sprite texture loading uses the existing PNG/JPEG/BMP/PPM loader and
    // only accepts files inside <project>/Assets/.
    namespace fs = std::filesystem;
    const fs::path temp = fs::temp_directory_path() / "roe-sprite-render-tests";
    fs::remove_all(temp);
    fs::create_directories(temp / "Assets");
    auto write_bytes = [](const fs::path& path, const void* data, std::size_t size) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        return static_cast<bool>(out);
    };
    const char ppm[] = "P6\n2 2\n255\n\xff\x00\x00\x00\xff\x00\x00\x00\xff\xff\xff\xff";
    require(write_bytes(temp / "Assets" / "swatch.ppm", ppm, sizeof(ppm) - 1),
            "write sprite PPM fixture");
    const std::uint8_t rgba_png[] = {
        137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,2,8,6,0,0,0,
        114,182,13,36,0,0,0,23,73,68,65,84,120,156,5,193,1,1,0,0,0,130,32,166,247,
        220,64,36,67,149,14,66,212,8,121,130,89,202,98,0,0,0,0,73,69,78,68,174,66,96,130};
    require(write_bytes(temp / "Assets" / "swatch.png", rgba_png, sizeof(rgba_png)),
            "write sprite PNG fixture");
    const std::uint8_t quad_jpg[] = {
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
        86,148,88,84,20,154,223,255,217};
    require(write_bytes(temp / "Assets" / "swatch.jpg", quad_jpg, sizeof(quad_jpg)),
            "write sprite JPEG fixture");
    {
        // 2x2 24-bit bottom-up BMP (reuse the same layout as the Vulkan test).
        std::vector<std::uint8_t> buf(54 + 8 * 2, 0);
        buf[0] = 'B'; buf[1] = 'M';
        buf[2] = static_cast<std::uint8_t>(buf.size());
        buf[10] = 54; buf[14] = 40;
        buf[18] = 2; buf[22] = 2; buf[26] = 1; buf[28] = 24;
        const std::uint8_t bottom_row[6] = {0, 255, 255, 0, 0, 0};
        const std::uint8_t top_row[6] = {255, 255, 0, 255, 0, 255};
        std::copy(bottom_row, bottom_row + 6, buf.begin() + 54);
        std::copy(top_row, top_row + 6, buf.begin() + 62);
        require(write_bytes(temp / "Assets" / "swatch.bmp", buf.data(), buf.size()),
                "write sprite BMP fixture");
    }
    struct Fixture { const char* ref; std::uint32_t w, h; };
    const Fixture fixtures[] = {{"Assets/swatch.ppm", 2, 2},
                                {"Assets/swatch.png", 2, 2},
                                {"Assets/swatch.jpg", 16, 16},
                                {"Assets/swatch.bmp", 2, 2}};
    for (const auto& fixture : fixtures) {
        roe::ImageData image;
        error.clear();
        require(roe::LoadSpriteImage(temp.string(), fixture.ref, image, &error),
                "sprite image loads through the existing decoder");
        require(image.IsValid() && image.width == fixture.w && image.height == fixture.h,
                "sprite image has the expected dimensions");
    }
    {
        roe::ImageData image;
        error.clear();
        require(roe::LoadSpriteImage(temp.string(), "swatch.ppm", image, &error),
                "bare sprite texture name resolves under Assets/");
        require(roe::LoadSpriteImage(temp.string(), "Assets/sub/../swatch.ppm", image, &error) == false,
                "traversal inside a sprite reference is rejected");
    }
    {
        const fs::path outside = temp / "outside.ppm";
        require(write_bytes(outside, ppm, sizeof(ppm) - 1), "write outside fixture");
        roe::ImageData image;
        error.clear();
        require(!roe::LoadSpriteImage(temp.string(), "../outside.ppm", image, &error) &&
                    error.find("outside") != std::string::npos,
                "sprite parent traversal rejected with outside error");
        error.clear();
        require(!roe::LoadSpriteImage(temp.string(), outside.string(), image, &error) &&
                    error.find("outside") != std::string::npos,
                "absolute sprite path rejected with outside error");
        error.clear();
        require(!roe::LoadSpriteImage(temp.string(), "Assets/missing.png", image, &error) &&
                    !error.empty(),
                "missing sprite image rejected with an error");
        error.clear();
        require(!roe::LoadSpriteImage(temp.string(), "Assets/bad.tga", image, &error) &&
                    error.find("unsupported") != std::string::npos,
                "unsupported sprite image format rejected");
        const char broken[] = "not an image";
        require(write_bytes(temp / "Assets" / "broken.png", broken, sizeof(broken) - 1),
                "write broken sprite fixture");
        error.clear();
        require(!roe::LoadSpriteImage(temp.string(), "Assets/broken.png", image, &error) &&
                    !error.empty(),
                "undecodable sprite image rejected with an error");
#ifndef _WIN32
        std::error_code ec;
        fs::create_symlink(outside, temp / "Assets" / "link.ppm", ec);
        if (!ec) {
            error.clear();
            require(!roe::LoadSpriteImage(temp.string(), "Assets/link.ppm", image, &error) &&
                        error.find("outside") != std::string::npos,
                    "symlink escaping Assets/ rejected for sprites");
        }
#endif
    }
    fs::remove_all(temp);
}


void sprite_framing_and_text() {
    // Wide sprite: height must grow so width fits the aspect.
    roe::SpriteBounds2D wide;
    wide.Include(0.0f, 0.0f, 10.0f, 0.5f, 0.0f); // 20 x 1
    require(std::fabs(wide.Width() - 20.0f) < 1e-5f, "wide bounds width");
    const float wide_height =
        roe::OrthographicHeightForBounds(wide, 16.0f / 9.0f, 1.25f);
    require(wide_height * (16.0f / 9.0f) >= 20.0f,
            "wide sprite fits horizontally (not cropped)");
    // Rotated 90 degrees: extents swap.
    roe::SpriteBounds2D rotated;
    rotated.Include(0.0f, 0.0f, 10.0f, 0.5f, 1.5707963f);
    require(std::fabs(rotated.Width() - 1.0f) < 1e-4f &&
                std::fabs(rotated.Height() - 20.0f) < 1e-4f,
            "rotated sprite extents swap");
    // Rotated 45 degrees: both axes grow.
    roe::SpriteBounds2D diagonal;
    diagonal.Include(0.0f, 0.0f, 1.0f, 1.0f, 0.7853981f);
    require(diagonal.Width() > 2.8f && diagonal.Height() > 2.8f,
            "diagonal sprite bounds grow");
    // Union + center.
    roe::SpriteBounds2D two;
    two.Include(-5.0f, 0.0f, 1.0f, 1.0f, 0.0f);
    two.Include(5.0f, 2.0f, 1.0f, 1.0f, 0.0f);
    require(std::fabs(two.CenterX()) < 1e-5f &&
                std::fabs(two.CenterY() - 1.0f) < 1e-5f,
            "bounds union center");
    // Degenerate input stays positive/finite.
    roe::SpriteBounds2D empty;
    const float fallback = roe::OrthographicHeightForBounds(empty, 0.0f);
    require(std::isfinite(fallback) && fallback > 0.0f,
            "empty bounds framing fallback");

    // Text image generation from the built-in glyph table.
    roe::ImageData image;
    std::string error;
    require(roe::RenderTextImage("WIN 100!", image, &error) && image.IsValid(),
            "text image generated");
    require(image.height == roe::kTextGlyphPixelHeight * 4,
            "text image height");
    std::size_t lit = 0;
    for (std::size_t i = 3; i < image.pixels.size(); i += 4) {
        if (image.pixels[i] == 255) ++lit;
    }
    require(lit > 100, "text glyphs have filled pixels");
    require(std::fabs(roe::TextWorldWidth("WIN", 1.0f) - 11.0f / 5.0f) < 1e-5f,
            "text world width");
    error.clear();
    require(!roe::RenderTextImage("", image, &error) && !error.empty(),
            "empty text rejected");
    // Japanese text is not supported yet and must say so.
    error.clear();
    require(!roe::RenderTextImage("\xe3\x81\x82", image, &error) &&
                error.find("Japanese") != std::string::npos,
            "Japanese text rejected with honest error");

    // Text collects through the same sorted draw path as sprites.
    roe::Scene scene("TextDraws");
    roe::Entity label = scene.CreateEntity("Label");
    roe::Text2D text;
    text.text = "SCORE 10";
    text.size = 0.5f;
    text.sort_order = 10;
    text.color = {1.0f, 0.9f, 0.2f, 1.0f};
    label.AddComponent<roe::Text2D>(text);
    roe::Entity picture = scene.CreateEntity("Picture");
    roe::Sprite2D sprite;
    sprite.texture = "Assets/pic.png";
    sprite.width = 2.0f;
    sprite.height = 1.0f;
    sprite.sort_order = 1;
    picture.AddComponent<roe::Sprite2D>(sprite);
    std::vector<roe::Entity> entities{label, picture};
    std::vector<roe::SpriteDrawItem> draws;
    error.clear();
    require(roe::CollectSpriteDraws(entities, draws, &error) &&
                draws.size() == 2,
            "sprite+text draws collected");
    require(!draws[0].is_text && draws[1].is_text,
            "text sorts after lower-order sprite");
    require(draws[1].generated_image.IsValid() &&
                draws[1].text_content == "SCORE 10",
            "text draw carries generated image");
    require(std::fabs(draws[1].base_color[1] - 0.9f) < 1e-6f,
            "text draw color");
}

int main() {
    png_decoding();
    jpg_decoding();
    ppm_crlf_header();
    resource_lifecycle();
    invalid_descriptors();
    command_recording();
    sprites2d();
    sprite_framing_and_text();
    std::cout << "All ROE renderer foundation tests passed.\n";
}
