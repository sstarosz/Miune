// Miune — SplitRow and SplitColumn: panes with a divider to drag between them.
#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/cursor.hpp"
#include "miune/core/element.hpp"
#include "miune/core/key.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/state.hpp"
#include "miune/core/theme.hpp"
#include "miune/core/widgets.hpp"

namespace miune {
inline namespace v1 {

// How small and how large dragging makes a pane, in DIPs: its width in a
// SplitRow, its height in a SplitColumn.
struct PaneOptions {
    int min = 40;
    int max = Constraints::kUnbounded;
    // A pane that is not shown takes no room, and has no divider. It comes back
    // with its size. Its content is gone meanwhile, as with If.
    bool shown = true;
};

// The same for the pane that takes the rest. What the others leave is its
// largest size.
struct RestOptions {
    int min = 40;
};

namespace detail {

inline constexpr int kDividerSize = 9; // between two panes; all of it can be dragged
inline constexpr int kDividerKeyStep = 10;

// The nearest size to `size` within the limits. The minimum wins over a smaller maximum.
constexpr int limited(int size, const PaneOptions& options) {
    return std::max(options.min, std::min(size, options.max));
}

// Makes the sizes fit into `room` beside a rest of at least `restMin`. Where
// there is too little room, the last pane shrinks first, each down to its
// minimum; where that is not enough, the rest and then the panes go below it.
constexpr void
fitPanes(std::span<int> sizes, std::span<const PaneOptions> options, int room, int restMin) {
    for (std::size_t pane = 0; pane < sizes.size(); ++pane) {
        sizes[pane] = std::max(0, limited(sizes[pane], options[pane]));
    }
    const auto shrinkTo = [&](int target, auto smallest) {
        int excess = std::accumulate(sizes.begin(), sizes.end(), 0) - target;
        for (std::size_t pane = sizes.size(); pane-- > 0 && excess > 0;) {
            const int given = std::clamp(sizes[pane] - smallest(pane), 0, excess);
            sizes[pane] -= given;
            excess -= given;
        }
    };
    shrinkTo(room - restMin, [&](std::size_t pane) { return std::max(0, options[pane].min); });
    shrinkTo(room, [](std::size_t) { return 0; });
}

// ---------------------------------------------------------------------------
// DividerNode — the strip between two panes. It changes the size of one pane;
// the pane that takes the rest makes up for it.
// ---------------------------------------------------------------------------
struct DividerNode : Node {
    State<int> size;
    Axis axis = Axis::X; // the one it moves along
    bool paneBefore = true;
    bool shown = true; // as the pane that it sizes
    Color lineColor = currentTheme().border;
    Color gripColor = currentTheme().trackOff;
    Color activeColor = currentTheme().primary;

    // From the last layout: the pane's size on the screen, and how far it can go.
    int m_shown = 0;
    PaneOptions m_reach;

    DividerNode(State<int> paneSize, Axis along, bool before, bool isShown)
        : Node(NodeKind::Divider, Modifier{}), size(std::move(paneSize)), axis(along),
          paneBefore(before), shown(isShown) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& other = static_cast<const DividerNode&>(src);
        size = other.size;
        axis = other.axis;
        paneBefore = other.paneBefore;
        shown = other.shown;
        lineColor = other.lineColor;
        gripColor = other.gripColor;
        activeColor = other.activeColor;
    }

    bool isFocusable() const override { return shown; }
    Cursor ownCursor() const override {
        return axis == Axis::X ? Cursor::ResizeHorizontal : Cursor::ResizeVertical;
    }

    void onFocus(Composer&, int x, int y) override {
        m_byKeyboard = !bounds.contains(x, y); // Tab gives a point outside of the window
        m_grabbedAt = axis == Axis::X ? x : y;
        m_grabbedSize = m_shown;
    }

    // Measured from the press, so that the divider stays under the pointer
    // after it has been past the end.
    void onDrag(Composer&, int x, int y) override {
        const int moved = (axis == Axis::X ? x : y) - m_grabbedAt;
        resize(m_grabbedSize + (paneBefore ? moved : -moved));
    }

    bool handleKeyDown(const KeyEvent& e, Composer&) override {
        const Key back = axis == Axis::X ? Key::Left : Key::Up;
        const Key forward = axis == Axis::X ? Key::Right : Key::Down;
        if (e.mods != Mods::None || !shown) {
            return false;
        }
        if (e.key == back || e.key == forward) {
            const bool grows = (e.key == forward) == paneBefore;
            resize(m_shown + (grows ? kDividerKeyStep : -kDividerKeyStep));
        } else if (e.key == Key::Home || e.key == Key::End) {
            const bool grows = (e.key == Key::End) == paneBefore;
            const bool endless = m_reach.max >= Constraints::kUnbounded; // in a ScrollColumn
            resize(!grows ? m_reach.min : endless ? m_shown : m_reach.max);
        } else {
            return false;
        }
        m_byKeyboard = true;
        return true;
    }

    Size measure(const Constraints& c, Composer&) override {
        measuredSize = {c.maxW, c.maxH};
        return measuredSize;
    }
    void place(int x, int y) override { bounds = {x, y, measuredSize.w, measuredSize.h}; }

    void draw(Canvas& cv) override {
        if (!shown) {
            return;
        }
        const auto centered = [this](int thickness, int length) {
            const int across = axis == Axis::X ? thickness : length;
            const int down = axis == Axis::X ? length : thickness;
            return Rect{
                bounds.x + (bounds.w - across) / 2, bounds.y + (bounds.h - down) / 2, across, down};
        };
        const int length = axis == Axis::X ? bounds.h : bounds.w;
        if (hovered || pressed || (focused && m_byKeyboard)) {
            cv.fillRoundedRect(centered(3, length), 1.5f, activeColor);
            return;
        }
        cv.fillRect(centered(1, length), lineColor);
        cv.fillRoundedRect(centered(3, std::min(24, length)), 1.5f, gripColor);
    }

private:
    bool m_byKeyboard = false; // a click does not leave the divider lit
    int m_grabbedAt = 0;
    int m_grabbedSize = 0;

    void resize(int wanted) {
        const int next = limited(wanted, m_reach);
        if (next == m_shown) {
            return;
        }
        m_shown = next;
        size = next;
    }
};

// A pane: a Box as large as it is told, with its content cut off at the edge.
struct PaneNode : BoxNode {
    PaneNode() : BoxNode(Modifier{}) {}
    std::optional<Rect> childClip() const override { return bounds; }
    bool clipContent(Canvas& cv) override {
        cv.pushClip(bounds);
        return true;
    }
};

// ---------------------------------------------------------------------------
// SplitNode — its children are the panes with a divider between each two.
// ---------------------------------------------------------------------------
struct SplitNode : Node {
    // A pane without a size takes the rest.
    struct Pane {
        std::optional<State<int>> size;
        PaneOptions options;
    };
    Axis axis = Axis::X;
    std::vector<Pane> panes;

    SplitNode(Modifier m, Axis along, std::vector<Pane> all)
        : Node(NodeKind::Split, std::move(m)), axis(along), panes(std::move(all)) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& other = static_cast<const SplitNode&>(src);
        axis = other.axis;
        panes = other.panes;
    }

    Size measure(const Constraints& c, Composer& comp) override {
        measuredSize = measureWithModifier(
            mod, c, [&](const Constraints& inner) { return measurePanes(inner, comp); });
        return measuredSize;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
        int left = x + mod.padLeft();
        int top = y + mod.padTop();
        for (Node* child : m_children) {
            child->place(left, top);
            (axis == Axis::X ? left : top) += along(child->measuredSize);
        }
        if (m_moved) {
            m_composer->markDamage(bounds);
        }
    }

    void draw(Canvas&) override {}

private:
    std::vector<Node*> m_children;
    std::vector<int> m_shown; // the sizes of the panes that have one
    bool m_moved = false;     // the last layout changed them
    Composer* m_composer = nullptr;

    int along(Size s) const { return axis == Axis::X ? s.w : s.h; }
    int across(Size s) const { return axis == Axis::X ? s.h : s.w; }
    Size sized(int length, int thickness) const {
        return axis == Axis::X ? Size{length, thickness} : Size{thickness, length};
    }

    Size measurePanes(const Constraints& c, Composer& comp) {
        m_composer = &comp;
        m_children.clear();
        if (contentGroup) {
            forEachNodeInGroup(*contentGroup, [&](Node& child) { m_children.push_back(&child); });
        }
        if (m_children.size() != panes.size() * 2 - 1) {
            return {};
        }
        const int thickness = across({c.maxW, c.maxH});
        const int length = along({c.maxW, c.maxH});
        const int shownPanes = static_cast<int>(
            std::ranges::count_if(panes, [](const Pane& pane) { return pane.options.shown; }));
        const int dividers = (shownPanes - 1) * kDividerSize;

        std::vector<int> sizes;
        std::vector<PaneOptions> options;
        Node* rest = nullptr;
        int restMin = 0;
        for (std::size_t pane = 0; pane < panes.size(); ++pane) {
            if (!panes[pane].options.shown) {
                continue;
            }
            if (panes[pane].size) {
                sizes.push_back(panes[pane].size->value());
                options.push_back(panes[pane].options);
            } else {
                rest = m_children[pane * 2];
                restMin = std::max(0, panes[pane].options.min);
            }
        }
        const auto natural = [&](Node& child, int maxLength) {
            const Size most = sized(maxLength, thickness);
            return child.measure(Constraints{0, most.w, 0, most.h}, comp);
        };

        // Without a limit on the length, as in a ScrollColumn, the rest is as
        // long as its content.
        const bool bounded = length < Constraints::kUnbounded;
        const int restLength =
            bounded ? 0 : std::max(restMin, along(natural(*rest, Constraints::kUnbounded)));
        const int wanted = std::accumulate(sizes.begin(), sizes.end(), 0);
        const int room = bounded ? std::max(0, length - dividers) : wanted + restLength;
        fitPanes(sizes, options, bounded ? room : Constraints::kUnbounded, restMin);
        const int taken = std::accumulate(sizes.begin(), sizes.end(), 0);

        std::vector<int> lengths(m_children.size(), kDividerSize);
        std::size_t sizedPane = 0;
        bool restSeen = false;
        for (std::size_t pane = 0; pane < panes.size(); ++pane) {
            if (!panes[pane].size) {
                lengths[pane * 2] = bounded ? room - taken : restLength;
                restSeen = true;
                continue;
            }
            // The divider on the side of the rest is the one that sizes the pane.
            const std::size_t beside = restSeen ? pane * 2 - 1 : pane * 2 + 1;
            if (!panes[pane].options.shown) {
                lengths[pane * 2] = lengths[beside] = 0;
                continue;
            }
            const int shown = sizes[sizedPane];
            lengths[pane * 2] = shown;
            auto& divider = static_cast<DividerNode&>(*m_children[beside]);
            divider.m_shown = shown;
            const int most = bounded ? room - restMin - (taken - shown) : Constraints::kUnbounded;
            divider.m_reach.max = std::max(shown, std::min(options[sizedPane].max, most));
            divider.m_reach.min = std::min(shown, std::max(0, options[sizedPane].min));
            ++sizedPane;
        }

        int height = thickness;
        if (thickness >= Constraints::kUnbounded) { // as thick as the thickest pane
            height = 0;
            for (std::size_t child = 0; child < m_children.size(); child += 2) {
                height = std::max(height, across(natural(*m_children[child], lengths[child])));
            }
        }
        for (std::size_t child = 0; child < m_children.size(); ++child) {
            const Size exact = sized(lengths[child], height);
            m_children[child]->measuredSize =
                m_children[child]->measure(Constraints{exact.w, exact.w, exact.h, exact.h}, comp);
        }
        m_moved = m_shown != sizes;
        m_shown = std::move(sizes);
        return sized(std::accumulate(lengths.begin(), lengths.end(), 0), height);
    }
};

// A section, or an element that is already built.
template <class Content>
concept PaneContent = requires(Content content) {
    { asElement(std::forward<Content>(content)) } -> std::same_as<Element>;
};

} // namespace detail

