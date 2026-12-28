#include "roe_image.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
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

// ---- PNG (own decoder, no external dependency) ---------------------------
// Supports color types 0/2/3/4/6, bit depths 1/2/4/8/16 as allowed per
// type, Adam7 interlace, PLTE/tRNS. IDAT is a zlib stream; the DEFLATE
// inflate below is bounded by the exact expected raw size, so a hostile
// file cannot expand past the dimension/memory caps validated up front.

std::uint32_t ReadU32BE(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) |
           static_cast<std::uint32_t>(p[3]);
}

std::uint32_t PngCrc32(const std::uint8_t* data, std::size_t size) noexcept {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc ^ 0xFFFFFFFFu;
}

struct BitReader {
    const std::uint8_t* data;
    std::size_t size;
    std::size_t pos = 0;
    std::uint32_t bitbuf = 0;
    int bitcnt = 0;
    bool ok = true;
    std::uint32_t Bits(int count) {
        while (bitcnt < count) {
            if (pos >= size) { ok = false; return 0; }
            bitbuf |= static_cast<std::uint32_t>(data[pos++]) << bitcnt;
            bitcnt += 8;
        }
        const std::uint32_t value = bitbuf & ((count == 32) ? 0xFFFFFFFFu : ((1u << count) - 1u));
        bitbuf >>= count;
        bitcnt -= count;
        return value;
    }
    void AlignByte() {
        const int drop = bitcnt % 8;
        bitbuf >>= drop;
        bitcnt -= drop;
    }
};

struct Huffman {
    // Canonical Huffman decoding by counting (small tables, simple code).
    std::uint16_t counts[16]{};
    std::vector<std::uint16_t> symbols;
    bool Build(const std::uint8_t* lengths, std::size_t count) {
        for (int i = 0; i < 16; ++i) counts[i] = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (lengths[i] > 15) return false;
            counts[lengths[i]]++;
        }
        if (counts[0] == count) return false; // no codes at all
        // Reject over-subscribed / incomplete codes (single-code case allowed).
        int left = 1;
        for (int len = 1; len <= 15; ++len) {
            left <<= 1;
            left -= counts[len];
            if (left < 0) return false;
        }
        std::uint16_t offsets[16]{};
        offsets[1] = 0;
        for (int len = 1; len < 15; ++len)
            offsets[len + 1] = static_cast<std::uint16_t>(offsets[len] + counts[len]);
        symbols.assign(count, 0);
        for (std::size_t sym = 0; sym < count; ++sym)
            if (lengths[sym] != 0) symbols[offsets[lengths[sym]]++] = static_cast<std::uint16_t>(sym);
        return true;
    }
    int Decode(BitReader& reader) const {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len <= 15; ++len) {
            code |= static_cast<int>(reader.Bits(1));
            if (!reader.ok) return -1;
            const int count = counts[len];
            if (code - first < count) return symbols[static_cast<std::size_t>(index + (code - first))];
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return -1;
    }
};

