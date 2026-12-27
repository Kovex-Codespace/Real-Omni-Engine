#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace roe {

// Decoded 8-bit RGBA image in top-to-bottom row order (ready for GPU upload).
struct ImageData {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels; // width * height * 4 bytes

    bool IsValid() const noexcept {
        return width > 0 && height > 0 &&
               pixels.size() == static_cast<std::size_t>(width) * height * 4;
    }
    void Clear() noexcept {
        width = 0;
        height = 0;
        pixels.clear();
    }
};

// Lightweight zero-dependency image loader.
// Currently supports:
//   - PPM (P6 binary RGB, maxval 255)
//   - BMP (uncompressed BI_RGB, 24-bit BGR and 32-bit BGRA, top-down or bottom-up)
// Compressed formats (PNG, JPEG, WebP, RLE BMP) are intentionally not bundled here.
bool DecodeImageBytes(const std::uint8_t* data, std::size_t size, ImageData& out,
                      std::string& error);
bool LoadImageFile(const std::string& path, ImageData& out, std::string& error);

} // namespace roe