// What Pane() returns, for SplitRow and SplitColumn.
struct SizedPane {
    State<int> size;
    PaneOptions options;
    Element content;
};
struct RestPane {
    RestOptions options;
    Element content;
};

// A pane with a size that the divider beside it changes. The app keeps the size.
template <detail::PaneContent Content>
SizedPane Pane(State<int> size, PaneOptions options, Content&& content) {
    return {std::move(size), options, detail::asElement(std::forward<Content>(content))};
}
template <detail::PaneContent Content>
SizedPane Pane(State<int> size, Content&& content) {
    return Pane(std::move(size), PaneOptions{}, std::forward<Content>(content));
}
// The pane that takes the room the others leave.
template <detail::PaneContent Content>
RestPane Pane(RestOptions options, Content&& content) {
    return {options, detail::asElement(std::forward<Content>(content))};
}
template <detail::PaneContent Content>
RestPane Pane(Content&& content) {
    return Pane(RestOptions{}, std::forward<Content>(content));
}

template <class T>
concept AnyPane = std::same_as<T, SizedPane> || std::same_as<T, RestPane>;

namespace detail {

template <AnyPane... Panes>
inline constexpr int restPaneCount = (0 + ... + (std::same_as<Panes, RestPane> ? 1 : 0));

// A pane of either kind.
struct SplitPart {
    SplitNode::Pane pane;
    Element content;

