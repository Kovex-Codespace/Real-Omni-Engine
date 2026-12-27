#include "roe_image.h"
#include "roe_renderer.h"

#include <cstdlib>
#include <iostream>
#include <cstdint>
#include <stdexcept>
#include <string>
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

int main() {
    ppm_crlf_header();
    resource_lifecycle();
    invalid_descriptors();
    command_recording();
    std::cout << "All ROE renderer foundation tests passed.\n";
}
