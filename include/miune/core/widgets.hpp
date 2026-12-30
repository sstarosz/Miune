// Miune — built-in widgets: Text, Button, Column, Row, Box, Spacer, Switch.
//
// Usage inside a section (ComposeScope& s):
//
//   Column(s, Modifier{}.padding(16).fillMaxWidth(), [&] {
//       Text(s, "Hello", Modifier{}, Font{"Segoe UI", 22, FontWeight::Bold}, Colors::text);
//       Button(s, "Press me", Modifier{}.clickable([count]{ count->set(count->get() + 1); }));
//   });

#pragma once

#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/clipboard.hpp"
#include "miune/core/color.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/draw_scope.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/row_widths.hpp"
#include "miune/core/text_align.hpp"
#include "miune/core/text_lines.hpp"
#include "miune/core/theme.hpp"
#include "miune/core/utf8.hpp"

namespace miune { inline namespace v1 {

// ---------------------------------------------------------------------------
// Group traversal: iterate every node reachable through a group's entries in
// draw order (nested groups are transparent containers).
// ---------------------------------------------------------------------------
template <typename F>
inline void forEachNodeInGroup(Group& g, F&& f) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            f(*e.node);
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            forEachNodeInGroup(*e.group, f);
        }
    }
}

// The nodes that a container lays out. Those that take no room are measured and
// placed here.
template <typename F>
inline void forEachNodeToLayOut(Group& g, Composer& comp, F&& f) {
    forEachNodeInGroup(g, [&](Node& node) {
        if (node.takesRoom()) {
            f(node);
        } else {
            node.measuredSize = node.measure(Constraints{0, 0, 0, 0}, comp);
            node.place(0, 0);
        }
    });
}
namespace detail {
// How far to scroll so that [start, start + length) can be seen in the view; 0
// when it can, or when it fills the view.
constexpr int scrollDistance(int start, int length, int viewStart, int viewLength) {
    const int before = start - viewStart;
    const int after = start + length - (viewStart + viewLength);
    if (before < 0 && after < 0) return std::max(before, after);
    if (before > 0 && after > 0) return std::min(before, after);
    return 0;
}
} // namespace detail

// ---------------------------------------------------------------------------
// Cross-axis alignment helper
// ---------------------------------------------------------------------------
namespace detail {
enum class Axis { X, Y };
}

inline int crossAlignOffset(const Modifier& child,
                            const Modifier& parent,
                            int available,
                            int childSize,
                            detail::Axis axis) {
    const auto onAxis = [axis](const Modifier& m) {
        return (axis == detail::Axis::X ? m.alignX_ : m.alignY_).or_else([&] { return m.align_; });
    };
    const Modifier::Align a =
        onAxis(child).or_else([&] { return onAxis(parent); }).value_or(Modifier::Align::Start);
    if (a == Modifier::Align::Center) return (available - childSize) / 2;
    if (a == Modifier::Align::End) return available - childSize;
    return 0;
}

// The part of `space` that goes to a child, when `before` is the weight of the
// weighted children before it. The parts add up to exactly `space`.
inline int weightShare(int space, float before, float weight, float total) {
    const auto upTo = [&](float w) {
        return static_cast<int>(static_cast<float>(space) * (w / total));
    };
    return upTo(before + weight) - upTo(before);
}

// ---------------------------------------------------------------------------
// ColumnNode — stacks children vertically.
// ---------------------------------------------------------------------------
struct ColumnNode : Node {
    int spacing = 0;
    std::vector<Node*> flatChildren_;
    std::vector<Size> childSizes_;