    SplitPart(SizedPane sized)
        : pane{std::move(sized.size), sized.options}, content(std::move(sized.content)) {}
    SplitPart(RestPane rest)
        : pane{std::nullopt, {.min = rest.options.min}}, content(std::move(rest.content)) {}
};

// Before the pane that takes the rest, a divider sizes the pane before it;
// after that pane, the one after it. It is a section of its own, so that a
// drag builds the divider again, but not the panes.
inline Element divider(State<int> size, Axis axis, bool paneBefore, bool shown) {
    return Element(std::function<Element()>([size, axis, paneBefore, shown] {
        (void)size.value();
        return Element(std::make_unique<DividerNode>(size, axis, paneBefore, shown));
    }));
}

inline Element splitNow(Axis axis, Modifier m, std::span<SplitPart> parts) {
    std::vector<SplitNode::Pane> panes;
    std::vector<Element> children;
    bool restSeen = false;
    for (SplitPart& part : parts) {
        if (!panes.empty()) {
            const SplitNode::Pane& sized = restSeen ? part.pane : panes.back();
            children.push_back(divider(*sized.size, axis, !restSeen, sized.options.shown));
        }
        restSeen = restSeen || !part.pane.size;
        panes.push_back(part.pane);
        Element box(std::make_unique<PaneNode>());
        if (part.pane.options.shown) {
            box.children.push_back(std::move(part.content));
        }
        children.push_back(std::move(box));
    }
    Element e(std::make_unique<SplitNode>(std::move(m), axis, std::move(panes)));
    e.children = std::move(children);
    return e;
}

template <AnyPane... Panes>
Element split(Axis axis, Modifier m, Panes... panes) {
    static_assert(sizeof...(Panes) >= 2, "miune: a split has two panes or more.");
    static_assert(restPaneCount<Panes...> == 1,
                  "miune: exactly one Pane has no size and takes the room the others leave: "
                  "Pane(Content). Give each of the others its size: Pane(width, Content).");
    std::array<SplitPart, sizeof...(Panes)> parts{SplitPart(std::move(panes))...};
    return splitNow(axis, std::move(m), parts);
}

} // namespace detail

