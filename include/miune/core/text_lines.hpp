// Miune — breaking text into lines.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "miune/core/utf8.hpp"

namespace miune {
inline namespace v1 {
namespace detail {

// "…" as UTF-8, whatever encoding the compiler reads source files in.
inline constexpr std::string_view kEllipsis = "\xE2\x80\xA6";

// The start of the first character at or after `at`.
constexpr std::size_t characterStart(std::string_view text, std::size_t at) {
    at = std::min(at, text.size());
    while (at < text.size() && utf8IsContinuation(static_cast<std::uint8_t>(text[at]))) {
        ++at;
    }
    return at;
}

constexpr std::string_view withoutTrailingSpace(std::string_view text) {
    return text.substr(0, text.find_last_not_of(" \r") + 1);
}

// The length of the longest beginning of `text`, in whole characters, that
// `fits` accepts. If it accepts one, it must accept every shorter one.
template <typename Fits>
constexpr std::size_t longestFitting(std::string_view text, const Fits &fits) {
    // Doubling steps, so that a long text is not looked at far past the line.
    std::size_t fitting = 0;
    std::size_t tooLong = text.size() + 1;
    for (std::size_t step = 32; fitting < text.size(); step *= 2) {
        const std::size_t next = characterStart(text, fitting + step);
        if (!fits(text.substr(0, next))) {
            tooLong = next;
            break;
        }
        fitting = next;
    }
    if (fitting == text.size()) {
        return fitting;
    }
    while (true) {
        std::size_t middle = characterStart(text, fitting + (tooLong - fitting) / 2);
        if (middle >= tooLong || middle == fitting) {
            middle = characterStart(text, fitting + 1);
        }
        if (middle >= tooLong) {
            return fitting;
        }
        if (fits(text.substr(0, middle))) {
            fitting = middle;
        } else {
            tooLong = middle;
        }
    }
}

// `text` in lines of at most `maxWidth`, as `widthOf(line)` measures them.
//
//   - A line breaks at a space, which is then left out. A word wider than a
//     whole line breaks between two characters. A '\n' always breaks.
//   - With `maxLines`, the last line ends in "…" when there is more text.
//   - Each line gets at least one character, or the "…", however narrow.
template <typename WidthOf>
constexpr std::vector<std::string> breakLines(std::string_view text, int maxWidth,
                                              std::optional<int> maxLines, const WidthOf &widthOf) {
    const auto fits = [&](std::string_view line) { return widthOf(line) <= maxWidth; };
    const auto shortened = [](std::string_view line) {
        return std::string(withoutTrailingSpace(line)).append(kEllipsis);
    };
    std::vector<std::string> lines;
    while (true) {
        const std::size_t newline = text.find('\n');
        std::string_view paragraph = withoutTrailingSpace(text.substr(0, newline));
        text = newline == std::string_view::npos ? std::string_view{} : text.substr(newline + 1);
        const bool moreParagraphs = text.find_first_not_of(" \r\n") != std::string_view::npos;
        while (true) {
            const std::size_t fitting =
                std::max(longestFitting(paragraph, fits), characterStart(paragraph, 1));
            const bool whole = fitting == paragraph.size();
            const bool lastLine =
                maxLines && static_cast<int>(lines.size()) + 1 >= std::max(1, *maxLines);
            if (lastLine && (!whole || moreParagraphs)) {
                const std::size_t kept = longestFitting(
                    paragraph, [&](std::string_view line) { return fits(shortened(line)); });
                lines.push_back(shortened(paragraph.substr(0, kept)));
                return lines;
            }
            if (whole) {
                lines.emplace_back(paragraph);
                if (lastLine) {
                    return lines;
                }
                break;
            }
            std::size_t end = fitting;
            if (paragraph[end] != ' ') {
                const std::size_t space = paragraph.rfind(' ', end);
                if (space != std::string_view::npos && paragraph.find_first_not_of(' ') < space) {
                    end = space;
                }
            }
            lines.emplace_back(withoutTrailingSpace(paragraph.substr(0, end)));
            paragraph.remove_prefix(
                std::min(paragraph.find_first_not_of(' ', end), paragraph.size()));
        }
        if (newline == std::string_view::npos) {
            return lines;
        }
    }
}

} // namespace detail
} // namespace v1
} // namespace miune
