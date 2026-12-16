// Miune — PNG files: loadPng(path) and decodePng(bytes) give a Bitmap;
// savePng(bitmap, path) and encodePng(bitmap) write one.
//
// Reads every standard PNG: gray, gray with alpha, RGB, RGBA and palette
// images, bit depths 1 to 16, transparency (tRNS) and interlacing (Adam7).
// Gamma, color profiles and text chunks are ignored; 16-bit samples are
// cut to 8 bits. Damaged or hostile files fail with an error message: every
// size and the zlib checksum are checked, and an image may have at most
// kMaxPngPixels pixels. Like Windows, the decoder accepts a missing zlib
// checksum and wrong chunk CRCs (an optional chunk with one is skipped).
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "miune/core/canvas.hpp"

namespace miune { inline namespace v1 {

// The largest image decodePng accepts: 64 Mi pixels (8192 x 8192), which is
// 256 MiB as a Bitmap. Neither side may be longer than kMaxPngSide.
inline constexpr std::uint64_t kMaxPngPixels = std::uint64_t{1} << 26;
inline constexpr std::uint32_t kMaxPngSide = 1u << 16;

namespace detail::png {

// ---- inflate (RFC 1950 zlib + RFC 1951 deflate) ---------------------------

// Reads bits least significant first, as deflate stores them.
struct BitReader {
    const std::uint8_t* p;
    std::size_t n;
    std::size_t pos = 0;
    std::uint64_t buf = 0;
    int cnt = 0;

    void fill() {
        while (cnt <= 56 && pos < n) {
            buf |= std::uint64_t{p[pos++]} << cnt;
            cnt += 8;
        }
    }
    // Takes k bits (k <= 32); false when the input ends first.
    bool bits(int k, std::uint32_t& out) {
        if (cnt < k) {
            fill();
            if (cnt < k) return false;
        }
        out = static_cast<std::uint32_t>(buf & ((std::uint64_t{1} << k) - 1));
        buf >>= k;
        cnt -= k;
        return true;
    }
    void alignToByte() {
        const int r = cnt % 8;
        buf >>= r;
        cnt -= r;
    }
};

// A canonical Huffman code. Codes up to kFastBits long are found with one
// table lookup, longer ones bit by bit.
struct Huffman {
    static constexpr int kFastBits = 10;
    std::array<std::uint16_t, 16> count{};    // codes of each length
    std::array<std::uint16_t, 288> symbol{};  // by length, then by value
    // (length << 9) | symbol, or 0 when the code is longer than kFastBits.
    std::array<std::uint16_t, 1 << kFastBits> fast{};

    // False for an over-subscribed code. An incomplete one is accepted;
    // reading a code it lacks fails instead.
    bool build(const std::uint8_t* lengths, int n) {
        count.fill(0);
        fast.fill(0);
        for (int i = 0; i < n; ++i) ++count[lengths[i]];
        count[0] = 0;
        int left = 1;
        for (int len = 1; len < 16; ++len) {
            left = left * 2 - count[len];
            if (left < 0) return false;
        }
        std::array<std::uint16_t, 16> offs{};
        for (int len = 1; len < 15; ++len)
            offs[len + 1] = static_cast<std::uint16_t>(offs[len] + count[len]);
        for (int i = 0; i < n; ++i)
            if (lengths[i]) symbol[offs[lengths[i]]++] = static_cast<std::uint16_t>(i);
        // The canonical codes, reversed into reading order, for the table.
        std::array<std::uint32_t, 16> next{};
        std::uint32_t code = 0;
        for (int len = 1; len < 16; ++len) {
            next[len] = code;
            code = (code + count[len]) << 1;
        }
        for (int i = 0; i < n; ++i) {
            const int len = lengths[i];
            if (len == 0) continue;
            const std::uint32_t c = next[len]++;
            if (len > kFastBits) continue;
            std::uint32_t rev = 0;
            for (int b = 0; b < len; ++b) rev |= ((c >> b) & 1u) << (len - 1 - b);
            for (std::uint32_t j = rev; j < (1u << kFastBits); j += 1u << len)
                fast[j] = static_cast<std::uint16_t>((len << 9) | i);
        }
        return true;
    }