// Panes side by side, with a divider to drag between them. The size of a pane
// is a State<int> of the app, in DIPs. One pane has no size: it takes the room
// the others leave, also when the window grows.
//
//   auto listWidth = watch(220);
//   auto logHeight = watch(120);
//
//   return SplitRow(Pane(listWidth, {.min = 140, .max = 400}, FileList),
//                   Pane(SplitColumn(Pane(Editor),
//                                    Pane(logHeight, Log))));
//
// A pane comes and goes with `shown`, and is as large as before when it comes
// back:
//
//   Pane(logHeight, {.shown = logShown}, Log)
//
// The split fills the room it is given, unless a Modifier before the panes
// says otherwise. In a window too small for the sizes the panes shrink, and
// they are as before once there is room again: only the user changes the
// State. With the focus on a divider, the arrow keys move it, and Home and End
// move it as far as it goes.
template <AnyPane... Panes>
Element SplitRow(Modifier m, Panes... panes) {
    return detail::split(detail::Axis::X, std::move(m), std::move(panes)...);
}
template <AnyPane... Panes>
Element SplitRow(Panes... panes) {
    return SplitRow(Modifier{}.fillMaxWidth().fillMaxHeight(), std::move(panes)...);
}

// The same, with the panes one below the other.
template <AnyPane... Panes>
Element SplitColumn(Modifier m, Panes... panes) {
    return detail::split(detail::Axis::Y, std::move(m), std::move(panes)...);
}
template <AnyPane... Panes>
Element SplitColumn(Panes... panes) {
    return SplitColumn(Modifier{}.fillMaxWidth().fillMaxHeight(), std::move(panes)...);
}

} // namespace v1
} // namespace miune
