// Miune — the widths of the children of a Row that is too narrow for them.
#pragma once

#include <algorithm>
#include <span>

namespace miune {
inline namespace v1 {
namespace detail {

struct ChildWidth {
    int whole = 0;     // with no limit
    int narrowest = 0; // less than whole when it has text that can wrap

    constexpr int within(int limit) const { return std::min(whole, std::max(limit, narrowest)); }
};

// The width that no child should pass, so that together they fit in `room`. The
// widest children give way first, so a short text beside a long one stays whole.
// When even the narrowest widths do not fit, it is 0.
constexpr int commonLimit(std::span<const ChildWidth> children, int room) {
    const auto fits = [&](int limit) {
        long long sum = 0;
        for (const ChildWidth &child : children) {
            sum += child.within(limit);
        }
        return sum <= room;
    };
    int fitting = 0;
    int tooWide = 1;
    for (const ChildWidth &child : children) {
        tooWide = std::max(tooWide, child.whole + 1);
    }
    while (tooWide - fitting > 1) {
        const int middle = fitting + (tooWide - fitting) / 2;
        (fits(middle) ? fitting : tooWide) = middle;
    }
    return fitting;
}

} // namespace detail
} // namespace v1
} // namespace miune