    // The next symbol, or -1 for a missing code or the end of the input.
    int decode(BitReader& br) const {
        br.fill();
        const std::uint16_t e = fast[br.buf & ((1u << kFastBits) - 1)];
        if (e) {
            const int len = e >> 9;
            if (len > br.cnt) return -1;
            br.buf >>= len;
            br.cnt -= len;
            return e & 0x1FF;
        }
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16; ++len) {
            if (len > br.cnt) return -1;
            code |= static_cast<int>((br.buf >> (len - 1)) & 1u);
            const int c = count[len];
            if (code - first < c) {
                br.buf >>= len;
                br.cnt -= len;
                return symbol[static_cast<std::size_t>(index + code - first)];
            }
            index += c;
            first = (first + c) << 1;
            code <<= 1;
        }
        return -1;
    }
};

inline constexpr std::uint16_t kLengthBase[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
inline constexpr std::uint8_t kLengthExtra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
inline constexpr std::uint16_t kDistBase[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
    193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
    6145, 8193, 12289, 16385, 24577};
inline constexpr std::uint8_t kDistExtra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
    6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

// Inflates a zlib stream into out, which must end up exactly `expected`
// bytes long. Returns an error message, or nullptr.
inline const char* inflateZlib(const std::uint8_t* data, std::size_t size,
                               std::size_t expected, std::vector<std::uint8_t>& out) {
    if (size < 6) return "the compressed data is too short";
    const unsigned cmf = data[0], flg = data[1];
    if ((cmf & 0x0F) != 8 || (cmf >> 4) > 7 || ((cmf << 8) | flg) % 31 != 0)
        return "the compressed data has a bad zlib header";
    if (flg & 0x20) return "the compressed data needs a preset dictionary";

    out.clear();
    // Deflate shrinks data at most 1032 times: a small file that claims a
    // huge image must not make us allocate it up front.
    out.reserve(std::min<std::size_t>(expected, size * 1032 + 1024));
    BitReader br{data + 2, size - 2};
    Huffman lit, dist;
    bool last = false;
    while (!last) {
        // The last-block bit, then the block type. Read one at a time:
        // MSVC 19.52 /O2 got the type wrong when both came from one read.
        std::uint32_t lastBit = 0, type = 0;
        if (!br.bits(1, lastBit) || !br.bits(2, type)) return "the compressed data ends early";
        last = lastBit != 0;
        if (type == 3) return "the compressed data has a bad block type";
        if (type == 0) {   // stored
            br.alignToByte();
            std::uint32_t len = 0, nlen = 0;
            if (!br.bits(16, len) || !br.bits(16, nlen)) return "the compressed data ends early";
            if ((len ^ 0xFFFFu) != nlen) return "the compressed data has a bad stored block";
            if (out.size() + len > expected) return "the image data is longer than its size";
            for (std::uint32_t i = 0; i < len; ++i) {
                std::uint32_t b = 0;
                if (!br.bits(8, b)) return "the compressed data ends early";
                out.push_back(static_cast<std::uint8_t>(b));
            }
            continue;
        }
        if (type == 1) {   // fixed codes
            std::uint8_t lengths[288 + 30];
            for (int i = 0; i < 144; ++i) lengths[i] = 8;
            for (int i = 144; i < 256; ++i) lengths[i] = 9;
            for (int i = 256; i < 280; ++i) lengths[i] = 7;
            for (int i = 280; i < 288; ++i) lengths[i] = 8;
            for (int i = 0; i < 30; ++i) lengths[288 + i] = 5;
            lit.build(lengths, 288);
            dist.build(lengths + 288, 30);
        } else {   // dynamic codes
            std::uint32_t hlit = 0, hdist = 0, hclen = 0;
            if (!br.bits(5, hlit) || !br.bits(5, hdist) || !br.bits(4, hclen))
                return "the compressed data ends early";
            hlit += 257;
            hdist += 1;
            hclen += 4;
            if (hlit > 286 || hdist > 30) return "the compressed data has bad code counts";
            static constexpr std::uint8_t kOrder[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                                        11, 4,  12, 3, 13, 2, 14, 1, 15};
            std::uint8_t clens[19] = {};
            for (std::uint32_t i = 0; i < hclen; ++i) {
                std::uint32_t v = 0;
                if (!br.bits(3, v)) return "the compressed data ends early";
                clens[kOrder[i]] = static_cast<std::uint8_t>(v);
            }
            Huffman lenCode;
            if (!lenCode.build(clens, 19)) return "the compressed data has a bad code";
            std::uint8_t lengths[286 + 30] = {};
            std::uint32_t i = 0;
            while (i < hlit + hdist) {
                const int sym = lenCode.decode(br);
                if (sym < 0) return "the compressed data has a bad code";
                if (sym < 16) {
                    lengths[i++] = static_cast<std::uint8_t>(sym);
                    continue;
                }
                std::uint8_t value = 0;
                std::uint32_t repeat = 0, extra = 0;
                if (sym == 16) {
                    if (i == 0) return "the compressed data repeats nothing";
                    value = lengths[i - 1];
                    if (!br.bits(2, extra)) return "the compressed data ends early";
                    repeat = 3 + extra;
                } else if (sym == 17) {
                    if (!br.bits(3, extra)) return "the compressed data ends early";
                    repeat = 3 + extra;
                } else {
                    if (!br.bits(7, extra)) return "the compressed data ends early";
                    repeat = 11 + extra;
                }
                if (i + repeat > hlit + hdist) return "the compressed data has too many codes";
                while (repeat--) lengths[i++] = value;
            }
            if (lengths[256] == 0) return "the compressed data has no end code";
            if (!lit.build(lengths, static_cast<int>(hlit)) ||
                !dist.build(lengths + hlit, static_cast<int>(hdist)))
                return "the compressed data has a bad code";
        }
        // The codes of a fixed or dynamic block.
        while (true) {
            const int sym = lit.decode(br);
            if (sym < 0) return "the compressed data has a bad code";
            if (sym < 256) {
                if (out.size() >= expected) return "the image data is longer than its size";
                out.push_back(static_cast<std::uint8_t>(sym));
                continue;
            }
            if (sym == 256) break;
            const int li = sym - 257;
            if (li >= 29) return "the compressed data has a bad length";
            std::uint32_t extra = 0;
            if (!br.bits(kLengthExtra[li], extra)) return "the compressed data ends early";
            const std::size_t len = kLengthBase[li] + extra;
            const int di = dist.decode(br);
            if (di < 0 || di >= 30) return "the compressed data has a bad distance";
            if (!br.bits(kDistExtra[di], extra)) return "the compressed data ends early";
            const std::size_t d = kDistBase[di] + extra;
            if (d > out.size()) return "the compressed data reaches before its start";
            if (out.size() + len > expected) return "the image data is longer than its size";
            const std::size_t from = out.size() - d;
            for (std::size_t k = 0; k < len; ++k) out.push_back(out[from + k]);
        }
    }
    if (out.size() != expected) return "the image data is shorter than its size";
    // The Adler-32 checksum of the data follows, big endian. Some encoders
    // leave it out, and Windows reads such files, so it may be missing; a
    // wrong one means damaged data.
    br.alignToByte();
    std::uint32_t want = 0;
    for (int k = 0; k < 4; ++k) {
        std::uint32_t b = 0;
        if (!br.bits(8, b)) return nullptr;
        want = (want << 8) | b;
    }
    std::uint32_t a = 1, b = 0;
    std::size_t k = 0;
    while (k < out.size()) {
        const std::size_t end = std::min(out.size(), k + 5552);   // no overflow before %
        for (; k < end; ++k) {
            a += out[k];
            b += a;
        }
        a %= 65521;
        b %= 65521;
    }
    if (((b << 16) | a) != want) return "the image data has a bad checksum";
    return nullptr;
}

// ---- PNG ------------------------------------------------------------------

inline std::uint32_t be32(const std::uint8_t* p) {
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) |
           (std::uint32_t{p[2]} << 8) | std::uint32_t{p[3]};
}

inline std::uint32_t crc32(const std::uint8_t* p, std::size_t n) {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    std::uint32_t c = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

struct Header {
    std::uint32_t w = 0, h = 0;
    int depth = 0, colorType = 0, interlace = 0;
    int channels() const {
        switch (colorType) {
            case 0: return 1;   // gray
            case 2: return 3;   // RGB
            case 3: return 1;   // palette index
            case 4: return 2;   // gray, alpha
            default: return 4;  // RGBA
        }
    }
    // Bytes in a row of w pixels, without the filter byte.
    std::size_t rowBytes(std::uint32_t width) const {
        return (std::size_t{width} * static_cast<std::size_t>(channels() * depth) + 7) / 8;
    }
};

struct Pass {
    std::uint32_t x0, y0, dx, dy;
};
inline constexpr Pass kAdam7[7] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4},
                                   {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
inline constexpr Pass kWhole = {0, 0, 1, 1};

inline std::uint32_t passSize(std::uint32_t total, std::uint32_t start, std::uint32_t step) {
    return total > start ? (total - start + step - 1) / step : 0;
}

inline std::uint8_t paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = p > a ? p - a : a - p;
    const int pb = p > b ? p - b : b - p;
    const int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return static_cast<std::uint8_t>(a);
    return static_cast<std::uint8_t>(pb <= pc ? b : c);
}

// Undoes the filter of each row in place. rows * (1 + stride) bytes.
inline bool unfilter(std::uint8_t* d, std::uint32_t rows, std::size_t stride, std::size_t bpp) {
    const std::uint8_t* prev = nullptr;
    for (std::uint32_t y = 0; y < rows; ++y) {
        const std::uint8_t f = d[0];
        std::uint8_t* row = d + 1;
        switch (f) {
            case 0: break;
            case 1:
                for (std::size_t i = bpp; i < stride; ++i) row[i] += row[i - bpp];
                break;
            case 2:
                if (prev)
                    for (std::size_t i = 0; i < stride; ++i) row[i] += prev[i];
                break;
            case 3:
                for (std::size_t i = 0; i < stride; ++i) {
                    const int left = i >= bpp ? row[i - bpp] : 0;
                    const int up = prev ? prev[i] : 0;
                    row[i] = static_cast<std::uint8_t>(row[i] + ((left + up) >> 1));
                }
                break;
            case 4:
                for (std::size_t i = 0; i < stride; ++i) {
                    const int left = i >= bpp ? row[i - bpp] : 0;
                    const int up = prev ? prev[i] : 0;
                    const int ul = (prev && i >= bpp) ? prev[i - bpp] : 0;
                    row[i] = static_cast<std::uint8_t>(row[i] + paeth(left, up, ul));
                }
                break;
            default:
                return false;
        }
        prev = row;
        d += 1 + stride;
    }
    return true;
}

struct Palette {
    std::array<std::uint8_t, 256 * 4> rgba{};
    int size = 0;
};

// The transparent color of a gray or RGB image (tRNS), at the image's depth.
struct ColorKey {
    bool set = false;
    std::uint16_t v[3] = {};
};

// Sample i of a row at the image's bit depth (16-bit samples whole).
inline std::uint32_t sample(const std::uint8_t* row, std::size_t i, int depth) {
    switch (depth) {
        case 8: return row[i];
        case 16: return (std::uint32_t{row[2 * i]} << 8) | row[2 * i + 1];
        default: {
            const std::size_t bit = i * static_cast<std::size_t>(depth);
            const int shift = 8 - depth - static_cast<int>(bit % 8);
            return (row[bit / 8] >> shift) & ((1u << depth) - 1);
        }
    }
}

// A sample scaled to 8 bits.
inline std::uint8_t to8(std::uint32_t v, int depth) {
    switch (depth) {
        case 16: return static_cast<std::uint8_t>(v >> 8);
        case 8: return static_cast<std::uint8_t>(v);
        default: return static_cast<std::uint8_t>(v * 255 / ((1u << depth) - 1));
    }
}

// Converts one pass of unfiltered rows to RGBA pixels of the bitmap.
inline bool expand(const Header& h, const Pass& p, std::uint32_t pw, std::uint32_t ph,
                   const std::uint8_t* d, const Palette& pal, const ColorKey& key,
                   std::uint8_t* out) {
    const std::size_t stride = h.rowBytes(pw);
    const int ch = h.channels();
    for (std::uint32_t y = 0; y < ph; ++y) {
        const std::uint8_t* row = d + std::size_t{y} * (1 + stride) + 1;
        const std::size_t oy = std::size_t{p.y0 + y * p.dy};
        for (std::uint32_t x = 0; x < pw; ++x) {
            std::uint8_t* o = out + (oy * h.w + p.x0 + std::size_t{x} * p.dx) * 4;
            const std::size_t s = std::size_t{x} * static_cast<std::size_t>(ch);
            switch (h.colorType) {
                case 0: {
                    const std::uint32_t g = sample(row, s, h.depth);
                    o[0] = o[1] = o[2] = to8(g, h.depth);
                    o[3] = (key.set && g == key.v[0]) ? 0 : 255;
                    break;
                }
                case 2: {
                    const std::uint32_t r = sample(row, s, h.depth);
                    const std::uint32_t g = sample(row, s + 1, h.depth);
                    const std::uint32_t b = sample(row, s + 2, h.depth);
                    o[0] = to8(r, h.depth);
                    o[1] = to8(g, h.depth);
                    o[2] = to8(b, h.depth);
                    o[3] = (key.set && r == key.v[0] && g == key.v[1] && b == key.v[2]) ? 0 : 255;
                    break;
                }
                case 3: {
                    const std::uint32_t i = sample(row, s, h.depth);
                    if (static_cast<int>(i) >= pal.size) return false;
                    for (int k = 0; k < 4; ++k) o[k] = pal.rgba[i * 4 + static_cast<std::size_t>(k)];
                    break;
                }
                case 4: {
                    o[0] = o[1] = o[2] = to8(sample(row, s, h.depth), h.depth);
                    o[3] = to8(sample(row, s + 1, h.depth), h.depth);
                    break;
                }
                default:
                    for (int k = 0; k < 4; ++k)
                        o[k] = to8(sample(row, s + static_cast<std::size_t>(k), h.depth), h.depth);
                    break;
            }
        }
    }
    return true;
}

inline std::optional<Bitmap> fail(std::string* error, const char* what) {
    if (error) *error = what;
    return std::nullopt;
}

} // namespace detail::png

// Decodes a PNG file held in memory. On failure returns nothing and, when
// error is given, says why.
inline std::optional<Bitmap> decodePng(std::span<const std::uint8_t> bytes,
                                       std::string* error = nullptr) {
    using namespace detail::png;
    static constexpr std::uint8_t kSignature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    const std::uint8_t* p = bytes.data();
    const std::size_t n = bytes.size();
    if (n < 8 || !std::equal(kSignature, kSignature + 8, p))
        return fail(error, "not a PNG file");

    Header h;
    Palette pal;
    ColorKey key;
    std::vector<std::uint8_t> idat;
    bool haveHeader = false, haveEnd = false, idatDone = false;
    std::uint32_t lastType = 0;
    std::size_t pos = 8;
    while (!haveEnd) {
        if (n - pos < 12) return fail(error, "the PNG file ends early");
        const std::uint32_t len = be32(p + pos);
        const std::uint8_t* type = p + pos + 4;
        if (len > n - pos - 12) return fail(error, "the PNG file ends early");
        const std::uint8_t* data = type + 4;
        const bool crcOk = crc32(type, std::size_t{len} + 4) == be32(data + len);
        const std::uint32_t t = be32(type);
        pos += std::size_t{len} + 12;
        // Some encoders write wrong checksums, and Windows shows such files,
        // so we do too. An optional chunk with a wrong one is skipped.
        const bool optional = (type[0] & 0x20) != 0;
        if (!crcOk && optional) continue;
        constexpr auto tag = [](const char* s) {
            return (std::uint32_t(std::uint8_t(s[0])) << 24) | (std::uint32_t(std::uint8_t(s[1])) << 16) |
                   (std::uint32_t(std::uint8_t(s[2])) << 8) | std::uint32_t(std::uint8_t(s[3]));
        };
        if (!haveHeader && t != tag("IHDR")) return fail(error, "the PNG file has no header");
        if (lastType == tag("IDAT") && t != tag("IDAT")) idatDone = true;
        lastType = t;
        if (t == tag("IHDR")) {
            if (haveHeader) return fail(error, "the PNG file has two headers");
            if (len != 13) return fail(error, "the PNG header is damaged");
            h.w = be32(data);
            h.h = be32(data + 4);
            h.depth = data[8];
            h.colorType = data[9];
            h.interlace = data[12];
            if (data[10] != 0 || data[11] != 0 || h.interlace > 1)
                return fail(error, "the PNG file uses an unknown method");
            const int d = h.depth;
            bool ok = false;
            switch (h.colorType) {
                case 0: ok = d == 1 || d == 2 || d == 4 || d == 8 || d == 16; break;
                case 3: ok = d == 1 || d == 2 || d == 4 || d == 8; break;
                case 2: case 4: case 6: ok = d == 8 || d == 16; break;
                default: break;
            }
            if (!ok) return fail(error, "the PNG file has an unknown pixel format");
            if (h.w == 0 || h.h == 0) return fail(error, "the PNG image is empty");
            if (h.w > kMaxPngSide || h.h > kMaxPngSide ||
                std::uint64_t{h.w} * h.h > kMaxPngPixels)
                return fail(error, "the PNG image is too large");
            haveHeader = true;
        } else if (t == tag("PLTE")) {
            if (len % 3 != 0 || len == 0 || len > 256 * 3 || pal.size != 0 || !idat.empty())
                return fail(error, "the PNG palette is damaged");
            pal.size = static_cast<int>(len / 3);
            for (int i = 0; i < pal.size; ++i) {
                for (int k = 0; k < 3; ++k) pal.rgba[static_cast<std::size_t>(i * 4 + k)] = data[i * 3 + k];
                pal.rgba[static_cast<std::size_t>(i * 4 + 3)] = 255;
            }
        } else if (t == tag("tRNS")) {
            if (!idat.empty()) return fail(error, "the PNG transparency is damaged");
            if (h.colorType == 3) {
                if (len > static_cast<std::uint32_t>(pal.size))
                    return fail(error, "the PNG transparency is damaged");
                for (std::uint32_t i = 0; i < len; ++i) pal.rgba[i * 4 + 3] = data[i];
            } else if (h.colorType == 0 || h.colorType == 2) {
                const std::uint32_t want = h.colorType == 0 ? 2 : 6;
                if (len != want) return fail(error, "the PNG transparency is damaged");
                for (std::uint32_t k = 0; k < want / 2; ++k)
                    key.v[k] = static_cast<std::uint16_t>((data[2 * k] << 8) | data[2 * k + 1]);
                key.set = true;
            }   // (an alpha channel needs none: ignored)
        } else if (t == tag("IDAT")) {
            if (idatDone) return fail(error, "the PNG image data is split");
            idat.insert(idat.end(), data, data + len);
        } else if (t == tag("IEND")) {
            haveEnd = true;
        } else if (!(type[0] & 0x20)) {
            return fail(error, "the PNG file has a chunk this decoder cannot read");
        }   // (other ancillary chunks: ignored)
    }
    if (h.colorType == 3 && pal.size == 0) return fail(error, "the PNG palette is missing");
    if (idat.empty()) return fail(error, "the PNG file has no image data");

    // The size of the filtered rows of every pass.
    const Pass* passes = h.interlace ? kAdam7 : &kWhole;
    const int passCount = h.interlace ? 7 : 1;
    std::size_t expected = 0;
    for (int i = 0; i < passCount; ++i) {
        const std::uint32_t pw = passSize(h.w, passes[i].x0, passes[i].dx);
        const std::uint32_t ph = passSize(h.h, passes[i].y0, passes[i].dy);
        if (pw && ph) expected += std::size_t{ph} * (1 + h.rowBytes(pw));
    }
    std::vector<std::uint8_t> raw;
    if (const char* e = inflateZlib(idat.data(), idat.size(), expected, raw)) return fail(error, e);
    idat = {};

    const std::size_t bpp = std::max<std::size_t>(1, static_cast<std::size_t>(h.channels() * h.depth) / 8);
    std::vector<std::uint8_t> rgba(std::size_t{h.w} * h.h * 4);
    std::size_t at = 0;
    for (int i = 0; i < passCount; ++i) {
        const std::uint32_t pw = passSize(h.w, passes[i].x0, passes[i].dx);
        const std::uint32_t ph = passSize(h.h, passes[i].y0, passes[i].dy);
        if (!pw || !ph) continue;
        const std::size_t stride = h.rowBytes(pw);
        if (!unfilter(raw.data() + at, ph, stride, bpp))
            return fail(error, "the PNG image data has a bad filter");
        if (!expand(h, passes[i], pw, ph, raw.data() + at, pal, key, rgba.data()))
            return fail(error, "the PNG image uses a color its palette lacks");
        at += std::size_t{ph} * (1 + stride);
    }
    return Bitmap(static_cast<int>(h.w), static_cast<int>(h.h), std::move(rgba));
}

// Reads and decodes a PNG file. On failure returns nothing and, when error is
// given, says why.
inline std::optional<Bitmap> loadPng(const std::filesystem::path& path,
                                     std::string* error = nullptr) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return detail::png::fail(error, "the file cannot be opened");
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                    std::istreambuf_iterator<char>());
    if (f.bad()) return detail::png::fail(error, "the file cannot be read");
    return decodePng(bytes, error);
}

