#include "roe_image.h"

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>

namespace roe {
namespace {

constexpr std::uint32_t kMaxImageDimension = 8192;
constexpr std::size_t kMaxImageBytes = 256u * 1024u * 1024u; // 256 MiB decoded RGBA cap

std::uint16_t ReadU16LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8);
}

std::uint32_t ReadU32LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::int32_t ReadI32LE(const std::uint8_t* p) noexcept {
    return static_cast<std::int32_t>(ReadU32LE(p));
}

bool ValidateDimensions(std::uint32_t width, std::uint32_t height, std::string& error) {
    if (width == 0 || height == 0) {
        error = "image dimensions must be non-zero";
        return false;
    }
    if (width > kMaxImageDimension || height > kMaxImageDimension) {
        error = "image dimensions exceed maximum supported size (8192)";
        return false;
    }
    const std::uint64_t total = static_cast<std::uint64_t>(width) * height * 4u;
    if (total > kMaxImageBytes || total > std::numeric_limits<std::size_t>::max()) {
        error = "decoded image exceeds maximum memory limit";
        return false;
    }
    return true;
}

bool ReadPpmToken(const std::uint8_t* data, std::size_t size, std::size_t& pos,
                  std::string& token) {
    token.clear();
    while (pos < size) {
        const unsigned char c = data[pos];
        if (std::isspace(c)) {
            ++pos;
            continue;
        }
        if (c == '#') {
            while (pos < size && data[pos] != '\n') ++pos;
            continue;
        }
        break;
    }
    while (pos < size) {
        const unsigned char c = data[pos];
        if (std::isspace(c) || c == '#') break;
        token.push_back(static_cast<char>(c));
        ++pos;
    }
    return !token.empty();
}

bool ParseU32Token(const std::string& token, std::uint32_t& out) noexcept {
    if (token.empty()) return false;
    std::uint64_t value = 0;
    for (char c : token) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + static_cast<std::uint64_t>(c - '0');
        if (value > std::numeric_limits<std::uint32_t>::max()) return false;
    }
    out = static_cast<std::uint32_t>(value);
    return true;
}

bool DecodePpmP6(const std::uint8_t* data, std::size_t size, ImageData& out,
                 std::string& error) {
    std::size_t pos = 0;
    std::string token;
    if (!ReadPpmToken(data, size, pos, token) || token != "P6") {
        error = "unsupported PPM header (only binary P6 is supported)";
        return false;
    }
    std::uint32_t width = 0, height = 0, maxval = 0;
    if (!ReadPpmToken(data, size, pos, token) || !ParseU32Token(token, width) ||
        !ReadPpmToken(data, size, pos, token) || !ParseU32Token(token, height) ||
        !ReadPpmToken(data, size, pos, token) || !ParseU32Token(token, maxval)) {
        error = "malformed PPM header";
        return false;
    }
    if (maxval != 255) {
        error = "unsupported PPM maxval (only 255 is supported)";
        return false;
    }
    if (!ValidateDimensions(width, height, error)) return false;
    if (pos >= size || !std::isspace(data[pos])) {
        error = "missing whitespace before PPM pixel data";
        return false;
    }
    // One whitespace separates header from binary pixel data; a CRLF pair
    // (Windows-written PPM) counts as that single separator.
    if (data[pos] == '\r' && pos + 1 < size && data[pos + 1] == '\n') {
        pos += 2;
    } else {
        ++pos;
    }

    const std::size_t pixel_count = static_cast<std::size_t>(width) * height;
    const std::size_t rgb_bytes = pixel_count * 3;
    if (size - pos < rgb_bytes) {
        error = "PPM image data is truncated";
        return false;
    }

    out.width = width;
    out.height = height;
    out.pixels.resize(pixel_count * 4);
    const std::uint8_t* src = data + pos;
    for (std::size_t i = 0; i < pixel_count; ++i) {
        out.pixels[i * 4 + 0] = src[i * 3 + 0];
        out.pixels[i * 4 + 1] = src[i * 3 + 1];
        out.pixels[i * 4 + 2] = src[i * 3 + 2];
        out.pixels[i * 4 + 3] = 255;
    }
    error.clear();
    return true;
}