    explicit ColumnNode(Modifier m, int spacing_ = 0)
        : Node(NodeKind::Column, std::move(m)), spacing(spacing_) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        spacing = static_cast<const ColumnNode&>(src).spacing;
    }

    Size measure(const Constraints& c, Composer& comp) override {
        Size r = measureWithModifier(mod, c, [&](const Constraints& ic) {
            flatChildren_.clear();
            childSizes_.clear();
            if (contentGroup) {
                forEachNodeToLayOut(*contentGroup, comp, [&](Node& ch) {
                    flatChildren_.push_back(&ch);
                });
            }
            float totalWeight = 0.f;
            for (Node* ch : flatChildren_)
                if (ch->mod.weight_ > 0.f) totalWeight += ch->mod.weight_;
            const int room = ic.maxH;   // what weight() shares out
            const bool weighted =
                totalWeight > 0.f && room < Constraints::kUnbounded;

            // First the children that size themselves. One that fills the height
            // is offered the height still left, so that it takes the rest; the
            // others are measured without a limit, and may run past the end...
            childSizes_.resize(flatChildren_.size());
            int maxW = 0;
            int sumH = 0;
            for (size_t i = 0; i < flatChildren_.size(); ++i) {
                Node* ch = flatChildren_[i];
                if (i > 0) sumH += spacing;
                if (weighted && ch->mod.weight_ > 0.f) continue;
                const int leftH = room >= Constraints::kUnbounded || !ch->mod.fillMaxHeight_
                                      ? Constraints::kUnbounded
                                      : std::max(0, room - sumH);
                Constraints cc{0, ic.maxW, 0, leftH};
                ch->measuredSize = ch->measure(cc, comp);
                childSizes_[i] = ch->measuredSize;
                maxW = std::max(maxW, childSizes_[i].w);
                sumH += childSizes_[i].h;
            }
            // ...then the weighted ones share the height that is left.
            if (weighted) {
                const int left = std::max(0, room - sumH);
                float before = 0.f;
                for (size_t i = 0; i < flatChildren_.size(); ++i) {
                    Node* ch = flatChildren_[i];
                    if (ch->mod.weight_ <= 0.f) continue;
                    const int h = weightShare(left, before, ch->mod.weight_,
                                              totalWeight);
                    before += ch->mod.weight_;
                    ch->measuredSize =
                        ch->measure(Constraints{0, ic.maxW, h, h}, comp);
                    childSizes_[i] = {ch->measuredSize.w, h};
                    maxW = std::max(maxW, ch->measuredSize.w);
                    sumH += h;
                }
            }
            return Size{maxW, sumH};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
        int cy = y + mod.padTop();
        for (size_t i = 0; i < flatChildren_.size(); ++i) {
            Node* ch = flatChildren_[i];
            const int childW = (i < childSizes_.size()) ? childSizes_[i].w : ch->measuredSize.w;
            const int childH = (i < childSizes_.size()) ? childSizes_[i].h : ch->measuredSize.h;
            const int availW = measuredSize.w - mod.padLeft() - mod.padRight();
            const int childX =
                x + mod.padLeft() + crossAlignOffset(ch->mod, mod, availW, childW, detail::Axis::X);
            ch->place(childX, cy);
            if (ch->mod.weight_ > 0.f) ch->bounds.h = childH;
            cy += childH + spacing;
        }
    }

    int narrowestWidth() const override {
        int widest = 0;
        for (const Node* ch : flatChildren_) {
            widest = std::max(widest, ch->narrowestWidth());
        }
        return narrowestAround(widest);
    }

    void draw(Canvas&) override {}
};

// ---------------------------------------------------------------------------
// RowNode — stacks children horizontally.
// ---------------------------------------------------------------------------
struct RowNode : Node {
    int spacing = 0;
    std::vector<Node*> flatChildren_;
    std::vector<Size> childSizes_;

    explicit RowNode(Modifier m, int spacing_ = 0)
        : Node(NodeKind::Row, std::move(m)), spacing(spacing_) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        spacing = static_cast<const RowNode&>(src).spacing;
    }

    Size measure(const Constraints& c, Composer& comp) override {
        Size r = measureWithModifier(mod, c, [&](const Constraints& ic) {
            flatChildren_.clear();
            childSizes_.clear();
            if (contentGroup) {
                forEachNodeToLayOut(*contentGroup, comp, [&](Node& ch) {
                    flatChildren_.push_back(&ch);
                });
            }
            float totalWeight = 0.f;
            for (Node* ch : flatChildren_)
                if (ch->mod.weight_ > 0.f) totalWeight += ch->mod.weight_;
            const int room = ic.maxW;   // what weight() shares out
            const bool weighted =
                totalWeight > 0.f && room < Constraints::kUnbounded;

            // As in ColumnNode, along the width.
            childSizes_.resize(flatChildren_.size());
            measureFreeChildren(ic, weighted, comp);
            int maxH = 0;
            int sumW = 0;
            for (size_t i = 0; i < flatChildren_.size(); ++i) {
                Node* ch = flatChildren_[i];
                if (i > 0) sumW += spacing;
                if (weighted && ch->mod.weight_ > 0.f) continue;
                if (takesTheRest(*ch, ic)) {
                    const Constraints left{0, std::max(0, room - sumW), 0, ic.maxH};
                    ch->measuredSize = ch->measure(left, comp);
                }
                childSizes_[i] = ch->measuredSize;
                maxH = std::max(maxH, childSizes_[i].h);
                sumW += childSizes_[i].w;
            }
            if (weighted) {
                const int left = std::max(0, room - sumW);
                float before = 0.f;
                for (size_t i = 0; i < flatChildren_.size(); ++i) {
                    Node* ch = flatChildren_[i];
                    if (ch->mod.weight_ <= 0.f) continue;
                    const int w = weightShare(left, before, ch->mod.weight_,
                                              totalWeight);
                    before += ch->mod.weight_;
                    ch->measuredSize =
                        ch->measure(Constraints{w, w, 0, ic.maxH}, comp);
                    childSizes_[i] = {w, ch->measuredSize.h};
                    maxH = std::max(maxH, ch->measuredSize.h);
                    sumW += w;
                }
            }
            return Size{sumW, maxH};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
        int cx = x + mod.padLeft();
        for (size_t i = 0; i < flatChildren_.size(); ++i) {
            Node* ch = flatChildren_[i];
            const int childW = (i < childSizes_.size()) ? childSizes_[i].w : ch->measuredSize.w;
            const int childH = (i < childSizes_.size()) ? childSizes_[i].h : ch->measuredSize.h;
            const int availH = measuredSize.h - mod.padTop() - mod.padBottom();
            const int childY =
                y + mod.padTop() + crossAlignOffset(ch->mod, mod, availH, childH, detail::Axis::Y);
            ch->place(cx, childY);
            if (ch->mod.weight_ > 0.f) ch->bounds.w = childW;
            cx += childW + spacing;
        }
    }

    int narrowestWidth() const override {
        int sum = spacing * std::max(0, static_cast<int>(flatChildren_.size()) - 1);
        for (const Node* ch : flatChildren_) {
            sum += ch->narrowestWidth();
        }
        return narrowestAround(sum);
    }

    void draw(Canvas&) override {}

private:
    static bool takesTheRest(const Node& ch, const Constraints& room) {
        return ch.mod.fillMaxWidth_ && room.hasBoundedWidth();
    }

    // Measures the children with neither a weight nor fillMaxWidth(). Each has the
    // width it wants. When that is more than there is, those with text in them
    // get less, and the text wraps.
    void measureFreeChildren(const Constraints& room, bool weighted, Composer& comp) {
        std::vector<Node*> free;
        std::vector<detail::ChildWidth> widths;
        long long sum = 0;
        for (Node* ch : flatChildren_) {
            if ((weighted && ch->mod.weight_ > 0.f) || takesTheRest(*ch, room)) {
                continue;
            }
            ch->measuredSize =
                ch->measure(Constraints{0, Constraints::kUnbounded, 0, room.maxH}, comp);
            free.push_back(ch);
            widths.push_back({ch->measuredSize.w, ch->narrowestWidth()});
            sum += ch->measuredSize.w;
        }
        if (!room.hasBoundedWidth() || flatChildren_.empty()) {
            return;
        }
        const int left =
            std::max(0, room.maxW - spacing * (static_cast<int>(flatChildren_.size()) - 1));
        if (sum <= left) {
            return;
        }
        const int limit = detail::commonLimit(widths, left);
        for (std::size_t i = 0; i < free.size(); ++i) {
            const int width = widths[i].within(limit);
            if (width < widths[i].whole) {
                free[i]->measuredSize = free[i]->measure(Constraints{0, width, 0, room.maxH}, comp);
            }
        }
    }
};

// ---------------------------------------------------------------------------
// BoxNode — overlays children (later children draw on top).
// ---------------------------------------------------------------------------
struct BoxNode : Node {
    std::vector<Node*> flatChildren_;

    explicit BoxNode(Modifier m) : Node(NodeKind::Box, std::move(m)) {}

    Size measure(const Constraints& c, Composer& comp) override {
        Size r = measureWithModifier(mod, c, [&](const Constraints& ic) {
            flatChildren_.clear();
            if (contentGroup) {
                forEachNodeToLayOut(*contentGroup, comp, [&](Node& ch) {
                    flatChildren_.push_back(&ch);
                });
            }
            int w = 0, h = 0;
            for (Node* ch : flatChildren_) {
                Constraints cc{0, ic.maxW, 0, ic.maxH};
                Size s = ch->measure(cc, comp);
                ch->measuredSize = s;
                w = std::max(w, s.w);
                h = std::max(h, s.h);
            }
            return Size{w, h};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
        const int availW = measuredSize.w - mod.padLeft() - mod.padRight();
        const int availH = measuredSize.h - mod.padTop() - mod.padBottom();
        for (Node* ch : flatChildren_) {
            const int childX =
                x + mod.padLeft() +
                crossAlignOffset(ch->mod, mod, availW, ch->measuredSize.w, detail::Axis::X);
            const int childY =
                y + mod.padTop() +
                crossAlignOffset(ch->mod, mod, availH, ch->measuredSize.h, detail::Axis::Y);
            ch->place(childX, childY);
        }
    }

    int narrowestWidth() const override {
        int widest = 0;
        for (const Node* ch : flatChildren_) {
            widest = std::max(widest, ch->narrowestWidth());
        }
        return narrowestAround(widest);
    }

    void draw(Canvas&) override {}
};

// ---------------------------------------------------------------------------
// ThemeNode — transparent container that establishes a theme for its subtree
// while it is materialized (built by WithTheme in element.hpp). Inherits
// BoxNode's layout; materialize pushes the theme guard for the whole subtree,
// so deferred sections at ANY depth resolve currentTheme() against it.
// ---------------------------------------------------------------------------
struct ThemeNode : BoxNode {
    State<Theme> themeState;

    explicit ThemeNode(State<Theme> ts) : BoxNode(Modifier{}), themeState(std::move(ts)) {
        kind = NodeKind::Theme;
    }

    std::optional<Color> windowBackground() const override {
        return themeState.value().background;
    }

    void applyConfig(const Node& src) override {
        BoxNode::applyConfig(src);
        themeState = static_cast<const ThemeNode&>(src).themeState;
    }
};

// ---------------------------------------------------------------------------
// TextNode — wraps to the width it is offered.
// ---------------------------------------------------------------------------
struct TextNode : Node {
    std::string text;
    Font font;
    Color color;
    std::optional<int> maxLines;
    TextAlign align = TextAlign::Start;

    TextNode(Modifier m, std::string text_, Font font_ = {}, Color color_ = Colors::text)
        : Node(NodeKind::Text, std::move(m)),
          text(std::move(text_)),
          font(std::move(font_)),
          color(color_) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const TextNode&>(src);
        if (text != o.text || font != o.font || maxLines != o.maxLines || align != o.align) {
            m_whole.reset();
            m_wrapped.reset();
        }
        text = o.text;
        font = o.font;
        color = o.color;
        maxLines = o.maxLines;
        align = o.align;
    }

    Size measure(const Constraints& c, Composer& comp) override {
        Size r = measureWithModifier(mod, c, [&](const Constraints& room) {
            if (!m_whole) {
                m_whole = comp.measureText(text, font);
            }
            const bool linesFit = !maxLines || text.find('\n') == std::string::npos;
            // With no width at all, nothing can be seen: a line for each character
            // would only make the parent tall.
            m_showsWhole = room.maxW <= 0 || (m_whole->w <= room.maxW && linesFit);
            if (!m_showsWhole && (!m_wrapped || m_wrapped->width != room.maxW)) {
                m_wrapped = wrap(room.maxW, comp);
            }
            return m_showsWhole ? *m_whole : m_wrapped->size;
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
    }

    int narrowestWidth() const override {
        // Room for a few letters, or the text is of no use.
        return narrowestAround(std::min(m_whole ? m_whole->w : 0, static_cast<int>(font.size * 3)));
    }

    // Clear of the letters, which fill the bounds.
    std::optional<FocusRing> focusRing() const override {
        if (!mod.clickable_) return std::nullopt;
        return FocusRing{{bounds.x - 4, bounds.y - 3, bounds.w + 8, bounds.h + 6}, 4.f};
    }

    void draw(Canvas& cv) override {
        const std::string& shown = m_showsWhole ? text : m_wrapped->text;
        const int x = bounds.x + mod.padLeft();
        const int y = bounds.y + mod.padTop();
        if (align == TextAlign::Start) {
            cv.drawText(shown, font, color, x, y);
            return;
        }
        // Each line on its own, as each starts somewhere else.
        const int room = bounds.w - mod.padLeft() - mod.padRight();
        const int height = m_showsWhole ? m_whole->h : m_wrapped->size.h;
        const int count = 1 + static_cast<int>(std::ranges::count(shown, '\n'));
        std::string_view rest = shown;
        for (int line = 0; line < count; ++line) {
            const std::string_view words = rest.substr(0, rest.find('\n'));
            rest.remove_prefix(std::min(words.size() + 1, rest.size()));
            const int offset = detail::alignedOffset(align, room, cv.measureText(words, font).w);
            cv.drawText(words, font, color, x + offset, y + height * line / count);
        }
    }

private:
    // The lines of the text, with a '\n' between, and the width they were made for.
    struct Wrapped {
        int width;
        std::string text;
        Size size;
    };
    // Both are kept, as finding the lines measures the text many times, and a Row
    // may ask for both in one layout.
    std::optional<Size> m_whole;
    std::optional<Wrapped> m_wrapped;
    bool m_showsWhole = true;

    Wrapped wrap(int width, Composer& comp) const {
        const std::vector<std::string> lines =
            detail::breakLines(text, width, maxLines, [&](std::string_view line) {
                return comp.measureText(line, font).w;
            });
        std::string joined = lines.front();
        for (std::size_t i = 1; i < lines.size(); ++i) {
            joined += '\n' + lines[i];
        }
        const Size size = comp.measureText(joined, font);
        return {width, std::move(joined), size};
    }
};

// Above and below the text of a Button, TextField, NumberField, Dropdown and
// SegmentedButtons. All are as tall as a line of the theme's bodyFont with this
// around it, so that they line up in a Row.
inline constexpr int kControlPadV = 6;

// ---------------------------------------------------------------------------
// ButtonNode
// ---------------------------------------------------------------------------
struct ButtonNode : Node {
    std::string label;
    Font font;
    Font bodyFont = currentTheme().bodyFont;   // gives the height, with what is beside it
    Color bg;
    Color fg;
    Color line{0, 0, 0, 0}; // an outline; none when transparent
    bool enabled = true;   // a disabled button is dimmed, and takes no clicks
    int radius = 6;
    int trailing = 0;   // room after the label, for a mark a kind of button adds

    ButtonNode(Modifier m, std::string label_, Color bg_ = Colors::primary,
               Color fg_ = Colors::white, Font font_ = {})
        : Node(NodeKind::Button, std::move(m)),
          label(std::move(label_)),
          font(std::move(font_)),
          bg(bg_),
          fg(fg_) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const ButtonNode&>(src);
        label = o.label;
        font = o.font;
        bodyFont = o.bodyFont;
        bg = o.bg;
        fg = o.fg;
        line = o.line;
        enabled = o.enabled;
    }

    Size measure(const Constraints& c, Composer& comp) override {
        const Size t = comp.measureText(label, font);
        Size r = measureWithModifier(mod, c, [&](const Constraints&) {
            const int line = std::max(t.h, comp.measureText("Ag", bodyFont).h);
            return Size{t.w + 24 + trailing, line + 2 * kControlPadV};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
    }

    bool isEnabled() const override { return enabled; }

    std::optional<FocusRing> focusRing() const override {
        return FocusRing{bounds, static_cast<float>(radius)};
    }

    void draw(Canvas& cv) override {
        const auto dim = [this](Color c) {
            return enabled ? c : c.withAlpha(static_cast<uint8_t>(c.a * 45 / 100));
        };
        Color fill = bg;
        if (enabled && bg.a == 0) {   // no fill of its own: a tint of the text
            if (pressed) fill = fg.withAlpha(40);
            else if (hovered) fill = fg.withAlpha(20);
        } else if (enabled) {
            if (pressed) fill = darken(bg, 0.18f);
            else if (hovered) fill = lighten(bg, 0.07f);
        }
        const float rad = static_cast<float>(radius);
        if (fill.a) cv.fillRoundedRect(bounds, rad, dim(fill));
        if (line.a) cv.strokeRoundedRect(bounds, rad, 1.f, dim(line));
        const Size t = cv.measureText(label, font);
        cv.drawText(label, font, dim(fg),
                    bounds.x + (bounds.w - trailing - t.w) / 2,
                    bounds.y + (bounds.h - t.h) / 2);
    }
};

// ---------------------------------------------------------------------------
// SpacerNode
// ---------------------------------------------------------------------------
struct SpacerNode : Node {
    explicit SpacerNode(Modifier m) : Node(NodeKind::Spacer, std::move(m)) {}

    Size measure(const Constraints& c, Composer& comp) override {
        (void)comp;
        Size r = measureWithModifier(mod, c, [&](const Constraints&) {
            return Size{0, 0};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
    }

    void draw(Canvas&) override {}
};

// ---------------------------------------------------------------------------
// DrawAreaNode — content drawn by the app (see DrawArea in element.hpp).
// ---------------------------------------------------------------------------
struct DrawAreaNode : Node {
    std::function<void(DrawScope&)> onDraw;
    int ownerGroupId;              // the section that built this node
    Composer* composer = nullptr;  // set by measure(), which precedes draw()

    DrawAreaNode(Modifier m, std::function<void(DrawScope&)> onDraw_)
        : Node(NodeKind::DrawArea, std::move(m)),
          onDraw(std::move(onDraw_)),
          ownerGroupId(currentComposerGroupId()) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const DrawAreaNode&>(src);
        onDraw = o.onDraw;
        ownerGroupId = o.ownerGroupId;
    }

    Size measure(const Constraints& c, Composer& comp) override {
        composer = &comp;
        Size r = measureWithModifier(mod, c, [&](const Constraints&) {
            return Size{0, 0};   // no size of its own
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
    }

    void draw(Canvas& cv) override {
        const Rect area = innerBounds();
        if (!onDraw || !composer || area.w <= 0 || area.h <= 0) return;
        try {
            composer->trackReads(ownerGroupId, [&] {
                DrawScope scope(cv, area);
                onDraw(scope);
            });
        } catch (...) {
            // Same boundary as click handlers: skip this drawing, keep the
            // rest of the frame.
            composer->reportError("onDraw threw: " +
                                  describeException(std::current_exception()));
        }
    }
};

// ---------------------------------------------------------------------------
// ImageNode — a bitmap (see Image in element.hpp).
// ---------------------------------------------------------------------------

// How an Image fills its element when their shapes differ.
enum class ContentScale {
    Fit,         // as large as fits, whole, keeping its shape (the default)
    Crop,        // covers the element, keeping its shape; the rest is cut off
    FillBounds,  // stretched to the element
    None,        // at its own size, centered; cut off if larger
};

struct ImageNode : Node {
    Bitmap bitmap;
    ContentScale scale = ContentScale::Fit;

    ImageNode(Modifier m, Bitmap b, ContentScale s = ContentScale::Fit)
        : Node(NodeKind::Image, std::move(m)), bitmap(std::move(b)), scale(s) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const ImageNode&>(src);
        bitmap = o.bitmap;
        scale = o.scale;
    }

    // Its own size is the bitmap's, one pixel per DIP, made smaller to fit
    // the space it is given.
    Size measure(const Constraints& c, Composer&) override {
        Size r = measureWithModifier(mod, c, [&](const Constraints& ic) {
            if (bitmap.empty()) return Size{0, 0};
            const double w = bitmap.width(), h = bitmap.height();
            double f = 1.0;
            if (ic.hasBoundedWidth() && w > ic.maxW) f = std::min(f, ic.maxW / w);
            if (ic.hasBoundedHeight() && h > ic.maxH) f = std::min(f, ic.maxH / h);
            return Size{static_cast<int>(std::lround(w * f)),
                        static_cast<int>(std::lround(h * f))};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
    }

    // Where the bitmap goes in area.
    RectF destination(const Rect& area) const {
        const float w = static_cast<float>(bitmap.width());
        const float h = static_cast<float>(bitmap.height());
        float f = 1.f;
        switch (scale) {
            case ContentScale::FillBounds: return RectF(area);
            case ContentScale::Fit: f = std::min(area.w / w, area.h / h); break;
            case ContentScale::Crop: f = std::max(area.w / w, area.h / h); break;
            case ContentScale::None: break;
        }
        const float dw = w * f, dh = h * f;
        return RectF(static_cast<float>(area.x) + (static_cast<float>(area.w) - dw) / 2.f,
                     static_cast<float>(area.y) + (static_cast<float>(area.h) - dh) / 2.f, dw, dh);
    }

    void draw(Canvas& cv) override {
        const Rect area = innerBounds();
        if (bitmap.empty() || area.w <= 0 || area.h <= 0) return;
        const RectF dest = destination(area);
        const bool overflows = dest.x < static_cast<float>(area.x) ||
                               dest.y < static_cast<float>(area.y) ||
                               dest.x + dest.w > static_cast<float>(area.x + area.w) ||
                               dest.y + dest.h > static_cast<float>(area.y + area.h);
        if (overflows) cv.pushClip(area);
        cv.drawImage(bitmap, dest);
        if (overflows) cv.popClip();
    }
};

// ---------------------------------------------------------------------------
// SwitchNode — controlled toggle track + knob.
// ---------------------------------------------------------------------------
struct SwitchNode : Node {
    bool on = false;
    bool enabled = true;
    Color onColor = Colors::primary;
    Color offColor = Colors::trackOff;
    Color knobColor = Colors::white;

    SwitchNode(Modifier m, bool on_ = false,
               Color onColor_ = Colors::primary,
               Color offColor_ = Colors::trackOff,
               Color knobColor_ = Colors::white)
        : Node(NodeKind::Switch, std::move(m)), on(on_),
          onColor(onColor_), offColor(offColor_), knobColor(knobColor_) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const SwitchNode&>(src);
        on = o.on;
        enabled = o.enabled;
        onColor = o.onColor;
        offColor = o.offColor;
        knobColor = o.knobColor;
    }

    Size measure(const Constraints& c, Composer& comp) override {
        (void)comp;
        Size r = measureWithModifier(mod, c, [&](const Constraints&) {
            return Size{44, 26};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
    }

    bool isEnabled() const override { return enabled; }

    std::optional<FocusRing> focusRing() const override {
        return FocusRing{bounds, static_cast<float>(bounds.h) / 2.f};
    }

    void draw(Canvas& cv) override {
        const auto dim = [this](Color color) {
            return enabled ? color : color.withAlpha(static_cast<uint8_t>(color.a * 45 / 100));
        };
        const float radius = static_cast<float>(bounds.h) / 2.f;
        Color track;
        if (!enabled) {
            track = on ? onColor : offColor;
        } else if (on) {
            track = pressed ? darken(onColor, 0.15f)
                            : hovered ? lighten(onColor, 0.10f)
                                      : onColor;
        } else {
            track = pressed ? darken(offColor, 0.15f)
                            : hovered ? lighten(offColor, 0.10f)
                                      : offColor;
        }
        cv.fillRoundedRect(bounds, radius, dim(track));
        const int knobD = bounds.h - 6;
        const int knobX = on ? bounds.right() - 3 - knobD : bounds.x + 3;
        cv.fillRoundedRect(Rect{knobX, bounds.y + 3, knobD, knobD},
                           static_cast<float>(knobD) / 2.f, dim(knobColor));
    }
};

namespace detail {

// The app may replace a text at any time: moves the caret and the selection's
// other edge (-1: no selection) back into it.
inline void keepInText(const std::string& text, int& caret, int& selAnchor) {
    const auto floor = [&text](int pos) {
        return static_cast<int>(utf8Floor(text, static_cast<size_t>(std::max(0, pos))));
    };
    caret = floor(caret);
    if (selAnchor >= 0) {
        selAnchor = floor(selAnchor);
    }
}

enum class EditKey { None, Copy, Cut, Paste };

// Not with Alt: AltGr is Ctrl+Alt on Windows, and types a letter.
constexpr EditKey editKey(const KeyEvent& e) {
    if (e.mods == Mods::Ctrl) {
        switch (e.key) {
            case Key::C:
            case Key::Insert: return EditKey::Copy;
            case Key::X: return EditKey::Cut;
            case Key::V: return EditKey::Paste;
            default: return EditKey::None;
        }
    }
    if (e.mods == Mods::Shift) {
        if (e.key == Key::Insert) return EditKey::Paste;
        if (e.key == Key::Delete) return EditKey::Cut;
    }
    return EditKey::None;
}

// The clipboard keys of a text field, whose text is `text`. False: the key is another
// one, or there is nothing selected for it.
template <typename Field>
bool useClipboard(Field& field, const KeyEvent& e, const std::string& text, bool oneLine) {
    const EditKey key = editKey(e);
    if (key == EditKey::Paste) {
        if (const std::string pasted = pastedText(currentClipboard().read(), oneLine);
            !pasted.empty()) {
            field.handleTextInput(pasted);
        }
        return true;
    }
    if (key == EditKey::None || !field.hasSelection()) {
        return false;
    }
    const auto start = static_cast<std::size_t>(field.selStart());
    const auto end = static_cast<std::size_t>(field.selEnd());
    currentClipboard().write(text.substr(start, end - start));
    if (key == EditKey::Cut) {
        field.handleTextInput({});
    }
    return true;
}

} // namespace detail

// ---------------------------------------------------------------------------
// TextFieldNode — single-line editable text.
//
// Controlled by a State<std::string> (the single source of truth): typing
// writes it, external writes are reflected. The owning section is
// subscribed to the value when the node is built, so edits recompose exactly
// that section. The caret is per-node interaction state and survives
// recomposition (the node is reused by identity).
// ---------------------------------------------------------------------------
struct TextFieldNode : Node {
    static constexpr int kPadH = 6;    // internal horizontal padding
    static constexpr int kPadV = kControlPadV;
    static constexpr int kMinW = 120;  // default minimum field width

    State<std::string> value;
    Font font;
    Color textColor;
    Color bg;
    Color borderColor;
    Color caretColor;
    int caret = 0;      // byte index into value.get() (on a UTF-8 boundary);
                        // also the selection's ACTIVE edge while dragging
    int selAnchor = -1; // fixed selection edge (byte index); -1 = no selection
    int scrollX = 0;    // horizontal scroll so the caret stays visible

    TextFieldNode(Modifier m, State<std::string> v,
                  Font font_ = currentTheme().bodyFont,
                  Color textColor_ = currentTheme().text,
                  Color bg_ = currentTheme().surface,
                  Color borderColor_ = currentTheme().border,
                  Color caretColor_ = currentTheme().primary)
        : Node(NodeKind::TextField, std::move(m)),
          value(std::move(v)), font(std::move(font_)), textColor(textColor_),
          bg(bg_), borderColor(borderColor_), caretColor(caretColor_) {
        // Subscribe the owning group to the value: typing writes this State,
        // so the section that built the field must recompose. (Reads during
        // measure/draw happen outside a group run and would record nothing.)
        (void)value.value();
    }

    bool isFocusable() const override { return true; }
    bool takesText() const override { return true; }
    Cursor ownCursor() const override { return Cursor::Text; }

    bool hasSelection() const {
        return selAnchor >= 0 && selAnchor != caret;
    }
    int selStart() const { return selAnchor < caret ? selAnchor : caret; }
    int selEnd() const { return selAnchor > caret ? selAnchor : caret; }

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const TextFieldNode&>(src);
        value = o.value;
        font = o.font;
        textColor = o.textColor;
        bg = o.bg;
        borderColor = o.borderColor;
        caretColor = o.caretColor;
        // caret / selAnchor / scrollX / focused are interaction state —
        // preserved.
    }

    Size measure(const Constraints& c, Composer& comp) override {
        Size t = comp.measureText(value.value(), font);
        if (t.h <= 0) {
            // Empty text measures 0 tall on real canvases — an empty field
            // would collapse to a thin strip. Use the font's line height.
            t.h = comp.measureText(" ", font).h;
        }
        Size r = measureWithModifier(mod, c, [&](const Constraints&) {
            return Size{std::max(t.w + 2 * kPadH, kMinW), t.h + 2 * kPadV};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
    }

    // Rendered width of the text before byte index caret. Measured as ONE
    // layout of the prefix (never summed per character): per-character
    // measureText calls each round their width up, and summing those rounded
    // values drifts the caret progressively past the real glyph positions
    // with proportional fonts. A single prefix layout matches the advance of
    // the text drawn by drawText within 1px, exactly like onFocus does.
    static int prefixWidth(Canvas& cv, const std::string& text, int caret,
                           const Font& font) {
        return cv.measureText(std::string_view(text.data(),
                                               static_cast<size_t>(caret)),
                              font)
            .w;
    }

    // Byte caret nearest to a click/drag x (clamped to the field's edges).
    int caretFromX(Composer& comp, int x) const {
        const std::string text = value.value();
        const int baseX = bounds.x + mod.padLeft() + kPadH - scrollX;
        const int contentX = bounds.x + mod.padLeft();
        const int contentW = bounds.w - mod.padLeft() - mod.padRight();
        if (x <= contentX) return 0;
        if (x >= contentX + contentW) return static_cast<int>(text.size());
        int best = static_cast<int>(text.size());
        int bestDist = 1 << 30;
        size_t i = 0;
        for (;;) {
            const int px = baseX + comp.measureText(
                                       std::string_view(text.data(), i), font)
                                       .w;
            const int dist = px > x ? px - x : x - px;
            if (dist < bestDist) {
                bestDist = dist;
                best = static_cast<int>(i);
            }
            if (i >= text.size()) break;
            i = utf8NextBoundary(text, i);
        }
        return best;
    }

    void onFocus(Composer& comp, int x, int) override {
        caret = caretFromX(comp, x);
        selAnchor = -1;   // a plain click clears any selection
    }

    void onDrag(Composer& comp, int x, int) override {
        if (selAnchor < 0) selAnchor = caret;   // anchor at the press point
        caret = caretFromX(comp, x);
    }

    // Insert UTF-8 text, replacing the selection if any; writes the State.
    bool handleTextInput(std::string_view text) override {
        std::string cur = value.value();
        detail::keepInText(cur, caret, selAnchor);
        size_t start = static_cast<size_t>(caret);
        size_t end = start;
        if (hasSelection()) {
            start = static_cast<size_t>(selStart());
            end = static_cast<size_t>(selEnd());
        }
        std::string next;
        next.reserve(cur.size() - (end - start) + text.size());
        next.append(cur, 0, start);
        next.append(text);
        next.append(cur, end);
        caret = static_cast<int>(start + text.size());
        selAnchor = -1;
        value.set(std::move(next));
        return true;
    }

    bool handleKeyDown(const KeyEvent& ev, Composer&) override {
        const Key keyCode = ev.key;
        std::string cur = value.value();
        detail::keepInText(cur, caret, selAnchor);
        const size_t pos = static_cast<size_t>(caret);
        const bool shift = ev.shift();
        const bool ctrl = ev.ctrl();
        const bool alt = ev.alt();

        if (detail::useClipboard(*this, ev, cur, true)) {
            return true;
        }
        // Ctrl+A selects all — but NOT when Alt is held too: Windows reports
        // AltGr as Ctrl+Alt, so AltGr+a (e.g. Polish ą/Ą) would otherwise
        // select everything and the following WM_CHAR would wipe the field.
        if (ctrl && !alt && keyCode == Key::A) {
            selAnchor = 0;
            caret = static_cast<int>(cur.size());
            return true;
        }
        switch (keyCode) {
            case Key::Backspace:
            case Key::Delete: {
                size_t s = pos, e = pos;
                if (hasSelection()) {
                    s = static_cast<size_t>(selStart());
                    e = static_cast<size_t>(selEnd());
                } else if (keyCode == Key::Backspace && pos > 0) {
                    s = utf8PrevBoundary(cur, pos);
                } else if (keyCode == Key::Delete && pos < cur.size()) {
                    e = utf8NextBoundary(cur, pos);
                } else {
                    return false;
                }
                value.set(cur.substr(0, s) + cur.substr(e));
                caret = static_cast<int>(s);
                selAnchor = -1;
                return true;
            }
            case Key::Left:
            case Key::Right:
            case Key::Home:
            case Key::End: {
                size_t np = pos;
                switch (keyCode) {
                    case Key::Left: np = utf8PrevBoundary(cur, pos); break;
                    case Key::Right: np = utf8NextBoundary(cur, pos); break;
                    case Key::Home: np = 0; break;
                    case Key::End: np = cur.size(); break;
                    default: break;
                }
                if (shift) {
                    if (selAnchor < 0) selAnchor = static_cast<int>(pos);
                    caret = static_cast<int>(np);   // extend the selection
                } else {
                    caret = static_cast<int>(np);
                    selAnchor = -1;                  // collapse it
                }
                return true;
            }
            default:
                return false;
        }
    }

    void draw(Canvas& cv) override {
        const std::string text = value.value();
        detail::keepInText(text, caret, selAnchor);

        const int pl = mod.padLeft(), pt = mod.padTop();
        const int pr = mod.padRight(), pb = mod.padBottom();
        const int contentX = bounds.x + pl;
        const int contentY = bounds.y + pt;
        const int contentW = bounds.w - pl - pr;
        const int contentH = bounds.h - pt - pb;
        const int textX = contentX + kPadH;
        const int textY = contentY + kPadV;

        cv.fillRoundedRect(bounds, 4.f, bg);

        const int caretOffset = prefixWidth(cv, text, caret, font);
        if (focused) {
            // Keep the caret visible (auto-scroll); unfocused shows the start.
            const int viewW = contentW - 2 * kPadH;
            if (caretOffset - scrollX < 0) scrollX = caretOffset;
            else if (viewW > 0 && caretOffset - scrollX >= viewW)
                scrollX = caretOffset - viewW + 2;
            const int maxScroll = std::max(
                0, cv.measureText(text, font).w - std::max(0, viewW));
            scrollX = std::clamp(scrollX, 0, maxScroll);
        } else {
            scrollX = 0;
        }

        cv.pushClip(Rect{contentX, contentY, contentW, contentH});
        if (focused && hasSelection()) {
            const int sx = textX + prefixWidth(cv, text, selStart(), font) - scrollX;
            const int ex = textX + prefixWidth(cv, text, selEnd(), font) - scrollX;
            const int selH = std::max(1, contentH - 2 * kPadV - 2);
            cv.fillRect(Rect{sx, textY + 1, std::max(1, ex - sx), selH},
                        caretColor.withAlpha(70));
        }
        cv.drawText(text, font, textColor, textX - scrollX, textY);
        cv.popClip();

        if (focused) {
            const int cx = textX + caretOffset - scrollX;
            const int caretH = std::max(1, contentH - 2 * kPadV - 2);
            cv.pushClip(bounds);
            cv.fillRect(Rect{cx, textY + 1, 2, caretH}, caretColor);
            cv.popClip();
            cv.strokeRoundedRect(bounds, 4.f, 1.5f, caretColor);
        } else {
            cv.strokeRoundedRect(bounds, 4.f, 1.f, borderColor);
        }
    }
};

// ---------------------------------------------------------------------------
// TextAreaNode — multi-line editable text.
//
// Word-wraps to the content width, scrolls vertically, and shares the
// TextField's editing model (State-controlled, caret + selection, UTF-8).
// Enter inserts a newline; Up/Down move between lines; Home/End are
// line-aware. Vertical scroll keeps the caret visible; there is no
// horizontal scroll in v1 (long unbroken lines clip).
// ---------------------------------------------------------------------------
struct TextAreaNode : Node {
    static constexpr int kPadH = 8;    // internal horizontal padding
    static constexpr int kPadV = 6;    // internal vertical padding
    static constexpr int kMinW = 160;  // default minimum width
    static constexpr int kMinLines = 3;   // default minimum visible lines

    struct LineInfo {
        size_t begin = 0;   // byte offset of the line's first char
        size_t end = 0;     // one past the line's last char (excludes '\n')
        int width = 0;      // measured width of the line's text
    };

    State<std::string> value;
    Font font;
    Color textColor;
    Color bg;
    Color borderColor;
    Color caretColor;
    int caret = 0;          // byte index; the selection's active edge while
                            // dragging
    bool caretAtLineEnd = false;   // where a line wraps, one byte index is both
                                   // its end and the start of the next: true
                                   // for the end
    int selAnchor = -1;     // fixed selection edge; -1 = no selection
    int scrollY = 0;        // vertical scroll so the caret stays visible
    int navX = -1;          // preferred caret x while moving up/down
    std::vector<LineInfo> lines;   // wrapped layout (rebuilt on measure)
    int lineHeight = 14;           // measured line height of the font
    size_t laidOutLen = 0;         // text length the lines_ table covers
    int wrapWidth = -1;            // content width used for wrapping

    TextAreaNode(Modifier m, State<std::string> v,
                 Font font_ = currentTheme().bodyFont,
                 Color textColor_ = currentTheme().text,
                 Color bg_ = currentTheme().surface,
                 Color borderColor_ = currentTheme().border,
                 Color caretColor_ = currentTheme().primary)
        : Node(NodeKind::TextArea, std::move(m)),
          value(std::move(v)), font(std::move(font_)), textColor(textColor_),
          bg(bg_), borderColor(borderColor_), caretColor(caretColor_) {
        // Subscribe the owning group to the value (see TextFieldNode).
        (void)value.value();
    }

    bool isFocusable() const override { return true; }
    bool takesText() const override { return true; }
    Cursor ownCursor() const override { return Cursor::Text; }

    bool hasSelection() const {
        return selAnchor >= 0 && selAnchor != caret;
    }
    int selStart() const { return selAnchor < caret ? selAnchor : caret; }
    int selEnd() const { return selAnchor > caret ? selAnchor : caret; }

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const TextAreaNode&>(src);
        value = o.value;
        font = o.font;
        textColor = o.textColor;
        bg = o.bg;
        borderColor = o.borderColor;
        caretColor = o.caretColor;
        // caret / selAnchor / scrollY / navX / focused are interaction state.
    }

    // ---- wrapped layout ---------------------------------------------------

    // Rebuild lines_ by greedy word-wrap of text to maxW (maxW <= 0 means no
    // wrapping). Uses the Composer's measureText so both D2D and the test
    // canvases agree with how each line is drawn.
    void relayout(Composer& comp, const std::string& text, int maxW) {
        lineHeight = std::max(1, comp.measureText(" ", font).h);
        lines.clear();
        if (maxW <= 0) maxW = 1 << 28;
        size_t pos = 0;
        const size_t n = text.size();
        while (pos <= n) {
            const size_t nl = text.find('\n', pos);
            const size_t hardEnd = (nl == std::string::npos) ? n : nl;
            const size_t end = wrapSegment(comp, text, pos, hardEnd, maxW);
            lines.push_back(
                {pos, end,
                 comp.measureText(std::string_view(text).substr(pos, end - pos),
                                  font).w});
            if (end < hardEnd) {
                pos = end;   // wrapped inside the segment
                continue;
            }
            if (nl != std::string::npos) {
                pos = nl + 1;
                if (pos == n) {   // trailing newline → one empty final line
                    lines.push_back({pos, pos, 0});
                    break;
                }
                continue;
            }
            break;
        }
        if (lines.empty()) lines.push_back({0, 0, 0});
        laidOutLen = text.size();
        wrapWidth = maxW;
    }

    // The end of the longest prefix of text[start, hardEnd) that is at most maxW
    // wide; start when not even one character fits. It measures twice the length
    // until that is too wide, then halves what is left between.
    size_t longestFit(Composer& comp, const std::string& text, size_t start,
                      size_t hardEnd, int maxW) const {
        const auto fits = [&](size_t end) {
            return comp.measureText(std::string_view(text).substr(start, end - start), font).w <=
                   maxW;
        };
        const auto insideCharacter = [&](size_t at) {
            return at < hardEnd && utf8IsContinuation(static_cast<uint8_t>(text[at]));
        };
        const auto characterEnd = [&](size_t at) {
            do {
                ++at;
            } while (insideCharacter(at));
            return at;
        };
        size_t fit = start;        // fits
        size_t tooFar = hardEnd;   // does not, after the first loop
        for (size_t length = 16;; length *= 2) {
            const size_t end = characterEnd(std::min(start + length, hardEnd) - 1);
            if (!fits(end)) {
                tooFar = end;
                break;
            }
            fit = end;
            if (end == hardEnd) {
                return hardEnd;
            }
        }
        while (characterEnd(fit) < tooFar) {
            size_t middle = fit + (tooFar - fit) / 2;
            while (insideCharacter(middle)) {
                --middle;
            }
            if (middle <= fit) {
                middle = characterEnd(fit);
            }
            (fits(middle) ? fit : tooFar) = middle;
        }
        return fit;
    }

    // Keeps the line table fresh even if input arrives before the next layout
    // pass (e.g. a burst of WM_CHARs).
    void refreshLines(Composer& comp, const std::string& text) {
        if (wrapWidth < 0 || text.size() != laidOutLen) {
            relayout(comp, text, wrapWidth < 0 ? (1 << 28) : wrapWidth);
        }
    }

    // Greedy word wrap of text[start, hardEnd): the longest fitting prefix,
    // breaking after the last space inside it (or mid-word if a single word
    // is wider than the line).
    size_t wrapSegment(Composer& comp, const std::string& text, size_t start,
                       size_t hardEnd, int maxW) const {
        if (start >= hardEnd || maxW <= 0) return hardEnd;
        const size_t fitEnd = longestFit(comp, text, start, hardEnd, maxW);
        const size_t i = fitEnd;   // the first character that does not fit
        size_t lastSpace = text.rfind(' ', i);
        if (lastSpace < start) lastSpace = std::string::npos;
        if (fitEnd == start) {
            // Even the first character overflows: hard-break after the
            // longest fitting prefix (at least one full codepoint).
            size_t lo = start;
            while (lo < hardEnd) {
                const size_t next = std::min(utf8NextBoundary(text, lo), hardEnd);
                const std::string_view cand(text.data() + start, next - start);
                if (comp.measureText(cand, font).w > maxW) break;
                lo = next;
            }
            return std::max(lo, utf8NextBoundary(text, start));
        }
        if (i >= hardEnd) return hardEnd;   // the whole segment fits — no wrap
        if (text[fitEnd] == ' ') {
            return fitEnd + 1;   // a word ends at the edge: its space stays with it
        }
        if (lastSpace != std::string::npos && lastSpace + 1 > start &&
            lastSpace + 1 <= fitEnd) {
            return lastSpace + 1;   // break after the last fitting space
        }
        return fitEnd;
    }

    int caretLine() const {
        if (lines.empty()) return 0;
        for (size_t i = 0; i < lines.size(); ++i) {
            if (caret < static_cast<int>(lines[i].begin) ||
                caret > static_cast<int>(lines[i].end)) {
                continue;
            }
            const bool startsNext = i + 1 < lines.size() &&
                                    caret == static_cast<int>(lines[i + 1].begin);
            if (startsNext && !caretAtLineEnd) {
                continue;
            }
            return static_cast<int>(i);
        }
        return static_cast<int>(lines.size()) - 1;
    }

    // Horizontal x of the caret within its line (content-relative).
    int caretX(Composer& comp, const std::string& text) const {
        const LineInfo& l = lines[caretLine()];
        return comp.measureText(std::string_view(text.data() + l.begin,
                                                 caret - l.begin),
                                font).w;
    }

    // Byte caret in `line` whose x is nearest to the given x.
    int byteAtX(Composer& comp, const std::string& text, int line,
                int x) const {
        const LineInfo& l = lines[static_cast<size_t>(line)];
        int best = static_cast<int>(l.begin);
        int bestDist = 1 << 30;
        for (size_t i = l.begin;;) {
            const int px =
                comp.measureText(std::string_view(text.data() + l.begin,
                                                  i - l.begin),
                                 font).w;
            const int dist = px > x ? px - x : x - px;
            if (dist < bestDist) {
                bestDist = dist;
                best = static_cast<int>(i);
            }
            if (i >= l.end) break;
            i = utf8NextBoundary(text, i);
        }
        return best;
    }

    // Puts the caret at a byte index of `line`.
    void moveCaret(int line, int byte) {
        const LineInfo& l = lines[static_cast<size_t>(line)];
        caret = byte;
        caretAtLineEnd = byte == static_cast<int>(l.end) && l.end > l.begin;
    }

    // Puts the caret at the character edge nearest to (x, y).
    void moveCaretToPoint(Composer& comp, int x, int y) {
        const std::string text = value.value();
        refreshLines(comp, text);
        const int top = bounds.y + mod.padTop() + kPadV - scrollY;
        const int left = bounds.x + mod.padLeft() + kPadH;
        const int line =
            std::clamp((y - top) / lineHeight, 0, static_cast<int>(lines.size()) - 1);
        moveCaret(line, byteAtX(comp, text, line, x - left));
        navX = -1;
    }

    void onFocus(Composer& comp, int x, int y) override {
        moveCaretToPoint(comp, x, y);
        selAnchor = -1;
    }

    void onDrag(Composer& comp, int x, int y) override {
        if (selAnchor < 0) selAnchor = caret;   // anchor at the press point
        moveCaretToPoint(comp, x, y);
    }

    // Insert UTF-8 text, replacing the selection if any; writes the State.
    bool handleTextInput(std::string_view text) override {
        std::string cur = value.value();
        detail::keepInText(cur, caret, selAnchor);
        size_t start = static_cast<size_t>(caret);
        size_t end = start;
        if (hasSelection()) {
            start = static_cast<size_t>(selStart());
            end = static_cast<size_t>(selEnd());
        }
        std::string next;
        next.reserve(cur.size() - (end - start) + text.size());
        next.append(cur, 0, start);
        next.append(text);
        next.append(cur, end);
        caret = static_cast<int>(start + text.size());
        caretAtLineEnd = false;
        selAnchor = -1;
        navX = -1;
        value.set(std::move(next));
        return true;
    }

    bool handleKeyDown(const KeyEvent& ev, Composer& comp) override {
        const Key keyCode = ev.key;
        std::string cur = value.value();
        refreshLines(comp, cur);
        detail::keepInText(cur, caret, selAnchor);
        const size_t pos = static_cast<size_t>(caret);
        const bool shift = ev.shift();
        const bool ctrl = ev.ctrl();
        const bool alt = ev.alt();

        if (detail::useClipboard(*this, ev, cur, false)) {
            return true;
        }
        if (ctrl && !alt && keyCode == Key::A) {   // select all
            selAnchor = 0;
            caret = static_cast<int>(cur.size());
            caretAtLineEnd = false;
            navX = -1;
            return true;
        }
        switch (keyCode) {
            case Key::Enter:
                if (ctrl || alt) return false;
                {   // insert a newline (replacing the selection if any)
                    const size_t s = hasSelection() ? static_cast<size_t>(selStart()) : pos;
                    const size_t e = hasSelection() ? static_cast<size_t>(selEnd()) : pos;
                    std::string next;
                    next.reserve(cur.size() - (e - s) + 1);
                    next.append(cur, 0, s);
                    next.push_back('\n');
                    next.append(cur, e);
                    caret = static_cast<int>(s + 1);
                    caretAtLineEnd = false;
                    selAnchor = -1;
                    navX = -1;
                    value.set(std::move(next));
                }
                return true;
            case Key::Backspace:
            case Key::Delete: {
                size_t s = pos, e = pos;
                if (hasSelection()) {
                    s = static_cast<size_t>(selStart());
                    e = static_cast<size_t>(selEnd());
                } else if (keyCode == Key::Backspace && pos > 0) {
                    s = utf8PrevBoundary(cur, pos);
                } else if (keyCode == Key::Delete && pos < cur.size()) {
                    e = utf8NextBoundary(cur, pos);
                } else {
                    return false;
                }
                value.set(cur.substr(0, s) + cur.substr(e));
                caret = static_cast<int>(s);
                caretAtLineEnd = false;
                selAnchor = -1;
                navX = -1;
                return true;
            }
            case Key::Left:
            case Key::Right: {
                const size_t np = (keyCode == Key::Left)
                                      ? utf8PrevBoundary(cur, pos)
                                      : utf8NextBoundary(cur, pos);
                if (shift) {
                    if (selAnchor < 0) selAnchor = static_cast<int>(pos);
                    caret = static_cast<int>(np);
                } else {
                    caret = static_cast<int>(np);
                    selAnchor = -1;
                }
                caretAtLineEnd = false;
                navX = -1;
                return true;
            }
            case Key::Up:
            case Key::Down: {
                const int cl = caretLine();
                if ((keyCode == Key::Up && cl == 0) ||
                    (keyCode == Key::Down &&
                     cl == static_cast<int>(lines.size()) - 1)) {
                    return false;
                }
                if (navX < 0) navX = caretX(comp, cur);
                const int line = cl + (keyCode == Key::Up ? -1 : 1);
                if (!shift) {
                    selAnchor = -1;
                } else if (selAnchor < 0) {
                    selAnchor = caret;
                }
                moveCaret(line, byteAtX(comp, cur, line, navX));
                return true;
            }
            case Key::Home:
            case Key::End: {
                const int cl = caretLine();
                const int np = (keyCode == Key::Home)
                                   ? static_cast<int>(lines[static_cast<size_t>(cl)].begin)
                                   : static_cast<int>(lines[static_cast<size_t>(cl)].end);
                if (!shift) {
                    selAnchor = -1;
                } else if (selAnchor < 0) {
                    selAnchor = caret;
                }
                moveCaret(cl, np);
                navX = -1;
                return true;
            }
            default:
                return false;
        }
    }

    Size measure(const Constraints& c, Composer& comp) override {
        const std::string text = value.value();
        const int pl = mod.padLeft();
        const int pr = mod.padRight();
        // The width the text wraps to: the effective content width, honoring
        // size / fillMaxWidth overrides (not just the constraint max).
        int contentMaxW = c.maxW - pl - pr - 2 * kPadH;
        if (mod.size_ && mod.size_->w >= 0) {
            contentMaxW = c.clampW(mod.size_->w) - pl - pr - 2 * kPadH;
        } else if (mod.fillMaxWidth_ && c.hasBoundedWidth()) {
            contentMaxW = static_cast<int>(static_cast<float>(c.maxW) *
                                           mod.fillFraction_) -
                          pl - pr - 2 * kPadH;
        }
        int wrapW = contentMaxW;
        if (wrapW < 20 || (!mod.size_ && !mod.fillMaxWidth_ &&
                           c.maxW >= Constraints::kUnbounded)) {
            wrapW = 1 << 28;   // effectively no wrapping
        }
        relayout(comp, text, wrapW);
        const int contentH = static_cast<int>(lines.size()) * lineHeight;
        int textW = 0;
        for (const LineInfo& l : lines) textW = std::max(textW, l.width);
        Size r = measureWithModifier(mod, c, [&](const Constraints&) {
            return Size{std::max(textW + 2 * kPadH, kMinW),
                        std::max(contentH + 2 * kPadV,
                                 kMinLines * lineHeight + 2 * kPadV)};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
    }

    void draw(Canvas& cv) override {
        const std::string text = value.value();
        detail::keepInText(text, caret, selAnchor);

        const int pl = mod.padLeft(), pt = mod.padTop();
        const int pr = mod.padRight(), pb = mod.padBottom();
        const int contentX = bounds.x + pl;
        const int contentY = bounds.y + pt;
        const int contentW = bounds.w - pl - pr;
        const int contentH = bounds.h - pt - pb;
        const int textX = contentX + kPadH;
        const int textY = contentY + kPadV;

        cv.fillRoundedRect(bounds, 4.f, bg);

        const int cl = caretLine();
        const int cy = cl * lineHeight;
        if (focused) {
            // Keep the caret visible vertically.
            const int viewH = contentH - 2 * kPadV;
            if (cy < scrollY || viewH < lineHeight) scrollY = cy;
            else if (cy + lineHeight > scrollY + viewH)
                scrollY = cy + lineHeight - viewH;
            const int maxScroll = std::max(
                0, static_cast<int>(lines.size()) * lineHeight - viewH);
            scrollY = std::clamp(scrollY, 0, maxScroll);
        } else {
            scrollY = 0;
        }

        cv.pushClip(Rect{contentX, contentY, contentW, contentH});
        const int first = scrollY / lineHeight;
        const int last = std::min(
            static_cast<int>(lines.size()) - 1,
            (scrollY + contentH) / lineHeight + 1);
        for (int i = first; i <= last; ++i) {
            const LineInfo& l = lines[static_cast<size_t>(i)];
            const int ly = textY + i * lineHeight - scrollY;
            if (focused && hasSelection()) {
                const int ss = std::max(selStart(), static_cast<int>(l.begin));
                const int se = std::min(selEnd(), static_cast<int>(l.end));
                if (ss < se) {
                    const int sx =
                        textX + cv.measureText(std::string_view(text.data() + l.begin, ss - l.begin), font).w;
                    const int ex =
                        textX + cv.measureText(std::string_view(text.data() + l.begin, se - l.begin), font).w;
                    cv.fillRect(Rect{sx, ly + 1, std::max(1, ex - sx),
                                     std::max(1, lineHeight - 2)},
                                caretColor.withAlpha(70));
                }
            }
            cv.drawText(std::string_view(text.data() + l.begin, l.end - l.begin),
                        font, textColor, textX, ly);
        }
        cv.popClip();

        if (focused) {
            const LineInfo& l = lines[static_cast<size_t>(cl)];
            const int cx =
                textX + cv.measureText(std::string_view(text.data() + l.begin, caret - l.begin), font).w;
            const int carety = textY + cy - scrollY;
            cv.pushClip(bounds);
            cv.fillRect(Rect{cx, carety + 1, 2, std::max(1, lineHeight - 2)},
                        caretColor);
            cv.popClip();
            cv.strokeRoundedRect(bounds, 4.f, 1.5f, caretColor);
        } else {
            cv.strokeRoundedRect(bounds, 4.f, 1.f, borderColor);
        }
    }
};

namespace detail {
// What a scrollbar takes from the content beside it: the bar, 4 wide and 2
// from the edge, and a gap.
inline constexpr int kScrollbarRoom = 12;

constexpr int besideScrollbar(int room) {
    return room >= Constraints::kUnbounded ? room : std::max(0, room - kScrollbarRoom);
}
} // namespace detail

// ---------------------------------------------------------------------------
// ScrollColumnNode — a vertically scrollable viewport over its children.
//
// Children are measured with unbounded height and placed at SCROLLED
// positions (their bounds are on-screen), so drawing and hit-testing need no
// transformation. The node clips its content to the viewport (via
// clipContent). When the content overflows, a scrollbar stands beside it. The
// viewport height comes from the constraints / Modifier (e.g. .height(200)
// or .fillMaxHeight()); without a bounded height there is nothing to scroll.
// Wheel input is routed by the Composer; the offset is per-node interaction
// state, preserved across recomposition.
// ---------------------------------------------------------------------------
struct ScrollColumnNode : Node {
    std::vector<Node*> flatChildren_;
    std::vector<Size> childSizes_;
    int contentH_ = 0;   // total content height (from the last measure)
    int barRoom_ = 0;    // beside the content, when it overflows
    int scrollY = 0;     // interaction state — preserved via node reuse
    Color trackColor;
    Color thumbColor;
    // Scrollbar drag state (interaction state — preserved via node reuse).
    bool barDragging_ = false;
    int barGrabY_ = 0;   // pointer offset from the thumb's top at press

    explicit ScrollColumnNode(Modifier m,
                              Color trackColor_ = currentTheme().border.withAlpha(90),
                              Color thumbColor_ = currentTheme().textSecondary.withAlpha(160))
        : Node(NodeKind::ScrollColumn, std::move(m)),
          trackColor(trackColor_), thumbColor(thumbColor_) {}

    bool isScrollContainer() const override { return true; }
    int scrolledLength() const override { return contentH_; }

    // DIPs, positive = up.
    bool onScroll(int dips) override {
        const int viewportH = bounds.h - mod.padTop() - mod.padBottom();
        const int maxScroll = std::max(0, contentH_ - viewportH);
        const int before = scrollY;
        scrollY = std::clamp(scrollY - dips, 0, maxScroll);
        return scrollY != before;
    }

    Rect scrollToShow(const Rect& r) override {
        const Rect view = innerBounds();
        const int before = scrollY;
        onScroll(-detail::scrollDistance(r.y, r.h, view.y, view.h));
        return {r.x, r.y - (scrollY - before), r.w, r.h};
    }

    bool clipContent(Canvas& cv) override {
        cv.pushClip(innerBounds());
        return true;
    }

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const ScrollColumnNode&>(src);
        trackColor = o.trackColor;
        thumbColor = o.thumbColor;
        // scrollY / barDragging_ are interaction state — preserved.
    }

    // ---- scrollbar interaction ----
    int barMaxScroll() const {
        const int viewportH = bounds.h - mod.padTop() - mod.padBottom();
        return std::max(0, contentH_ - viewportH);
    }
    int barThumbH(int trackH) const {
        if (trackH <= 0) return 0;
        const float ratio = std::min(
            1.f, static_cast<float>(trackH) /
                     static_cast<float>(std::max(1, contentH_)));
        return std::min(trackH, std::max(24, static_cast<int>(trackH * ratio)));
    }
    bool scrollbarHit(int x, int y) override {
        const int maxScroll = barMaxScroll();
        if (maxScroll <= 0) return false;
        const int barX = bounds.right() - mod.padRight() - 6;
        if (x < barX - 2 || x > barX + 6) return false;
        const int y0 = bounds.y + mod.padTop();
        const int trackH = bounds.h - mod.padTop() - mod.padBottom();
        if (y < y0 || y > y0 + trackH) return false;
        const int thumbH = barThumbH(trackH);
        const int thumbY = y0 + (trackH - thumbH) * scrollY / maxScroll;
        barGrabY_ = y - thumbY;   // keep the thumb under the pointer
        barDragging_ = true;
        return true;
    }
    bool scrollbarDrag(int x, int y) override {
        (void)x;
        if (!barDragging_) return false;
        const int maxScroll = barMaxScroll();
        const int y0 = bounds.y + mod.padTop();
        const int trackH = bounds.h - mod.padTop() - mod.padBottom();
        const int thumbH = barThumbH(trackH);
        const int thumbMax = std::max(y0, y0 + trackH - thumbH);
        const int thumbY = std::clamp(y - barGrabY_, y0, thumbMax);
        const int target =
            (thumbY - y0) * maxScroll / std::max(1, trackH - thumbH);
        if (target == scrollY) return false;
        scrollY = target;
        return true;
    }
    void scrollbarDragEnd() override { barDragging_ = false; }

    Size measure(const Constraints& c, Composer& comp) override {
        Size r = measureWithModifier(mod, c, [&](const Constraints& ic) {
            flatChildren_.clear();
            childSizes_.clear();
            if (contentGroup) {
                forEachNodeToLayOut(*contentGroup, comp, [&](Node& ch) {
                    flatChildren_.push_back(&ch);
                });
            }
            int maxW = 0;
            int sumH = 0;
            const auto overflows = [&] { return ic.hasBoundedHeight() && sumH > ic.maxH; };
            const auto measureChildren = [&](int room, bool stopAtOverflow) {
                childSizes_.clear();
                maxW = sumH = 0;
                for (Node* ch : flatChildren_) {
                    Constraints cc{0, room, 0, Constraints::kUnbounded};
                    Size s = ch->measure(cc, comp);
                    ch->measuredSize = s;
                    childSizes_.push_back(s);
                    maxW = std::max(maxW, s.w);
                    sumH += s.h;
                    if (stopAtOverflow && overflows()) return;
                }
            };
            measureChildren(ic.maxW, true);
            barRoom_ = overflows() ? detail::kScrollbarRoom : 0;
            if (barRoom_ > 0) measureChildren(detail::besideScrollbar(ic.maxW), false);
            contentH_ = sumH;
            return Size{maxW + barRoom_, overflows() ? ic.maxH : sumH};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
        const int pl = mod.padLeft(), pt = mod.padTop();
        const int pr = mod.padRight(), pb = mod.padBottom();
        const int viewportH = measuredSize.h - pt - pb;
        const int maxScroll = std::max(0, contentH_ - viewportH);
        scrollY = std::clamp(scrollY, 0, maxScroll);
        const int availW = measuredSize.w - pl - pr - barRoom_;
        int cy = y + pt - scrollY;
        for (size_t i = 0; i < flatChildren_.size(); ++i) {
            Node* ch = flatChildren_[i];
            const int childW =
                (i < childSizes_.size()) ? childSizes_[i].w : ch->measuredSize.w;
            const int childH =
                (i < childSizes_.size()) ? childSizes_[i].h : ch->measuredSize.h;
            const int childX =
                x + pl + crossAlignOffset(ch->mod, mod, availW, childW, detail::Axis::X);
            ch->place(childX, cy);
            cy += childH;
        }
    }

    // Scrollbar — called by the Composer after the (clipped) content, so it
    // draws on top; only when the content overflows the viewport.
    void draw(Canvas& cv) override {
        const int pt = mod.padTop(), pr = mod.padRight();
        const int viewportH = bounds.h - pt - mod.padBottom();
        const int maxScroll = std::max(0, contentH_ - viewportH);
        if (maxScroll <= 0) return;
        const int barH = barThumbH(viewportH);
        const int barY = bounds.y + pt + (viewportH - barH) * scrollY / maxScroll;
        const int barX = bounds.right() - pr - 6;
        cv.fillRoundedRect(Rect{barX, bounds.y + pt, 4, viewportH}, 2.f,
                           trackColor);
        cv.fillRoundedRect(Rect{barX, barY, 4, barH}, 2.f, thumbColor);
    }
};

// ---------------------------------------------------------------------------
// LazyColumnNode — a scrollable, LAZY list of fixed-height items.
//
// Only the visible window of items (plus a small buffer) is composed: the
// content group's materializer builds items [first, first+visible) from the
// shared Window + the observable scroll State, so the composed tree stays
// bounded regardless of itemCount. Scrolling writes the scroll State (the
// list window reads it, so only the window recomposes) and items carry
// stable keys ("lazy-N"), which the engine's keyed reconciliation uses to
// RECYCLE item nodes as the window shifts — items that stay visible keep
// their node and interaction state. The item factory must produce items
// that fit itemHeight. The factory EMITS each item (with its children)
// into the content scope — the DSL/classic builders wrap their
// Element-returning factory here; an item must never be reduced to a bare
// node, or its content is dropped.
// ---------------------------------------------------------------------------
struct LazyColumnNode : ListNode {
    static constexpr int kBuffer = 2;   // extra items composed beyond the viewport

    struct Window {
        int itemCount = 0;
        int itemHeight = 24;
        int lastViewportH = 0;   // viewport height from the last layout
        // Emits ONE item (index i) into the given scope.
        std::function<void(ComposeScope&, int)> factory;
    };

    std::shared_ptr<Window> window;   // shared with the materializer
    State<int> scroll;                // observable offset — drives recomposition
    Color trackColor;
    Color thumbColor;
    // Scrollbar drag state (interaction state — preserved via node reuse).
    bool barDragging_ = false;
    int barRoom_ = 0;    // beside the items, when they overflow
    int barGrabY_ = 0;   // pointer offset from the thumb's top at press
    std::vector<Node*> placed_;   // the items in the tree, from the last place()
    int firstPlaced_ = 0;

    LazyColumnNode(Modifier m, std::shared_ptr<Window> w, State<int> scroll_,
                   Color trackColor_ = currentTheme().border.withAlpha(90),
                   Color thumbColor_ = currentTheme().textSecondary.withAlpha(160))
        : ListNode(NodeKind::LazyColumn, std::move(m)),
          window(std::move(w)), scroll(std::move(scroll_)),
          trackColor(trackColor_), thumbColor(thumbColor_) {}

    bool isScrollContainer() const override { return true; }

    // DIPs, positive = up.
    bool onScroll(int dips) override {
        const int itemCount = window ? window->itemCount : 0;
        const int itemHeight = std::max(1, window ? window->itemHeight : 1);
        const int viewportH = bounds.h - mod.padTop() - mod.padBottom();
        const int maxScroll = std::max(0, itemCount * itemHeight - viewportH);
        const int before = scroll.value();
        scroll = std::clamp(scroll.value() - dips, 0, maxScroll);
        return scroll.value() != before;
    }

    // ---- items, for the arrow keys ----
    int itemHeight() const { return std::max(1, window ? window->itemHeight : 1); }
    int itemCount() const override { return window ? window->itemCount : 0; }
    int itemsPerPage() const override { return std::max(1, innerBounds().h / itemHeight()); }
    int firstVisibleItem() const override {
        return (scroll.value() + itemHeight() - 1) / itemHeight();
    }
    Node* itemNode(int item) const override {
        const int at = item - firstPlaced_;
        return at >= 0 && at < static_cast<int>(placed_.size())
                   ? placed_[static_cast<std::size_t>(at)]
                   : nullptr;
    }
    int itemOf(const Node& node) const override {
        const auto at = std::ranges::find(placed_, &node);
        return at == placed_.end() ? -1 : firstPlaced_ + static_cast<int>(at - placed_.begin());
    }
    void scrollToItem(int item) override {
        const Rect view = innerBounds();
        scrollToShow({view.x, view.y + item * itemHeight() - scroll.value(), view.w, itemHeight()});
    }
    Rect scrollToShow(const Rect& r) override {
        const Rect view = innerBounds();
        const int before = scroll.value();
        onScroll(-detail::scrollDistance(r.y, r.h, view.y, view.h));
        return {r.x, r.y - (scroll.value() - before), r.w, r.h};
    }

    bool clipContent(Canvas& cv) override {
        cv.pushClip(innerBounds());
        return true;
    }

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const LazyColumnNode&>(src);
        window = o.window;
        scroll = o.scroll;
        trackColor = o.trackColor;
        thumbColor = o.thumbColor;
        // barDragging_ is interaction state — preserved.
    }

    // ---- scrollbar interaction ----
    int barMaxScroll() const {
        const int viewportH = bounds.h - mod.padTop() - mod.padBottom();
        const int contentH =
            (window ? window->itemCount : 0) *
            std::max(1, window ? window->itemHeight : 1);
        return std::max(0, contentH - viewportH);
    }
    int barThumbH(int trackH) const {
        if (trackH <= 0) return 0;
        const int contentH =
            (window ? window->itemCount : 0) *
            std::max(1, window ? window->itemHeight : 1);
        const float ratio = std::min(
            1.f, static_cast<float>(trackH) / static_cast<float>(std::max(1, contentH)));
        return std::min(trackH, std::max(24, static_cast<int>(trackH * ratio)));
    }
    bool scrollbarHit(int x, int y) override {
        const int maxScroll = barMaxScroll();
        if (maxScroll <= 0) return false;
        const int barX = bounds.right() - mod.padRight() - 6;
        if (x < barX - 2 || x > barX + 6) return false;
        const int y0 = bounds.y + mod.padTop();
        const int trackH = bounds.h - mod.padTop() - mod.padBottom();
        if (y < y0 || y > y0 + trackH) return false;
        const int thumbH = barThumbH(trackH);
        const int thumbY = y0 + (trackH - thumbH) * scroll.value() / maxScroll;
        barGrabY_ = y - thumbY;   // keep the thumb under the pointer
        barDragging_ = true;
        return true;
    }
    bool scrollbarDrag(int x, int y) override {
        (void)x;
        if (!barDragging_) return false;
        const int maxScroll = barMaxScroll();
        const int y0 = bounds.y + mod.padTop();
        const int trackH = bounds.h - mod.padTop() - mod.padBottom();
        const int thumbH = barThumbH(trackH);
        const int thumbMax = std::max(y0, y0 + trackH - thumbH);
        const int thumbY = std::clamp(y - barGrabY_, y0, thumbMax);
        const int target =
            (thumbY - y0) * maxScroll / std::max(1, trackH - thumbH);
        if (target == scroll.value()) return false;
        scroll = target;   // observable write → the list window recomposes
        return true;
    }
    void scrollbarDragEnd() override { barDragging_ = false; }

    // Emits the visible window of items (plus a small buffer) into the given
    // scope: reads the scroll State (subscribing the caller's group) and
    // calls the factory for each index in [first, first+visible). Used by
    // the DSL materializer and the classic API.
    static void windowItems(ComposeScope& is, const std::shared_ptr<Window>& w,
                            const State<int>& scroll) {
        if (!w) return;
        const int itemCount = w->itemCount;
        const int itemHeight = std::max(1, w->itemHeight);
        const int s = scroll.value();   // observable read -> the window recomposes
        const int viewportH = w->lastViewportH > 0
                                  ? w->lastViewportH
                                  : std::max(128, itemHeight * 8);
        const int first =
            std::clamp(s / itemHeight, 0, std::max(0, itemCount - 1));
        const int visible = std::min(
            std::max(0, itemCount - first), viewportH / itemHeight + 1 + kBuffer);
        for (int i = first; i < first + visible && i < itemCount; ++i) {
            if (w->factory) w->factory(is, i);
        }
    }

    Size measure(const Constraints& c, Composer& comp) override {
        const int pt = mod.padTop(), pb = mod.padBottom();
        const int contentH =
            window ? window->itemCount * window->itemHeight : 0;
        // The viewport height: the modifier's height wins, then a bounded
        // constraint (parents often give unbounded height), else the content
        // height (nothing to scroll).
        int viewportH = contentH;
        if (mod.size_ && mod.size_->h >= 0) {
            viewportH = c.clampH(mod.size_->h) - pt - pb;
        } else if (c.hasBoundedHeight()) {
            viewportH = std::min(contentH, c.maxH - pt - pb);
        }
        viewportH = std::max(0, viewportH);
        if (window) window->lastViewportH = viewportH;
        // Measure the composed (visible) items with a fixed height so their
        // bounds match their item slots.
        const int room = contentRoomW(mod, c);
        const int width = room >= Constraints::kUnbounded ? 0 : room;
        barRoom_ = contentH > viewportH ? detail::kScrollbarRoom : 0;
        if (contentGroup) {
            forEachNodeInGroup(*contentGroup, [&](Node& ch) {
                ch.measure(Constraints{0, std::max(0, width - barRoom_), 0,
                                       window ? window->itemHeight : 0},
                           comp);
            });
        }
        Size r = measureWithModifier(mod, c, [&](const Constraints&) {
            return Size{width, viewportH};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
        const int pl = mod.padLeft(), pt = mod.padTop();
        const int pr = mod.padRight(), pb = mod.padBottom();
        const int itemHeight = std::max(1, window ? window->itemHeight : 1);
        const int viewportH = measuredSize.h - pt - pb;
        const int maxScroll =
            std::max(0, (window ? window->itemCount : 0) * itemHeight - viewportH);
        // Clamp the scroll State (a write notifies the window's readers).
        const int s = std::clamp(scroll.value(), 0, maxScroll);
        if (s != scroll.value()) scroll = s;
        const int first = std::min(
            std::max(0, s / itemHeight),
            std::max(0, (window ? window->itemCount : 1) - 1));
        // If the composed window doesn't match the real viewport (the first
        // pass guessed the viewport height), nudge the scroll state — the
        // write notifies the list window's readers, so it recomposes with
        // the correct window.
        if (contentGroup) {
            const int childCount = static_cast<int>(contentGroup->children.size());
            const int idealVisible = std::min(
                std::max(0, (window ? window->itemCount : 0) - first),
                viewportH / itemHeight + 1 + kBuffer);
            if (childCount != idealVisible) scroll = s;
        }
        const int availW = measuredSize.w - pl - pr - barRoom_;
        int k = 0;
        placed_.clear();
        firstPlaced_ = first;
        if (contentGroup) {
            forEachNodeInGroup(*contentGroup, [&](Node& ch) {
                const int itemX =
                    x + pl +
                    crossAlignOffset(ch.mod, mod, availW, ch.measuredSize.w, detail::Axis::X);
                ch.place(itemX, y + pt + (first + k) * itemHeight - s);
                placed_.push_back(&ch);
                ++k;
            });
        }
    }

    // Scrollbar — drawn by the Composer after the (clipped) content.
    void draw(Canvas& cv) override {
        const int pt = mod.padTop(), pr = mod.padRight();
        const int viewportH = bounds.h - pt - mod.padBottom();
        const int maxScroll = std::max(0, barMaxScroll());
        if (maxScroll <= 0) return;
        const int barH = barThumbH(viewportH);
        const int barY = bounds.y + pt + (viewportH - barH) * scroll.value() / maxScroll;
        const int barX = bounds.right() - pr - 6;
        cv.fillRoundedRect(Rect{barX, bounds.y + pt, 4, viewportH}, 2.f,
                           trackColor);
        cv.fillRoundedRect(Rect{barX, barY, 4, barH}, 2.f, thumbColor);
    }
};

// The range of a Slider, and the distance between the values it stops at, from
// min on (0: any value). The far end is a stop too, also when the last step to
// it is shorter.
struct SliderOptions {
    double min = 0.0;
    double max = 1.0;
    double step = 0.0;
    bool enabled = true; // false: dimmed, and takes no input
};

namespace detail {

// The stops of a slider, as distances from its min.
struct SliderStops {
    static constexpr double kKeySteps = 20.0; // key presses from end to end without a step

    double span = 0.0;
    double step = 0.0;

    double nearest(double distance) const {
        const double inside = std::clamp(distance, 0.0, span);
        if (step <= 0.0) return inside;
        const double stop = std::round(inside / step) * step;
        return stop > span || span - inside < std::abs(inside - stop) ? span : stop;
    }
    double after(double distance) const {
        if (step <= 0.0) return nearest(distance + span / kKeySteps);
        return std::min(span, (std::floor(distance / step + kSame) + 1.0) * step);
    }
    double before(double distance) const {
        if (step <= 0.0) return nearest(distance - span / kKeySteps);
        return std::max(0.0, (std::ceil(distance / step - kSame) - 1.0) * step);
    }

private:
    // Part of a step. A float at a stop is a little off it, and still counts as at that stop.
    static constexpr double kSame = 0.01;
};

} // namespace detail

// ---------------------------------------------------------------------------
// SliderNode — a horizontal value slider.
//
// A click or a drag on the track moves the value, arrows go to the next stop,
// Home and End to the ends. The owning section is subscribed at build, so
// changes recompose exactly that section. Focusable for Tab traversal; a focus
// ring is drawn around the thumb.
// ---------------------------------------------------------------------------
struct SliderNode : Node {
    static constexpr int kTrackH = 4;    // track thickness
    static constexpr int kThumbD = 14;   // thumb diameter
    static constexpr int kRing = 3;      // from the thumb to the focus ring
    static constexpr int kMinW = 120;    // default minimum width

    std::function<double()> current;
    std::function<void(double)> onChange;
    SliderOptions options;
    Color trackColor;
    Color fillColor;
    Color thumbColor;
    Color focusColor;

    SliderNode(Modifier m,
               std::function<double()> current_,
               std::function<void(double)> onChange_,
               SliderOptions options_ = {},
               Color trackColor_ = currentTheme().trackOff,
               Color fillColor_ = currentTheme().primary,
               Color thumbColor_ = currentTheme().primary,
               Color focusColor_ = currentTheme().primary)
        : Node(NodeKind::Slider, std::move(m)),
          current(std::move(current_)), onChange(std::move(onChange_)), options(options_),
          trackColor(trackColor_), fillColor(fillColor_),
          thumbColor(thumbColor_), focusColor(focusColor_) {
        // Subscribe the owning group to the value (see TextFieldNode).
        (void)current();
    }

    bool isEnabled() const override { return options.enabled; }
    bool isFocusable() const override { return options.enabled; }

    // The thumb's travel range (left..right edge of the track, so the thumb
    // stays fully inside).
    int trackLo() const {
        return bounds.x + mod.padLeft() + kThumbD / 2;
    }
    int trackHi() const {
        return bounds.right() - mod.padRight() - kThumbD / 2;
    }

    double valueFromX(int x) const {
        const int lo = trackLo();
        const int hi = std::max(lo + 1, trackHi());
        const detail::SliderStops all = stops();
        return valueAt(all.nearest(all.span * (x - lo) / (hi - lo)));
    }

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const SliderNode&>(src);
        current = o.current;
        onChange = o.onChange;
        options = o.options;
        trackColor = o.trackColor;
        fillColor = o.fillColor;
        thumbColor = o.thumbColor;
        focusColor = o.focusColor;
    }

    Size measure(const Constraints& c, Composer& comp) override {
        (void)comp;
        Size r = measureWithModifier(mod, c, [&](const Constraints&) {
            return Size{kMinW, kThumbD};
        });
        measuredSize = r;
        return r;
    }

    // The thumb keeps its size in an element that is smaller.
    int drawsOutside() const override {
        return kRing + 1 + std::max({0, kThumbD - bounds.w, kThumbD - bounds.h});
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
    }

    void onFocus(Composer& comp, int x, int y) override {
        (void)comp;
        // Only jump the value when focus came from a real click ON the
        // slider; Tab focus passes a far-away sentinel point.
        if (y < bounds.y || y > bounds.bottom()) return;
        change(valueFromX(x));   // click jumps the value
    }

    void onDrag(Composer& comp, int x, int) override {
        (void)comp;
        change(valueFromX(x));   // drag scrubs the value
    }

    bool handleKeyDown(const KeyEvent& e, Composer&) override {
        switch (e.key) {
            case Key::Left:
            case Key::Down:
                change(valueAt(stops().before(distance())));
                return true;
            case Key::Right:
            case Key::Up:
                change(valueAt(stops().after(distance())));
                return true;
            case Key::Home:
                change(options.min);
                return true;
            case Key::End:
                change(options.max);
                return true;
            default:
                return false;
        }
    }

    void draw(Canvas& cv) override {
        const int pl = mod.padLeft(), pr = mod.padRight();
        const int trackW = std::max(0, bounds.w - pl - pr);
        const int trackY = bounds.y + (bounds.h - kTrackH) / 2;
        const double span = stops().span;
        const float t = span <= 0.0 ? 0.f : static_cast<float>(distance() / span);
        // Travel is non-negative by construction, so the thumb always lands
        // inside [trackLo, trackHi] — no std::clamp over runtime bounds.
        const int travel = std::max(0, trackW - kThumbD);
        const int thumbX = bounds.x + pl + kThumbD / 2 +
                           static_cast<int>(t * static_cast<float>(travel));
        const int trackLeft = bounds.x + pl;

        // A dimmed thumb lets through what is under it, so the track ends beside it.
        const int underThumb = options.enabled ? 0 : kThumbD / 2;
        const int restLeft = options.enabled ? trackLeft : thumbX + underThumb;
        if (trackLeft + trackW > restLeft) {
            cv.fillRoundedRect(Rect{restLeft, trackY, trackLeft + trackW - restLeft, kTrackH},
                               static_cast<float>(kTrackH) / 2.f, dim(trackColor));
        }
        if (thumbX - underThumb > trackLeft) {
            cv.fillRoundedRect(Rect{trackLeft, trackY, thumbX - underThumb - trackLeft, kTrackH},
                               static_cast<float>(kTrackH) / 2.f, dim(fillColor));
        }
        const int thumbY = bounds.y + (bounds.h - kThumbD) / 2;
        const Color thumb =
            pressed && options.enabled ? darken(thumbColor, 0.15f)
                    : hovered && options.enabled ? lighten(thumbColor, 0.08f) : thumbColor;
        cv.fillRoundedRect(Rect{thumbX - kThumbD / 2, thumbY, kThumbD, kThumbD},
                           static_cast<float>(kThumbD) / 2.f, dim(thumb));
        if (focusVisible && options.enabled) {
            cv.strokeRoundedRect(
                Rect{thumbX - kThumbD / 2, thumbY, kThumbD, kThumbD}.outset(kRing),
                static_cast<float>(kThumbD) / 2.f + kRing, 2.f, focusColor);
        }
    }

private:
    Color dim(Color color) const {
        return options.enabled ? color
                               : color.withAlpha(static_cast<uint8_t>(color.a * 45 / 100));
    }
    detail::SliderStops stops() const {
        return {std::abs(options.max - options.min), options.step};
    }
    double distance() const {
        const double fromMin = options.max < options.min ? options.min - current()
                                                         : current() - options.min;
        return std::clamp(fromMin, 0.0, stops().span);
    }
    double valueAt(double fromMin) const {
        return options.max < options.min ? options.min - fromMin : options.min + fromMin;
    }
    void change(double value) {
        if (options.enabled && onChange && value != current()) onChange(value);
    }
};

// ---------------------------------------------------------------------------
// ScrollRowNode — a horizontally scrollable viewport over its children.
//
// The horizontal mirror of ScrollColumnNode: children are measured with
// unbounded width, placed at scrolled (on-screen) positions, clipped to the
// viewport, and scrolled with the horizontal wheel (WM_MOUSEHWHEEL) or
// Shift+wheel. The viewport width comes from the constraints / Modifier
// (e.g. .width(200) or .fillMaxWidth()); without a bounded width there is
// nothing to scroll.
// ---------------------------------------------------------------------------
struct ScrollRowNode : Node {
    std::vector<Node*> flatChildren_;
    std::vector<Size> childSizes_;
    int contentW_ = 0;   // total content width (from the last measure)
    int barRoom_ = 0;    // below the content, when it overflows
    int scrollX = 0;     // interaction state — preserved via node reuse
    Color trackColor;
    Color thumbColor;
    // Scrollbar drag state (interaction state — preserved via node reuse).
    bool barDragging_ = false;
    int barGrabX_ = 0;   // pointer offset from the thumb's left at press

    explicit ScrollRowNode(Modifier m,
                           Color trackColor_ = currentTheme().border.withAlpha(90),
                           Color thumbColor_ = currentTheme().textSecondary.withAlpha(160))
        : Node(NodeKind::ScrollRow, std::move(m)),
          trackColor(trackColor_), thumbColor(thumbColor_) {}

    bool isScrollContainer() const override { return true; }
    int scrolledLength() const override { return contentW_; }

    // A plain (vertical) wheel over a horizontal strip scrolls it
    // horizontally too — matches Compose, where the wheel scrolls the hovered
    // scrollable in whatever direction it has. Keeps the strip usable with a
    // regular mouse wheel (no tilt wheel, no Shift required).
    bool onScroll(int dips) override { return onHScroll(dips); }

    // DIPs, positive = left.
    bool onHScroll(int dips) override {
        const int viewportW = bounds.w - mod.padLeft() - mod.padRight();
        const int maxScroll = std::max(0, contentW_ - viewportW);
        const int before = scrollX;
        scrollX = std::clamp(scrollX - dips, 0, maxScroll);
        return scrollX != before;
    }

    Rect scrollToShow(const Rect& r) override {
        const Rect view = innerBounds();
        const int before = scrollX;
        onHScroll(-detail::scrollDistance(r.x, r.w, view.x, view.w));
        return {r.x - (scrollX - before), r.y, r.w, r.h};
    }

    bool clipContent(Canvas& cv) override {
        cv.pushClip(innerBounds());
        return true;
    }

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const ScrollRowNode&>(src);
        trackColor = o.trackColor;
        thumbColor = o.thumbColor;
        // scrollX / barDragging_ are interaction state — preserved.
    }

    // ---- scrollbar interaction ----
    int barMaxScroll() const {
        const int viewportW = bounds.w - mod.padLeft() - mod.padRight();
        return std::max(0, contentW_ - viewportW);
    }
    int barThumbW(int trackW) const {
        if (trackW <= 0) return 0;
        const float ratio = std::min(
            1.f, static_cast<float>(trackW) /
                     static_cast<float>(std::max(1, contentW_)));
        return std::min(trackW, std::max(24, static_cast<int>(trackW * ratio)));
    }
    bool scrollbarHit(int x, int y) override {
        const int maxScroll = barMaxScroll();
        if (maxScroll <= 0) return false;
        const int barY = bounds.bottom() - mod.padBottom() - 6;
        if (y < barY - 2 || y > barY + 6) return false;
        const int x0 = bounds.x + mod.padLeft();
        const int trackW = bounds.w - mod.padLeft() - mod.padRight();
        if (x < x0 || x > x0 + trackW) return false;
        const int thumbW = barThumbW(trackW);
        const int thumbX = x0 + (trackW - thumbW) * scrollX / maxScroll;
        barGrabX_ = x - thumbX;   // keep the thumb under the pointer
        barDragging_ = true;
        return true;
    }
    bool scrollbarDrag(int x, int y) override {
        (void)y;
        if (!barDragging_) return false;
        const int maxScroll = barMaxScroll();
        const int x0 = bounds.x + mod.padLeft();
        const int trackW = bounds.w - mod.padLeft() - mod.padRight();
        const int thumbW = barThumbW(trackW);
        const int thumbMax = std::max(x0, x0 + trackW - thumbW);
        const int thumbX = std::clamp(x - barGrabX_, x0, thumbMax);
        const int target =
            (thumbX - x0) * maxScroll / std::max(1, trackW - thumbW);
        if (target == scrollX) return false;
        scrollX = target;
        return true;
    }
    void scrollbarDragEnd() override { barDragging_ = false; }

    Size measure(const Constraints& c, Composer& comp) override {
        Size r = measureWithModifier(mod, c, [&](const Constraints& ic) {
            flatChildren_.clear();
            childSizes_.clear();
            if (contentGroup) {
                forEachNodeToLayOut(*contentGroup, comp, [&](Node& ch) {
                    flatChildren_.push_back(&ch);
                });
            }
            int sumW = 0;
            int maxH = 0;
            const auto overflows = [&] { return ic.hasBoundedWidth() && sumW > ic.maxW; };
            const auto measureChildren = [&](int room, bool stopAtOverflow) {
                childSizes_.clear();
                sumW = maxH = 0;
                for (Node* ch : flatChildren_) {
                    Constraints cc{0, Constraints::kUnbounded, 0, room};
                    Size s = ch->measure(cc, comp);
                    ch->measuredSize = s;
                    childSizes_.push_back(s);
                    sumW += s.w;
                    maxH = std::max(maxH, s.h);
                    if (stopAtOverflow && overflows()) return;
                }
            };
            measureChildren(ic.maxH, true);
            barRoom_ = overflows() ? detail::kScrollbarRoom : 0;
            if (barRoom_ > 0) measureChildren(detail::besideScrollbar(ic.maxH), false);
            contentW_ = sumW;
            return Size{overflows() ? ic.maxW : sumW, maxH + barRoom_};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
        const int pl = mod.padLeft(), pt = mod.padTop();
        const int pr = mod.padRight(), pb = mod.padBottom();
        const int viewportW = measuredSize.w - pl - pr;
        const int maxScroll = std::max(0, contentW_ - viewportW);
        scrollX = std::clamp(scrollX, 0, maxScroll);
        const int availH = measuredSize.h - pt - pb - barRoom_;
        int cx = x + pl - scrollX;
        for (size_t i = 0; i < flatChildren_.size(); ++i) {
            Node* ch = flatChildren_[i];
            const int childW =
                (i < childSizes_.size()) ? childSizes_[i].w : ch->measuredSize.w;
            const int childH =
                (i < childSizes_.size()) ? childSizes_[i].h : ch->measuredSize.h;
            const int childY =
                y + pt + crossAlignOffset(ch->mod, mod, availH, childH, detail::Axis::Y);
            ch->place(cx, childY);
            cx += childW;
        }
    }

    // Horizontal scrollbar — drawn by the Composer after the (clipped)
    // content; only when the content overflows the viewport.
    void draw(Canvas& cv) override {
        const int pl = mod.padLeft(), pb = mod.padBottom();
        const int viewportW = bounds.w - pl - mod.padRight();
        const int maxScroll = std::max(0, barMaxScroll());
        if (maxScroll <= 0) return;
        const int barW = barThumbW(viewportW);
        const int barX = bounds.x + pl + (viewportW - barW) * scrollX / maxScroll;
        const int barY = bounds.bottom() - pb - 6;
        cv.fillRoundedRect(Rect{bounds.x + pl, barY, viewportW, 4}, 2.f,
                           trackColor);
        cv.fillRoundedRect(Rect{barX, barY, barW, 4}, 2.f, thumbColor);
    }
};

// ---------------------------------------------------------------------------
// LEGACY front-end (ComposeScope& + content lambdas)
//
// These builders are the original "classic" API: every call takes a
// ComposeScope& and wraps content in a lambda. New code should use the
// expression-tree DSL from <miune/core/element.hpp>: plain functions returning
// Element, no ComposeScope parameter, no content lambdas. The classic surface
// is kept compiling and tested (tests/core_tests.cpp) but is not the
// recommended path for new code.
// ---------------------------------------------------------------------------

namespace detail {
template <typename F>
inline constexpr bool isContentCallable =
    std::is_invocable_v<F&, ComposeScope&> || std::is_invocable_v<F&>;
} // namespace detail

template <typename F, std::enable_if_t<detail::isContentCallable<F>, int> = 0>
inline void Column(ComposeScope& s, const Modifier& m, F&& content) {
    auto& n = s.emit<ColumnNode>(m);
    s.scopedContent(n, std::forward<F>(content));
}
template <typename F, std::enable_if_t<detail::isContentCallable<F>, int> = 0>
inline void Column(ComposeScope& s, F&& content) {
    Column(s, Modifier{}, std::forward<F>(content));
}
inline void Column(ComposeScope& s, const Modifier& m) {
    s.emit<ColumnNode>(m);
}

template <typename F, std::enable_if_t<detail::isContentCallable<F>, int> = 0>
inline void Row(ComposeScope& s, const Modifier& m, F&& content) {
    auto& n = s.emit<RowNode>(m);
    s.scopedContent(n, std::forward<F>(content));
}
template <typename F, std::enable_if_t<detail::isContentCallable<F>, int> = 0>
inline void Row(ComposeScope& s, F&& content) {
    Row(s, Modifier{}, std::forward<F>(content));
}
inline void Row(ComposeScope& s, const Modifier& m) {
    s.emit<RowNode>(m);
}

template <typename F, std::enable_if_t<detail::isContentCallable<F>, int> = 0>
inline void Box(ComposeScope& s, const Modifier& m, F&& content) {
    auto& n = s.emit<BoxNode>(m);
    s.scopedContent(n, std::forward<F>(content));
}
template <typename F, std::enable_if_t<detail::isContentCallable<F>, int> = 0>
inline void Box(ComposeScope& s, F&& content) {
    Box(s, Modifier{}, std::forward<F>(content));
}
inline void Box(ComposeScope& s, const Modifier& m) {
    s.emit<BoxNode>(m);
}

template <typename F, std::enable_if_t<detail::isContentCallable<F>, int> = 0>
inline void ScrollColumn(ComposeScope& s, const Modifier& m, F&& content) {
    auto& n = s.emit<ScrollColumnNode>(m);
    s.scopedContent(n, std::forward<F>(content));
}
template <typename F, std::enable_if_t<detail::isContentCallable<F>, int> = 0>
inline void ScrollColumn(ComposeScope& s, F&& content) {
    ScrollColumn(s, Modifier{}, std::forward<F>(content));
}
inline void ScrollColumn(ComposeScope& s, const Modifier& m) {
    s.emit<ScrollColumnNode>(m);
}

template <typename F, std::enable_if_t<detail::isContentCallable<F>, int> = 0>
inline void ScrollRow(ComposeScope& s, const Modifier& m, F&& content) {
    auto& n = s.emit<ScrollRowNode>(m);
    s.scopedContent(n, std::forward<F>(content));
}
template <typename F, std::enable_if_t<detail::isContentCallable<F>, int> = 0>
inline void ScrollRow(ComposeScope& s, F&& content) {
    ScrollRow(s, Modifier{}, std::forward<F>(content));
}
inline void ScrollRow(ComposeScope& s, const Modifier& m) {
    s.emit<ScrollRowNode>(m);
}

inline void Text(ComposeScope& s, std::string_view text, Font font = {},
                 Color color = Colors::text, const Modifier& m = {}) {
    s.emit<TextNode>(m, std::string(text), std::move(font), color);
}

inline void Button(ComposeScope& s, std::string_view label, const Modifier& m = {},
                   Color bg = Colors::primary, Color fg = Colors::white, Font font = {}) {
    s.emit<ButtonNode>(m, std::string(label), bg, fg, std::move(font));
}

inline void Spacer(ComposeScope& s, const Modifier& m = {}) {
    s.emit<SpacerNode>(m);
}

inline void DrawArea(ComposeScope& s, const Modifier& m,
                     std::function<void(DrawScope&)> onDraw) {
    s.emit<DrawAreaNode>(m, std::move(onDraw));
}

inline void Image(ComposeScope& s, Bitmap bitmap, const Modifier& m = {},
                  ContentScale scale = ContentScale::Fit) {
    s.emit<ImageNode>(m, std::move(bitmap), scale);
}

inline void Switch(ComposeScope& s, bool on, const Modifier& m = {}) {
    s.emit<SwitchNode>(m, on);
}

inline void TextField(ComposeScope& s, State<std::string> value,
                      const Modifier& m = {}) {
    s.emit<TextFieldNode>(m, std::move(value));
}

inline void TextArea(ComposeScope& s, State<std::string> value,
                     const Modifier& m = {}) {
    s.emit<TextAreaNode>(m, std::move(value));
}

inline void Slider(ComposeScope& s, State<float> value, const Modifier& m = {},
                   SliderOptions options = {}) {
    s.emit<SliderNode>(m,
                       [value]() -> double { return value.value(); },
                       [value](double v) { value.set(static_cast<float>(v)); },
                       options);
}

} // namespace v1
} // namespace miune