// The bitmap as a PNG file: 8-bit RGBA, not interlaced. The pixels are
// stored, not compressed, so the file is about as big as the bitmap; any PNG
// reader opens it.
inline std::vector<std::uint8_t> encodePng(const Bitmap& bitmap) {
    std::vector<std::uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    if (bitmap.empty()) return {};
    const auto put32 = [](std::vector<std::uint8_t>& v, std::uint32_t x) {
        v.insert(v.end(), {static_cast<std::uint8_t>(x >> 24), static_cast<std::uint8_t>(x >> 16),
                           static_cast<std::uint8_t>(x >> 8), static_cast<std::uint8_t>(x)});
    };
    const auto chunk = [&](const char* type, const std::vector<std::uint8_t>& data) {
        put32(out, static_cast<std::uint32_t>(data.size()));
        const std::size_t start = out.size();
        out.insert(out.end(), type, type + 4);
        out.insert(out.end(), data.begin(), data.end());
        put32(out, detail::png::crc32(out.data() + start, out.size() - start));
    };

    const auto w = static_cast<std::uint32_t>(bitmap.width());
    const auto h = static_cast<std::uint32_t>(bitmap.height());
    std::vector<std::uint8_t> header;
    put32(header, w);
    put32(header, h);
    header.insert(header.end(), {8, 6, 0, 0, 0});   // 8 bits, RGBA, no interlace
    chunk("IHDR", header);

    // The rows, each after its filter byte (0: none), in stored deflate blocks.
    const std::size_t stride = std::size_t{w} * 4;
    std::vector<std::uint8_t> raw;
    raw.reserve((stride + 1) * h);
    const std::vector<std::uint8_t>& rgba = bitmap.rgba();
    for (std::uint32_t y = 0; y < h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), rgba.begin() + static_cast<std::ptrdiff_t>(y * stride),
                   rgba.begin() + static_cast<std::ptrdiff_t>((y + 1) * stride));
    }
    std::vector<std::uint8_t> z = {0x78, 0x01};
    for (std::size_t at = 0; at < raw.size() || at == 0;) {
        const std::size_t n = std::min<std::size_t>(raw.size() - at, 65535);
        const bool last = at + n == raw.size();
        z.push_back(last ? 1 : 0);
        z.insert(z.end(), {static_cast<std::uint8_t>(n), static_cast<std::uint8_t>(n >> 8),
                           static_cast<std::uint8_t>(~n), static_cast<std::uint8_t>(~n >> 8)});
        z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(at),
                 raw.begin() + static_cast<std::ptrdiff_t>(at + n));
        at += n;
        if (last) break;
    }
    std::uint32_t a = 1, b = 0;   // Adler-32 of the rows
    for (std::uint8_t c : raw) {
        a = (a + c) % 65521;
        b = (b + a) % 65521;
    }
    put32(z, (b << 16) | a);
    chunk("IDAT", z);
    chunk("IEND", {});
    return out;
}

// Writes the bitmap as a PNG file. On failure returns false and, when error
// is given, says why.
inline bool savePng(const Bitmap& bitmap, const std::filesystem::path& path,
                    std::string* error = nullptr) {
    const auto failed = [&](const char* what) {
        if (error) *error = what;
        return false;
    };
    if (bitmap.empty()) return failed("the bitmap is empty");
    const std::vector<std::uint8_t> bytes = encodePng(bitmap);
    std::ofstream f(path, std::ios::binary);
    if (!f) return failed("the file cannot be created");
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!f) return failed("the file cannot be written");
    return true;
}

} // namespace v1
} // namespace miune