bool DecodeBmp(const std::uint8_t* data, std::size_t size, ImageData& out,
               std::string& error) {
    if (size < 54 || data[0] != 'B' || data[1] != 'M') {
        error = "malformed BMP header";
        return false;
    }
    const std::uint32_t pixel_offset = ReadU32LE(data + 10);
    const std::uint32_t dib_size = ReadU32LE(data + 14);
    if (dib_size < 40 || size < 14 + static_cast<std::size_t>(dib_size)) {
        error = "unsupported BMP DIB header (expected BITMAPINFOHEADER or larger)";
        return false;
    }
    const std::int32_t raw_width = ReadI32LE(data + 18);
    const std::int32_t raw_height = ReadI32LE(data + 22);
    const std::uint16_t planes = ReadU16LE(data + 26);
    const std::uint16_t bpp = ReadU16LE(data + 28);
    const std::uint32_t compression = ReadU32LE(data + 30);

    if (planes != 1) {
        error = "unsupported BMP plane count";
        return false;
    }
    if (raw_width <= 0 || raw_height == 0 ||
        raw_height == std::numeric_limits<std::int32_t>::min()) {
        error = "invalid BMP dimensions";
        return false;
    }
    if (bpp != 24 && bpp != 32) {
        error = "unsupported BMP bit depth (only 24-bit and 32-bit are supported)";
        return false;
    }
    // BI_RGB (0) for 24/32-bit; also accept BI_BITFIELDS (3) only if standard
    // header reports uncompressed BGRA? Keep strict: BI_RGB (0) only.
    if (compression != 0) {
        error = "unsupported BMP compression (only uncompressed BI_RGB is supported)";
        return false;
    }

    const bool top_down = raw_height < 0;
    const std::uint32_t width = static_cast<std::uint32_t>(raw_width);
    const std::uint32_t height = static_cast<std::uint32_t>(top_down ? -raw_height : raw_height);
    if (!ValidateDimensions(width, height, error)) return false;

    const std::size_t bytes_per_pixel = bpp / 8u;
    const std::size_t row_bytes =
        ((static_cast<std::size_t>(width) * bytes_per_pixel) + 3u) & ~static_cast<std::size_t>(3);
    const std::uint64_t required = static_cast<std::uint64_t>(row_bytes) * height;
    if (pixel_offset > size || static_cast<std::uint64_t>(size - pixel_offset) < required) {
        error = "BMP image data is truncated";
        return false;
    }

    out.width = width;
    out.height = height;
    out.pixels.resize(static_cast<std::size_t>(width) * height * 4);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint32_t src_row = top_down ? y : (height - 1u - y);
        const std::uint8_t* src = data + pixel_offset + static_cast<std::size_t>(src_row) * row_bytes;
        std::uint8_t* dst = out.pixels.data() + static_cast<std::size_t>(y) * width * 4;
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint8_t b = src[x * bytes_per_pixel + 0];
            const std::uint8_t g = src[x * bytes_per_pixel + 1];
            const std::uint8_t r = src[x * bytes_per_pixel + 2];
            const std::uint8_t a = bytes_per_pixel == 4 ? src[x * 4 + 3] : 255;
            dst[x * 4 + 0] = r;
            dst[x * 4 + 1] = g;
            dst[x * 4 + 2] = b;
            dst[x * 4 + 3] = a;
        }
    }
    error.clear();
    return true;
}

} // namespace

bool DecodeImageBytes(const std::uint8_t* data, std::size_t size, ImageData& out,
                      std::string& error) {
    out.Clear();
    if (!data || size < 2) {
        error = "image data is empty or too small";
        return false;
    }
    if (data[0] == 'P' && data[1] == '6') {
        return DecodePpmP6(data, size, out, error);
    }
    if (data[0] == 'B' && data[1] == 'M') {
        return DecodeBmp(data, size, out, error);
    }
    error = "unsupported image format (supported: uncompressed BMP 24/32-bit, binary PPM P6)";
    return false;
}

bool LoadImageFile(const std::string& path, ImageData& out, std::string& error) {
    out.Clear();
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) {
        error = "could not open image file: " + path;
        return false;
    }
    const std::streampos end_pos = input.tellg();
    if (end_pos <= 0 || static_cast<std::uint64_t>(end_pos) > kMaxImageBytes) {
        error = "image file is empty or exceeds size limit: " + path;
        return false;
    }
    const auto file_size = static_cast<std::size_t>(end_pos);
    std::vector<std::uint8_t> bytes(file_size);
    input.seekg(0, std::ios::beg);
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(file_size));
    if (!input) {
        error = "failed while reading image file: " + path;
        return false;
    }
    return DecodeImageBytes(bytes.data(), bytes.size(), out, error);
}

} // namespace roe
