// Miune — where text goes in a width that is larger than the text.
#pragma once

#include <cstdint>

namespace miune {
inline namespace v1 {

enum class TextAlign : std::uint8_t { Start, Center, End };

namespace detail {
// The space before a text of `width` in a room of `room`.
constexpr int alignedOffset(TextAlign align, int room, int width) {
    switch (align) {
    case TextAlign::Center:
        return (room - width) / 2;
    case TextAlign::End:
        return room - width;
    case TextAlign::Start:
        break;
    }
    return 0;
}
} // namespace detail

} // namespace v1
} // namespace miune