bool InflateBlocks(BitReader& reader, std::vector<std::uint8_t>& out,
                   std::size_t expected_size, std::string& error) {
    static constexpr std::uint16_t kLengthBase[] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,
        131,163,195,227,258};
    static constexpr std::uint8_t kLengthExtra[] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static constexpr std::uint16_t kDistBase[] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,
        1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static constexpr std::uint8_t kDistExtra[] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    for (;;) {
        const std::uint32_t final_block = reader.Bits(1);
        const std::uint32_t type = reader.Bits(2);
        if (!reader.ok) { error = "truncated PNG compressed data"; return false; }
        if (type == 0) {
            reader.AlignByte();
            // Stored block: LEN/NLEN then raw bytes. After alignment the
            // bit buffer holds whole bytes already read from the stream.
            auto next_byte = [&]() -> int {
                if (reader.bitcnt >= 8) {
                    const int v = static_cast<int>(reader.bitbuf & 0xFFu);
                    reader.bitbuf >>= 8; reader.bitcnt -= 8; return v;
                }
                if (reader.pos >= reader.size) return -1;
                return reader.data[reader.pos++];
            };
            const int lo = next_byte(), hi = next_byte();
            const int nlo = next_byte(), nhi = next_byte();
            if (lo < 0 || hi < 0 || nlo < 0 || nhi < 0) {
                error = "truncated PNG stored block"; return false;
            }
            const std::uint32_t len = static_cast<std::uint32_t>(lo | (hi << 8));
            const std::uint32_t nlen = static_cast<std::uint32_t>(nlo | (nhi << 8));
            if (len != (nlen ^ 0xFFFFu)) { error = "corrupt PNG stored block"; return false; }
            if (out.size() + len > expected_size) {
                error = "PNG compressed data expands past expected size"; return false;
            }
            for (std::uint32_t i = 0; i < len; ++i) {
                const int v = next_byte();
                if (v < 0) { error = "truncated PNG stored block"; return false; }
                out.push_back(static_cast<std::uint8_t>(v));
            }
        } else if (type == 1 || type == 2) {
            Huffman lit, dist;
            if (type == 1) {
                std::uint8_t lit_lengths[288], dist_lengths[32];
                for (int i = 0; i < 288; ++i)
                    lit_lengths[i] = static_cast<std::uint8_t>(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
                for (int i = 0; i < 32; ++i) dist_lengths[i] = 5;
                if (!lit.Build(lit_lengths, 288) || !dist.Build(dist_lengths, 32)) {
                    error = "corrupt PNG fixed Huffman table"; return false;
                }
            } else {
                const std::size_t hlit = reader.Bits(5) + 257;
                const std::size_t hdist = reader.Bits(5) + 1;
                const std::size_t hclen = reader.Bits(4) + 4;
                if (!reader.ok || hlit > 288 || hdist > 32) {
                    error = "corrupt PNG dynamic Huffman header"; return false;
                }
                static constexpr std::uint8_t kOrder[] = {
                    16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
                std::uint8_t code_lengths[19]{};
                for (std::size_t i = 0; i < hclen; ++i)
                    code_lengths[kOrder[i]] = static_cast<std::uint8_t>(reader.Bits(3));
                Huffman code_huff;
                if (!reader.ok || !code_huff.Build(code_lengths, 19)) {
                    error = "corrupt PNG code-length table"; return false;
                }
                std::uint8_t lengths[288 + 32]{};
                std::size_t filled = 0;
                while (filled < hlit + hdist) {
                    const int sym = code_huff.Decode(reader);
                    if (sym < 0) { error = "corrupt PNG code lengths"; return false; }
                    if (sym < 16) {
                        lengths[filled++] = static_cast<std::uint8_t>(sym);
                    } else if (sym == 16) {
                        if (filled == 0) { error = "corrupt PNG code lengths"; return false; }
                        const std::uint8_t prev = lengths[filled - 1];
                        const std::size_t repeat = 3 + reader.Bits(2);
                        if (filled + repeat > hlit + hdist) {
                            error = "corrupt PNG code lengths"; return false;
                        }
                        for (std::size_t r = 0; r < repeat; ++r) lengths[filled++] = prev;
                    } else {
                        const std::size_t repeat = sym == 17 ? 3 + reader.Bits(3)
                                                             : 11 + reader.Bits(7);
                        if (filled + repeat > hlit + hdist) {
                            error = "corrupt PNG code lengths"; return false;
                        }
                        filled += repeat; // zeros already
                    }
                }
                if (!lit.Build(lengths, hlit) || !dist.Build(lengths + hlit, hdist)) {
                    error = "corrupt PNG dynamic Huffman table"; return false;
                }
            }
            for (;;) {
                const int sym = lit.Decode(reader);
                if (sym < 0) { error = "corrupt PNG compressed data"; return false; }
                if (sym == 256) break;
                if (sym < 256) {
                    if (out.size() + 1 > expected_size) {
                        error = "PNG compressed data expands past expected size"; return false;
                    }
                    out.push_back(static_cast<std::uint8_t>(sym));
                    continue;
                }
                const int li = sym - 257;
                if (li >= 29) { error = "corrupt PNG length code"; return false; }
                const std::size_t length =
                    kLengthBase[li] + reader.Bits(kLengthExtra[li]);
                const int dsym = dist.Decode(reader);
                if (dsym < 0 || dsym >= 30) { error = "corrupt PNG distance code"; return false; }
                const std::size_t distance =
                    kDistBase[dsym] + reader.Bits(kDistExtra[dsym]);
                if (!reader.ok || distance > out.size()) {
                    error = "corrupt PNG back-reference"; return false;
                }
                if (out.size() + length > expected_size) {
                    error = "PNG compressed data expands past expected size"; return false;
                }
                for (std::size_t i = 0; i < length; ++i)
                    out.push_back(out[out.size() - distance]);
            }
        } else {
            error = "corrupt PNG compressed data (reserved block type)";
            return false;
        }
        if (final_block) break;
    }
    return true;
}

bool DecodePng(const std::uint8_t* data, std::size_t size, ImageData& out,
               std::string& error) {
    static constexpr std::uint8_t kSignature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (size < 8 || std::memcmp(data, kSignature, 8) != 0) {
        error = "malformed PNG signature";
        return false;
    }
    std::uint32_t width = 0, height = 0;
    int bit_depth = 0, color_type = -1, interlace = 0;
    bool have_ihdr = false, have_iend = false;
    std::vector<std::uint8_t> palette, trns, idat;
    std::size_t pos = 8;
    while (pos + 12 <= size) {
        const std::uint32_t chunk_len = ReadU32BE(data + pos);
        const std::uint8_t* type = data + pos + 4;
        if (static_cast<std::uint64_t>(pos) + 12 + chunk_len > size) {
            error = "truncated PNG chunk";
            return false;
        }
        const std::uint8_t* chunk = data + pos + 8;
        const std::uint32_t stored_crc = ReadU32BE(chunk + chunk_len);
        if (PngCrc32(type, 4 + chunk_len) != stored_crc) {
            error = "corrupt PNG chunk (CRC mismatch)";
            return false;
        }
        auto is = [&](const char* name) { return std::memcmp(type, name, 4) == 0; };
        if (is("IHDR")) {
            if (have_ihdr || chunk_len != 13) { error = "malformed PNG IHDR"; return false; }
            have_ihdr = true;
            width = ReadU32BE(chunk);
            height = ReadU32BE(chunk + 4);
            bit_depth = chunk[8];
            color_type = chunk[9];
            interlace = chunk[12];
            if (chunk[10] != 0 || chunk[11] != 0 || interlace > 1) {
                error = "unsupported PNG compression/filter/interlace method";
                return false;
            }
            if (!ValidateDimensions(width, height, error)) return false;
        } else if (is("PLTE")) {
            if (chunk_len % 3 != 0 || chunk_len > 768) {
                error = "malformed PNG palette"; return false;
            }
            palette.assign(chunk, chunk + chunk_len);
        } else if (is("tRNS")) {
            trns.assign(chunk, chunk + chunk_len);
        } else if (is("IDAT")) {
            if (idat.size() + chunk_len > kMaxImageBytes) {
                error = "PNG compressed data exceeds size limit"; return false;
            }
            idat.insert(idat.end(), chunk, chunk + chunk_len);
        } else if (is("IEND")) {
            have_iend = true;
            break;
        }
        pos += 12 + chunk_len;
    }
    if (!have_ihdr || !have_iend || idat.size() < 2) {
        error = "incomplete PNG file";
        return false;
    }
    const int channels = color_type == 0 ? 1 : color_type == 2 ? 3
                         : color_type == 3 ? 1 : color_type == 4 ? 2
                         : color_type == 6 ? 4 : 0;
    const bool depth_ok =
        (color_type == 0 && (bit_depth == 1 || bit_depth == 2 || bit_depth == 4 ||
                             bit_depth == 8 || bit_depth == 16)) ||
        (color_type == 3 && (bit_depth == 1 || bit_depth == 2 || bit_depth == 4 ||
                             bit_depth == 8)) ||
        ((color_type == 2 || color_type == 4 || color_type == 6) &&
         (bit_depth == 8 || bit_depth == 16));
    if (channels == 0 || !depth_ok) {
        error = "unsupported PNG color type / bit depth combination";
        return false;
    }
    if (color_type == 3 && palette.empty()) {
        error = "PNG palette image is missing its palette";
        return false;
    }
    const int bits_per_pixel = channels * bit_depth;
    struct Pass { std::uint32_t x0, y0, dx, dy; };
    static constexpr Pass kAdam7[7] = {{0,0,8,8},{4,0,8,8},{0,4,4,8},{2,0,4,4},
                                       {0,2,2,4},{1,0,2,2},{0,1,1,2}};
    const Pass single{0, 0, 1, 1};
    const Pass* passes = interlace ? kAdam7 : &single;
    const int pass_count = interlace ? 7 : 1;
    auto pass_dims = [&](const Pass& p, std::uint32_t& pw, std::uint32_t& ph) {
        pw = width > p.x0 ? (width - p.x0 + p.dx - 1) / p.dx : 0;
        ph = height > p.y0 ? (height - p.y0 + p.dy - 1) / p.dy : 0;
    };
    std::uint64_t expected = 0;
    for (int i = 0; i < pass_count; ++i) {
        std::uint32_t pw = 0, ph = 0;
        pass_dims(passes[i], pw, ph);
        if (pw == 0 || ph == 0) continue;
        const std::uint64_t row_bytes =
            (static_cast<std::uint64_t>(pw) * bits_per_pixel + 7) / 8;
        expected += (1 + row_bytes) * ph;
    }
    if (expected > kMaxImageBytes * 2ull) {
        error = "decoded PNG exceeds maximum memory limit";
        return false;
    }
    // zlib header: CM=8, check bits, no preset dictionary.
    if ((idat[0] & 0x0F) != 8 || ((idat[0] << 8) + idat[1]) % 31 != 0 ||
        (idat[1] & 0x20)) {
        error = "unsupported PNG zlib stream";
        return false;
    }
    std::vector<std::uint8_t> raw;
    raw.reserve(static_cast<std::size_t>(expected));
    BitReader reader{idat.data() + 2, idat.size() - 2};
    if (!InflateBlocks(reader, raw, static_cast<std::size_t>(expected), error))
        return false;
    if (raw.size() != expected) {
        error = "PNG pixel data has unexpected size";
        return false;
    }
    // Adler-32 trailer follows the deflate stream at the next byte boundary.
    reader.AlignByte();
    std::uint8_t trailer[4]{};
    int trailer_bytes = 0;
    while (trailer_bytes < 4) {
        if (reader.bitcnt >= 8) {
            trailer[trailer_bytes++] = static_cast<std::uint8_t>(reader.bitbuf & 0xFFu);
            reader.bitbuf >>= 8; reader.bitcnt -= 8;
        } else if (reader.pos < reader.size) {
            trailer[trailer_bytes++] = reader.data[reader.pos++];
        } else break;
    }
    if (trailer_bytes == 4) {
        std::uint32_t a = 1, b = 0;
        for (std::uint8_t v : raw) { a = (a + v) % 65521; b = (b + a) % 65521; }
        if (((b << 16) | a) != ReadU32BE(trailer)) {
            error = "corrupt PNG compressed data (Adler-32 mismatch)";
            return false;
        }
    }

    out.width = width;
    out.height = height;
    out.pixels.assign(static_cast<std::size_t>(width) * height * 4, 0);
    const std::size_t filter_bpp =
        static_cast<std::size_t>((bits_per_pixel + 7) / 8);
    std::size_t raw_pos = 0;
    std::vector<std::uint8_t> prev_row, cur_row;
    for (int i = 0; i < pass_count; ++i) {
        std::uint32_t pw = 0, ph = 0;
        pass_dims(passes[i], pw, ph);
        if (pw == 0 || ph == 0) continue;
        const std::size_t row_bytes =
            (static_cast<std::size_t>(pw) * bits_per_pixel + 7) / 8;
        prev_row.assign(row_bytes, 0);
        for (std::uint32_t row = 0; row < ph; ++row) {
            const std::uint8_t filter = raw[raw_pos++];
            cur_row.assign(raw.begin() + static_cast<std::ptrdiff_t>(raw_pos),
                           raw.begin() + static_cast<std::ptrdiff_t>(raw_pos + row_bytes));
            raw_pos += row_bytes;
            for (std::size_t x = 0; x < row_bytes; ++x) {
                const int left = x >= filter_bpp ? cur_row[x - filter_bpp] : 0;
                const int up = prev_row[x];
                const int up_left = x >= filter_bpp ? prev_row[x - filter_bpp] : 0;
                int predictor = 0;
                switch (filter) {
                    case 0: predictor = 0; break;
                    case 1: predictor = left; break;
                    case 2: predictor = up; break;
                    case 3: predictor = (left + up) / 2; break;
                    case 4: {
                        const int p = left + up - up_left;
                        const int pa = std::abs(p - left), pb = std::abs(p - up),
                                  pc = std::abs(p - up_left);
                        predictor = pa <= pb && pa <= pc ? left : pb <= pc ? up : up_left;
                        break;
                    }
                    default:
                        error = "unsupported PNG row filter";
                        out.Clear();
                        return false;
                }
                cur_row[x] = static_cast<std::uint8_t>(cur_row[x] + predictor);
            }
            auto sample = [&](std::uint32_t px, int channel) -> std::uint32_t {
                const std::size_t bit_pos =
                    (static_cast<std::size_t>(px) * channels + channel) * bit_depth;
                if (bit_depth == 8) return cur_row[bit_pos / 8];
                if (bit_depth == 16)
                    return (static_cast<std::uint32_t>(cur_row[bit_pos / 8]) << 8) |
                           cur_row[bit_pos / 8 + 1];
                const int shift = 8 - bit_depth - static_cast<int>(bit_pos % 8);
                return (cur_row[bit_pos / 8] >> shift) & ((1u << bit_depth) - 1u);
            };
            auto to8 = [&](std::uint32_t v) -> std::uint8_t {
                if (bit_depth == 8) return static_cast<std::uint8_t>(v);
                if (bit_depth == 16) return static_cast<std::uint8_t>(v >> 8);
                return static_cast<std::uint8_t>(v * 255u / ((1u << bit_depth) - 1u));
            };
            const std::uint32_t y = passes[i].y0 + row * passes[i].dy;
            for (std::uint32_t col = 0; col < pw; ++col) {
                const std::uint32_t x = passes[i].x0 + col * passes[i].dx;
                std::uint8_t* dst =
                    out.pixels.data() + (static_cast<std::size_t>(y) * width + x) * 4;
                if (color_type == 0) {
                    const std::uint32_t g = sample(col, 0);
                    dst[0] = dst[1] = dst[2] = to8(g);
                    dst[3] = 255;
                    if (trns.size() >= 2 &&
                        g == ((static_cast<std::uint32_t>(trns[0]) << 8) | trns[1]))
                        dst[3] = 0;
                } else if (color_type == 3) {
                    const std::uint32_t index = sample(col, 0);
                    if (index * 3 + 2 >= palette.size()) {
                        error = "PNG palette index out of range";
                        out.Clear();
                        return false;
                    }
                    dst[0] = palette[index * 3];
                    dst[1] = palette[index * 3 + 1];
                    dst[2] = palette[index * 3 + 2];
                    dst[3] = index < trns.size() ? trns[index] : 255;
                } else if (color_type == 2) {
                    const std::uint32_t r = sample(col, 0), g = sample(col, 1),
                                        b = sample(col, 2);
                    dst[0] = to8(r); dst[1] = to8(g); dst[2] = to8(b); dst[3] = 255;
                    if (trns.size() >= 6 &&
                        r == ((static_cast<std::uint32_t>(trns[0]) << 8) | trns[1]) &&
                        g == ((static_cast<std::uint32_t>(trns[2]) << 8) | trns[3]) &&
                        b == ((static_cast<std::uint32_t>(trns[4]) << 8) | trns[5]))
                        dst[3] = 0;
                } else if (color_type == 4) {
                    const std::uint8_t g = to8(sample(col, 0));
                    dst[0] = dst[1] = dst[2] = g;
                    dst[3] = to8(sample(col, 1));
                } else { // 6 RGBA
                    dst[0] = to8(sample(col, 0));
                    dst[1] = to8(sample(col, 1));
                    dst[2] = to8(sample(col, 2));
                    dst[3] = to8(sample(col, 3));
                }
            }
            prev_row = cur_row;
        }
    }
    error.clear();
    return true;
}

// ---- JPEG (own baseline sequential decoder, no external dependency) ------
// Supports 8-bit baseline/extended sequential DCT (SOF0/SOF1), Huffman
// coding, grayscale and YCbCr (1 or 3 components), 1..4 sampling factors and
// restart intervals. Progressive (SOF2), arithmetic coding and other sample
// precisions are rejected with a clear error. Dimensions and decoded memory
// use the same ValidateDimensions caps as PNG/BMP/PPM.

static constexpr int kJpegZigzag[64] = {
    0, 1, 8, 16, 9, 2, 3, 10,
    17, 24, 32, 25, 18, 11, 4, 5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63};

struct JpegHuffman {
    int min_code[17]{};
    int max_code[17]{};
    int val_ptr[17]{};
    std::uint8_t counts[17]{};
    std::uint8_t symbols[256]{};
    int symbol_count = 0;
    bool valid = false;

    bool Build(const std::uint8_t lens[16], const std::uint8_t* syms, int count) {
        valid = false;
        if (count < 0 || count > 256) return false;
        int total = 0;
        for (int i = 0; i < 16; ++i) total += lens[i];
        if (total == 0 || total != count) return false;
        counts[0] = 0;
        for (int i = 0; i < 16; ++i) counts[i + 1] = lens[i];
        int code = 0;
        int k = 0;
        for (int len = 1; len <= 16; ++len) {
            min_code[len] = code;
            val_ptr[len] = k;
            code += counts[len];
            max_code[len] = code - 1;
            if (counts[len] > 0 && code > (1 << len)) return false; // over-subscribed
            k += counts[len];
            code <<= 1;
        }
        for (int i = 0; i < count; ++i) symbols[i] = syms[i];
        symbol_count = count;
        valid = true;
        return true;
    }
};

struct JpegBitReader {
    const std::uint8_t* data = nullptr;
    std::size_t size = 0;
    std::size_t pos = 0;
    std::uint32_t bitbuf = 0;
    int bitcnt = 0;
    bool hit_marker = false;
    int marker = 0;

    int NextByte() {
        if (pos >= size) return -1;
        const std::uint8_t b = data[pos++];
        if (b != 0xFF) return b;
        std::size_t p = pos;
        while (p < size && data[p] == 0xFF) ++p;
        if (p >= size) { pos = p; return -1; }
        const std::uint8_t nb = data[p];
        if (nb == 0x00) { pos = p + 1; return 0xFF; }
        hit_marker = true;
        marker = 0xFF00 | nb;
        pos = p + 1;
        return -1;
    }
    int ReadBit() {
        if (bitcnt == 0) {
            const int b = NextByte();
            if (b < 0) return -1;
            bitbuf = static_cast<std::uint32_t>(b);
            bitcnt = 8;
        }
        --bitcnt;
        return static_cast<int>((bitbuf >> bitcnt) & 1u);
    }
    int ReadBits(int n) {
        int v = 0;
        for (int i = 0; i < n; ++i) {
            const int bit = ReadBit();
            if (bit < 0) return -1;
            v = (v << 1) | bit;
        }
        return v;
    }
    void AlignByte() noexcept {
        bitbuf = 0;
        bitcnt = 0;
    }
};

int JpegExtend(int v, int s) noexcept {
    if (s == 0) return 0;
    const int vt = 1 << (s - 1);
    if (v < vt) v += (-1 << s) + 1;
    return v;
}

int JpegDecodeSymbol(JpegBitReader& br, const JpegHuffman& table) noexcept {
    if (!table.valid) return -1;
    int code = 0;
    for (int len = 1; len <= 16; ++len) {
        const int bit = br.ReadBit();
        if (bit < 0) return -1;
        code = (code << 1) | bit;
        if (table.counts[len] > 0 && code >= table.min_code[len] &&
            code <= table.max_code[len]) {
            const int idx = table.val_ptr[len] + (code - table.min_code[len]);
            if (idx < 0 || idx >= table.symbol_count) return -1;
            return table.symbols[idx];
        }
    }
    return -1;
}

void JpegIdctBlock(const int coeff[64], const std::uint16_t quant[64],
                   std::uint8_t* dst, std::size_t stride) {
    static const auto basis = [] {
        std::array<std::array<double, 8>, 8> m{};
        const double pi = 3.14159265358979323846;
        for (int u = 0; u < 8; ++u) {
            const double c = u == 0 ? 0.7071067811865476 : 1.0;
            for (int x = 0; x < 8; ++x)
                m[static_cast<std::size_t>(u)][static_cast<std::size_t>(x)] =
                    c * std::cos((2.0 * x + 1.0) * u * pi / 16.0);
        }
        return m;
    }();
    double tmp[64];
    for (int v = 0; v < 8; ++v) {
        double row[8];
        for (int u = 0; u < 8; ++u)
            row[u] = static_cast<double>(coeff[v * 8 + u]) * quant[v * 8 + u];
        for (int x = 0; x < 8; ++x) {
            double sum = 0.0;
            for (int u = 0; u < 8; ++u)
                sum += row[u] * basis[static_cast<std::size_t>(u)][static_cast<std::size_t>(x)];
            tmp[v * 8 + x] = sum;
        }
    }
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            double sum = 0.0;
            for (int v = 0; v < 8; ++v)
                sum += tmp[v * 8 + x] * basis[static_cast<std::size_t>(v)][static_cast<std::size_t>(y)];
            int value = static_cast<int>(std::lround(sum * 0.25)) + 128;
            if (value < 0) value = 0;
            if (value > 255) value = 255;
            dst[static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x)] =
                static_cast<std::uint8_t>(value);
        }
    }
}

