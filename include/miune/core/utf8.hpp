// Miune — minimal UTF-8 helpers for text editing.
//
// Text is stored as UTF-8 std::string; caret positions are BYTE indices that
// always sit on codepoint boundaries. These helpers move the caret by
// codepoint and encode/decode single characters.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>

namespace miune { inline namespace v1 {

constexpr bool utf8IsContinuation(uint8_t b) { return (b & 0xC0) == 0x80; }

// Byte length of the UTF-8 sequence starting at s[pos] (1..4; 1 if invalid).
inline size_t utf8SeqLen(const std::string& s, size_t pos) {
    if (pos >= s.size()) return 1;
    const uint8_t lead = static_cast<uint8_t>(s[pos]);
    if (lead < 0x80) return 1;
    if ((lead & 0xE0) == 0xC0) return 2;
    if ((lead & 0xF0) == 0xE0) return 3;
    if ((lead & 0xF8) == 0xF0) return 4;
    return 1;
}

// Byte index of the codepoint boundary BEFORE pos (0 if none). pos itself may
// be inside a sequence (e.g. a stale caret); the boundary is still found.
inline size_t utf8PrevBoundary(const std::string& s, size_t pos) {
    if (pos > s.size()) pos = s.size();
    while (pos > 0 && utf8IsContinuation(static_cast<uint8_t>(s[pos - 1]))) --pos;
    return pos == 0 ? 0 : pos - 1;
}

// Byte index of the codepoint boundary AFTER pos (s.size() if none). pos itself
// may be inside a sequence. Always past pos, also in text that is not UTF-8.
inline size_t utf8NextBoundary(const std::string& s, size_t pos) {
    if (pos >= s.size()) return s.size();
    if (utf8IsContinuation(static_cast<uint8_t>(s[pos]))) {
        while (pos < s.size() && utf8IsContinuation(static_cast<uint8_t>(s[pos]))) ++pos;
        return pos;
    }
    return std::min(pos + utf8SeqLen(s, pos), s.size());
}

// The last codepoint boundary that is not past pos.
inline size_t utf8Floor(const std::string& s, size_t pos) {
    if (pos >= s.size()) return s.size();
    while (pos > 0 && utf8IsContinuation(static_cast<uint8_t>(s[pos]))) --pos;
    return pos;
}

// Append a Unicode codepoint as UTF-8.
inline void utf8Append(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

} // namespace v1
} // namespace miune