bool JpegDecodeBlock(JpegBitReader& br, const JpegHuffman& dc, const JpegHuffman& ac,
                     int& pred, int coeff[64], std::string& error) {
    for (int i = 0; i < 64; ++i) coeff[i] = 0;
    int sym = JpegDecodeSymbol(br, dc);
    if (sym < 0) { error = "corrupt JPEG Huffman data (DC)"; return false; }
    if (sym > 11) { error = "corrupt JPEG DC coefficient category"; return false; }
    int diff = 0;
    if (sym > 0) {
        const int bits = br.ReadBits(sym);
        if (bits < 0) { error = "truncated JPEG scan data"; return false; }
        diff = JpegExtend(bits, sym);
    }
    pred += diff;
    if (pred < -(1 << 20) || pred > (1 << 20)) {
        error = "corrupt JPEG DC predictor";
        return false;
    }
    coeff[0] = pred;
    int k = 1;
    while (k < 64) {
        sym = JpegDecodeSymbol(br, ac);
        if (sym < 0) { error = "corrupt JPEG Huffman data (AC)"; return false; }
        if (sym == 0) break; // EOB
        const int r = sym >> 4;
        const int s = sym & 15;
        if (s == 0) {
            if (r != 15) { error = "corrupt JPEG AC coefficient"; return false; }
            k += 16; // ZRL
            continue;
        }
        if (s > 11) { error = "corrupt JPEG AC coefficient category"; return false; }
        k += r;
        if (k >= 64) { error = "corrupt JPEG AC coefficient index"; return false; }
        const int bits = br.ReadBits(s);
        if (bits < 0) { error = "truncated JPEG scan data"; return false; }
        coeff[kJpegZigzag[k]] = JpegExtend(bits, s);
        ++k;
    }
    if (k > 64) { error = "corrupt JPEG AC coefficient index"; return false; }
    return true;
}

bool JpegConsumeRestart(JpegBitReader& br, int expected, std::string& error) {
    br.AlignByte();
    br.hit_marker = false;
    std::size_t p = br.pos;
    if (p >= br.size || br.data[p] != 0xFF) {
        error = "missing JPEG restart marker";
        return false;
    }
    while (p < br.size && br.data[p] == 0xFF) ++p;
    if (p >= br.size) { error = "truncated JPEG restart marker"; return false; }
    const std::uint8_t code = br.data[p++];
    if (code < 0xD0 || code > 0xD7 || (code - 0xD0) != (expected & 7)) {
        error = "invalid JPEG restart marker";
        return false;
    }
    br.pos = p;
    return true;
}

struct JpegComponent {
    int id = 0;
    int h = 1;
    int v = 1;
    int tq = 0;
    int dc_table = -1;
    int ac_table = -1;
    int dc_pred = 0;
    std::uint32_t plane_w = 0;
    std::uint32_t plane_h = 0;
    std::vector<std::uint8_t> plane;
};

bool DecodeJpeg(const std::uint8_t* data, std::size_t size, ImageData& out,
                std::string& error) {
    if (size < 4 || data[0] != 0xFF || data[1] != 0xD8) {
        error = "malformed JPEG signature";
        return false;
    }
    std::uint16_t quant[4][64]{};
    bool quant_set[4]{};
    JpegHuffman dc_huff[4];
    JpegHuffman ac_huff[4];
    std::vector<JpegComponent> comps;
    std::vector<bool> comp_decoded;
    std::uint32_t width = 0, height = 0;
    int hmax = 0, vmax = 0;
    bool have_sof = false;
    bool saw_scan = false;
    bool saw_eoi = false;
    std::uint16_t restart_interval = 0;

    std::size_t pos = 2;
    while (pos < size) {
        if (data[pos] != 0xFF) {
            error = "malformed JPEG marker stream";
            return false;
        }
        while (pos < size && data[pos] == 0xFF) ++pos;
        if (pos >= size) break;
        const std::uint8_t marker = data[pos++];
        if (marker == 0xD9) { saw_eoi = true; break; }
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
            continue;
        }
        if (pos + 2 > size) { error = "truncated JPEG marker segment"; return false; }
        const std::uint32_t seg_len =
            (static_cast<std::uint32_t>(data[pos]) << 8) | data[pos + 1];
        if (seg_len < 2 || static_cast<std::uint64_t>(pos) + seg_len > size) {
            error = "truncated JPEG marker segment";
            return false;
        }
        const std::uint8_t* seg = data + pos + 2;
        const std::size_t seg_size = seg_len - 2;
        const std::size_t next = pos + seg_len;

        if (marker == 0xDB) { // DQT
            std::size_t qpos = 0;
            while (qpos < seg_size) {
                const std::uint8_t pq_tq = seg[qpos++];
                const int pq = pq_tq >> 4;
                const int tq = pq_tq & 15;
                if (pq > 1 || tq > 3) {
                    error = "malformed JPEG quantization table";
                    return false;
                }
                const std::size_t need = pq == 0 ? 64 : 128;
                if (qpos + need > seg_size) {
                    error = "truncated JPEG quantization table";
                    return false;
                }
                for (int i = 0; i < 64; ++i) {
                    const std::uint16_t value =
                        pq == 0 ? seg[qpos + i]
                                : static_cast<std::uint16_t>(
                                      (seg[qpos + i * 2] << 8) | seg[qpos + i * 2 + 1]);
                    if (value == 0) {
                        error = "corrupt JPEG quantization table (zero value)";
                        return false;
                    }
                    quant[tq][kJpegZigzag[i]] = value;
                }
                quant_set[tq] = true;
                qpos += need;
            }
        } else if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2) { // SOF
            if (marker == 0xC2) {
                error = "progressive JPEG is not supported";
                return false;
            }
            if (have_sof) { error = "multiple JPEG frame headers"; return false; }
            if (seg_size < 6) { error = "malformed JPEG frame header"; return false; }
            const int precision = seg[0];
            const std::uint32_t h =
                (static_cast<std::uint32_t>(seg[1]) << 8) | seg[2];
            const std::uint32_t w =
                (static_cast<std::uint32_t>(seg[3]) << 8) | seg[4];
            const int ncomp = seg[5];
            if (precision != 8) {
                error = "unsupported JPEG sample precision (only 8-bit is supported)";
                return false;
            }
            if (seg_size != static_cast<std::size_t>(6 + ncomp * 3)) {
                error = "malformed JPEG frame header";
                return false;
            }
            if (ncomp != 1 && ncomp != 3) {
                error = "unsupported JPEG component count (only grayscale and YCbCr are supported)";
                return false;
            }
            if (!ValidateDimensions(w, h, error)) return false;
            width = w;
            height = h;
            hmax = 0;
            vmax = 0;
            comps.clear();
            comps.reserve(static_cast<std::size_t>(ncomp));
            for (int i = 0; i < ncomp; ++i) {
                const std::uint8_t* c = seg + 6 + i * 3;
                JpegComponent comp;
                comp.id = c[0];
                comp.h = c[1] >> 4;
                comp.v = c[1] & 15;
                comp.tq = c[2];
                if (comp.h < 1 || comp.h > 4 || comp.v < 1 || comp.v > 4 || comp.tq > 3) {
                    error = "malformed JPEG component sampling or quantization id";
                    return false;
                }
                for (const auto& existing : comps) {
                    if (existing.id == comp.id) {
                        error = "duplicate JPEG component id";
                        return false;
                    }
                }
                hmax = std::max(hmax, comp.h);
                vmax = std::max(vmax, comp.v);
                comps.push_back(comp);
            }
            const std::uint32_t mcu_cols = (width + 8u * hmax - 1u) / (8u * hmax);
            const std::uint32_t mcu_rows = (height + 8u * vmax - 1u) / (8u * vmax);
            std::uint64_t total_plane_bytes = 0;
            for (auto& comp : comps) {
                const std::uint32_t cw =
                    (width * static_cast<std::uint32_t>(comp.h) + hmax - 1u) / hmax;
                const std::uint32_t ch =
                    (height * static_cast<std::uint32_t>(comp.v) + vmax - 1u) / vmax;
                const std::uint32_t bw =
                    std::max(mcu_cols * static_cast<std::uint32_t>(comp.h), (cw + 7u) / 8u);
                const std::uint32_t bh =
                    std::max(mcu_rows * static_cast<std::uint32_t>(comp.v), (ch + 7u) / 8u);
                const std::uint64_t plane_bytes =
                    static_cast<std::uint64_t>(bw) * 8u * bh * 8u;
                total_plane_bytes += plane_bytes;
                if (total_plane_bytes > kMaxImageBytes) {
                    error = "decoded JPEG exceeds maximum memory limit";
                    return false;
                }
                comp.plane_w = bw * 8u;
                comp.plane_h = bh * 8u;
                comp.plane.assign(static_cast<std::size_t>(plane_bytes), 0);
            }
            comp_decoded.assign(comps.size(), false);
            have_sof = true;
        } else if (marker == 0xC4) { // DHT
            std::size_t hpos = 0;
            while (hpos < seg_size) {
                if (hpos + 17 > seg_size) {
                    error = "truncated JPEG Huffman table";
                    return false;
                }
                const int tc = seg[hpos] >> 4;
                const int th = seg[hpos] & 15;
                if (tc > 1 || th > 3) {
                    error = "malformed JPEG Huffman table";
                    return false;
                }
                std::uint8_t lens[16];
                int total = 0;
                for (int i = 0; i < 16; ++i) {
                    lens[i] = seg[hpos + 1 + i];
                    total += lens[i];
                }
                hpos += 17;
                if (total > 256 || hpos + total > seg_size) {
                    error = "truncated JPEG Huffman table";
                    return false;
                }
                JpegHuffman table;
                if (!table.Build(lens, seg + hpos, total)) {
                    error = "corrupt JPEG Huffman table";
                    return false;
                }
                if (tc == 0) dc_huff[th] = table; else ac_huff[th] = table;
                hpos += total;
            }
        } else if (marker == 0xDD) { // DRI
            if (seg_size != 2) { error = "malformed JPEG restart interval"; return false; }
            restart_interval = static_cast<std::uint16_t>((seg[0] << 8) | seg[1]);
        } else if (marker == 0xDA) { // SOS
            if (!have_sof) { error = "JPEG scan before frame header"; return false; }
            if (seg_size < 1) { error = "malformed JPEG scan header"; return false; }
            const int ns = seg[0];
            if (ns < 1 || ns > 4 ||
                seg_size != static_cast<std::size_t>(1 + ns * 2 + 3)) {
                error = "malformed JPEG scan header";
                return false;
            }
            struct ScanComp { int index; int dc_tbl; int ac_tbl; };
            std::vector<ScanComp> scan;
            scan.reserve(static_cast<std::size_t>(ns));
            for (int i = 0; i < ns; ++i) {
                const int cid = seg[1 + i * 2];
                const int td = seg[2 + i * 2] >> 4;
                const int ta = seg[2 + i * 2] & 15;
                if (td > 3 || ta > 3) {
                    error = "malformed JPEG scan component";
                    return false;
                }
                int idx = -1;
                for (std::size_t j = 0; j < comps.size(); ++j) {
                    if (comps[j].id == cid) { idx = static_cast<int>(j); break; }
                }
                if (idx < 0) {
                    error = "JPEG scan references unknown component";
                    return false;
                }
                for (const auto& existing : scan) {
                    if (existing.index == idx) {
                        error = "duplicate JPEG scan component";
                        return false;
                    }
                }
                if (!quant_set[comps[static_cast<std::size_t>(idx)].tq]) {
                    error = "JPEG component uses undefined quantization table";
                    return false;
                }
                if (!dc_huff[td].valid || !ac_huff[ta].valid) {
                    error = "JPEG scan uses undefined Huffman table";
                    return false;
                }
                comps[static_cast<std::size_t>(idx)].dc_table = td;
                comps[static_cast<std::size_t>(idx)].ac_table = ta;
                scan.push_back({idx, td, ta});
            }
            const int ss = seg[1 + ns * 2];
            const int se = seg[2 + ns * 2];
            const int ah = seg[3 + ns * 2] >> 4;
            const int al = seg[3 + ns * 2] & 15;
            if (ss != 0 || se != 63 || ah != 0 || al != 0) {
                error = "unsupported JPEG scan parameters (only baseline sequential is supported)";
                return false;
            }
            JpegBitReader br{data, size, next, 0, 0, false, 0};
            for (const auto& sc : scan) {
                comps[static_cast<std::size_t>(sc.index)].dc_pred = 0;
                comp_decoded[static_cast<std::size_t>(sc.index)] = true;
            }
            int coeff[64];
            auto decode_one = [&](int comp_index, std::uint32_t bx, std::uint32_t by) -> bool {
                auto& comp = comps[static_cast<std::size_t>(comp_index)];
                if (!JpegDecodeBlock(br, dc_huff[comp.dc_table], ac_huff[comp.ac_table],
                                     comp.dc_pred, coeff, error)) {
                    return false;
                }
                if (static_cast<std::uint64_t>(bx) * 8u >= comp.plane_w ||
                    static_cast<std::uint64_t>(by) * 8u >= comp.plane_h) {
                    error = "JPEG block index out of range";
                    return false;
                }
                std::uint8_t* dst = comp.plane.data() +
                    static_cast<std::size_t>(by * 8u) * comp.plane_w + bx * 8u;
                JpegIdctBlock(coeff, quant[comp.tq], dst, comp.plane_w);
                return true;
            };
            if (ns == 1) {
                const int comp_index = scan[0].index;
                auto& comp = comps[static_cast<std::size_t>(comp_index)];
                const std::uint32_t cw =
                    (width * static_cast<std::uint32_t>(comp.h) + hmax - 1u) / hmax;
                const std::uint32_t ch =
                    (height * static_cast<std::uint32_t>(comp.v) + vmax - 1u) / vmax;
                const std::uint32_t blocks_x = (cw + 7u) / 8u;
                const std::uint32_t blocks_y = (ch + 7u) / 8u;
                const std::uint64_t total = static_cast<std::uint64_t>(blocks_x) * blocks_y;
                for (std::uint64_t m = 0; m < total; ++m) {
                    if (restart_interval != 0 && m > 0 && (m % restart_interval) == 0) {
                        if (!JpegConsumeRestart(
                                br, static_cast<int>((m / restart_interval) - 1), error))
                            return false;
                        comp.dc_pred = 0;
                    }
                    const std::uint32_t bx = static_cast<std::uint32_t>(m % blocks_x);
                    const std::uint32_t by = static_cast<std::uint32_t>(m / blocks_x);
                    if (!decode_one(comp_index, bx, by)) return false;
                }
            } else {
                const std::uint32_t mcu_cols = (width + 8u * hmax - 1u) / (8u * hmax);
                const std::uint32_t mcu_rows = (height + 8u * vmax - 1u) / (8u * vmax);
                const std::uint64_t total = static_cast<std::uint64_t>(mcu_cols) * mcu_rows;
                for (std::uint64_t m = 0; m < total; ++m) {
                    if (restart_interval != 0 && m > 0 && (m % restart_interval) == 0) {
                        if (!JpegConsumeRestart(
                                br, static_cast<int>((m / restart_interval) - 1), error))
                            return false;
                        for (const auto& sc : scan)
                            comps[static_cast<std::size_t>(sc.index)].dc_pred = 0;
                    }
                    const std::uint32_t mx = static_cast<std::uint32_t>(m % mcu_cols);
                    const std::uint32_t my = static_cast<std::uint32_t>(m / mcu_cols);
                    for (const auto& sc : scan) {
                        const auto& comp = comps[static_cast<std::size_t>(sc.index)];
                        for (int vy = 0; vy < comp.v; ++vy) {
                            for (int hx = 0; hx < comp.h; ++hx) {
                                if (!decode_one(sc.index,
                                                mx * static_cast<std::uint32_t>(comp.h) +
                                                    static_cast<std::uint32_t>(hx),
                                                my * static_cast<std::uint32_t>(comp.v) +
                                                    static_cast<std::uint32_t>(vy)))
                                    return false;
                            }
                        }
                    }
                }
            }
            if (br.hit_marker) {
                error = "corrupt JPEG scan (unexpected marker)";
                return false;
            }
            pos = br.pos;
            saw_scan = true;
            continue;
        } else if (marker >= 0xE0 && marker <= 0xEF) {
            // APPn metadata: ignored
        } else if (marker == 0xFE) {
            // COM: ignored
        } else if (marker == 0xDC) {
            // DNL: ignore length-only marker; decoded height is from SOF.
        } else {
            error = "unsupported JPEG marker";
            return false;
        }
        pos = next;
    }
    if (!have_sof || !saw_scan || !saw_eoi) {
        error = "incomplete JPEG file";
        return false;
    }
    for (bool decoded : comp_decoded) {
        if (!decoded) {
            error = "incomplete JPEG file (component was never decoded)";
            return false;
        }
    }

    out.width = width;
    out.height = height;
    out.pixels.assign(static_cast<std::size_t>(width) * height * 4, 0);
    auto sample_x = [](const JpegComponent& c, std::uint32_t x, int max_h) -> std::uint32_t {
        return static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(x) * static_cast<std::uint64_t>(c.h)) /
            static_cast<std::uint64_t>(max_h));
    };
    auto sample_y = [](const JpegComponent& c, std::uint32_t y, int max_v) -> std::uint32_t {
        return static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(y) * static_cast<std::uint64_t>(c.v)) /
            static_cast<std::uint64_t>(max_v));
    };
    if (comps.size() == 1) {
        const auto& c = comps[0];
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::uint32_t sy = sample_y(c, y, vmax);
            const std::uint8_t* src = c.plane.data() + static_cast<std::size_t>(sy) * c.plane_w;
            std::uint8_t* dst = out.pixels.data() + static_cast<std::size_t>(y) * width * 4;
            for (std::uint32_t x = 0; x < width; ++x) {
                const std::uint8_t v = src[sample_x(c, x, hmax)];
                dst[x * 4 + 0] = v;
                dst[x * 4 + 1] = v;
                dst[x * 4 + 2] = v;
                dst[x * 4 + 3] = 255;
            }
        }
    } else {
        const auto& cy = comps[0];
        const auto& cb = comps[1];
        const auto& cr = comps[2];
        auto clamp8 = [](double v) -> std::uint8_t {
            const int i = static_cast<int>(std::lround(v));
            return static_cast<std::uint8_t>(i < 0 ? 0 : i > 255 ? 255 : i);
        };
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::uint32_t ysy = sample_y(cy, y, vmax);
            const std::uint32_t cby = sample_y(cb, y, vmax);
            const std::uint32_t cry = sample_y(cr, y, vmax);
            const std::uint8_t* yrow = cy.plane.data() + static_cast<std::size_t>(ysy) * cy.plane_w;
            const std::uint8_t* cbrow = cb.plane.data() + static_cast<std::size_t>(cby) * cb.plane_w;
            const std::uint8_t* crrow = cr.plane.data() + static_cast<std::size_t>(cry) * cr.plane_w;
            std::uint8_t* dst = out.pixels.data() + static_cast<std::size_t>(y) * width * 4;
            for (std::uint32_t x = 0; x < width; ++x) {
                const double Y = yrow[sample_x(cy, x, hmax)];
                const double Cb = cbrow[sample_x(cb, x, hmax)] - 128.0;
                const double Cr = crrow[sample_x(cr, x, hmax)] - 128.0;
                dst[x * 4 + 0] = clamp8(Y + 1.402 * Cr);
                dst[x * 4 + 1] = clamp8(Y - 0.344136 * Cb - 0.714136 * Cr);
                dst[x * 4 + 2] = clamp8(Y + 1.772 * Cb);
                dst[x * 4 + 3] = 255;
            }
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
    if (size >= 8 && data[0] == 137 && data[1] == 'P' && data[2] == 'N' &&
        data[3] == 'G') {
        return DecodePng(data, size, out, error);
    }
    if (data[0] == 0xFF && data[1] == 0xD8) {
        return DecodeJpeg(data, size, out, error);
    }
    error = "unsupported image format (supported: PNG, baseline JPEG, uncompressed BMP 24/32-bit, binary PPM P6)";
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
