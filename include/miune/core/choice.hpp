// Miune — widgets to pick one of several options: Dropdown, SegmentedButtons,
// RadioGroup, and TabRow to switch between views.
#pragma once

#include <algorithm>
#include <concepts>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <type_traits>
#include <string>
#include <utility>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/state.hpp"
#include "miune/core/theme.hpp"

namespace miune { inline namespace v1 {

// ---------------------------------------------------------------------------
// ChoiceSelection — where the index of the selected option is kept: in a
// State<int>, which a choice writes, or with the app, which passes the index
// and is told about a choice.
// ---------------------------------------------------------------------------
struct ChoiceSelection {
    std::optional<State<int>> state;
    int index = -1;                      // without a state
    std::function<void(int)> onSelect;   // without a state
    std::function<int()> current_;

    ChoiceSelection(State<int> s) : state(std::move(s)) {}
    ChoiceSelection(int i, std::function<void(int)> fn) : index(i), onSelect(std::move(fn)) {}
    // Reads the index when asked, such as from a State of another type.
    ChoiceSelection(std::function<int()> current, std::function<void(int)> fn)
        : onSelect(std::move(fn)), current_(std::move(current)) {}

    int get() const { return state ? state->get() : current_ ? current_() : index; }
    void set(int i) const {
        if (state) *state = i;
        else if (onSelect) onSelect(i);
    }
};

// ---------------------------------------------------------------------------
// ChoiceNode — what the three have in common: options, one of which may be
// selected (see ChoiceSelection; any number that is not an index: none). The
// section that built the node is subscribed to a State that holds it. One Tab
// stop; the arrows, Home and End select.
// ---------------------------------------------------------------------------
struct ChoiceNode : Node {
    ChoiceSelection value;
    std::vector<std::string> options;
    Theme theme;
    int widest_ = 0;   // text sizes, from measure()
    int textH_ = 0;
    // Interaction state — preserved via node reuse.
    int pressX_ = -1, pressY_ = -1;
    int hoverX_ = -1, hoverY_ = -1;

    ChoiceNode(NodeKind k, Modifier m, ChoiceSelection v, std::vector<std::string> options_,
               Theme t)
        : Node(k, std::move(m)), value(std::move(v)), options(std::move(options_)),
          theme(std::move(t)) {
        (void)value.get();   // subscribe the owning group (see TextFieldNode)
    }

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const ChoiceNode&>(src);
        value = o.value;
        options = o.options;
        theme = o.theme;
    }

    bool isFocusable() const override { return true; }

    int count() const { return static_cast<int>(options.size()); }
    int selected() const {
        const int i = value.get();
        return i >= 0 && i < count() ? i : -1;
    }
    void choose(int i) {
        if (i >= 0 && i < count() && i != value.get()) value.set(i);
    }

    // The option at a point, or -1.
    virtual int optionAt(int x, int y) const = 0;

    Size measure(const Constraints& c, Composer& comp) override {
        textH_ = comp.measureText("Ag", font()).h;
        widest_ = 0;
        for (const std::string& s : options)
            widest_ = std::max(widest_, comp.measureText(s, font()).w);
        measuredSize = measureWithModifier(mod, c, [&](const Constraints&) {
            return contentSize();
        });
        return measuredSize;
    }
    virtual Size contentSize() const = 0;

    void place(int x, int y) override { bounds = {x, y, measuredSize.w, measuredSize.h}; }

    void onFocus(Composer&, int x, int y) override {
        pressX_ = x;
        pressY_ = y;
    }
    bool onHover(Composer&, int x, int y) override {
        const int before = optionAt(hoverX_, hoverY_);
        hoverX_ = x;
        hoverY_ = y;
        return optionAt(x, y) != before;
    }
    void onClick(Composer&, int x, int y) override {
        const int i = optionAt(x, y);
        if (i == optionAt(pressX_, pressY_)) choose(i);
    }
    bool handleKeyDown(const KeyEvent& e, Composer&) override {
        const int to = moved(selected(), e.key);
        choose(to);
        return to >= 0;
    }

protected:
    const Font& font() const { return theme.body; }

    // Where a key leads from option i; -1 when it is not one that moves.
    int moved(int i, Key k) const {
        const int last = count() - 1;
        switch (k) {
            case Key::Left:
            case Key::Up:    return std::min(std::max(i - 1, 0), last);
            case Key::Right:
            case Key::Down:  return std::min(i + 1, last);
            case Key::Home:  return std::min(0, last);
            case Key::End:   return last;
            default:         return -1;
        }
    }

    // A veil over what the pointer is on.
    Color hoverColor() const { return theme.text.withAlpha(pressed ? 36 : 18); }

    // In the middle of the height of r, cut off at its right edge.
    void drawLabel(Canvas& cv, const std::string& text, Color c, const Rect& r,
                   bool centered = false) const {
        const Size t = cv.measureText(text, font());
        const bool cut = t.w > r.w;
        if (cut) cv.pushClip(r);
        cv.drawText(text, font(), c, centered && !cut ? r.x + (r.w - t.w) / 2 : r.x,
                    r.y + (r.h - t.h) / 2);
        if (cut) cv.popClip();
    }
};

// ---------------------------------------------------------------------------
// SegmentedButtonsNode — the options side by side, equally wide.
// ---------------------------------------------------------------------------
struct SegmentedButtonsNode : ChoiceNode {
    SegmentedButtonsNode(Modifier m, ChoiceSelection v, std::vector<std::string> options_,
                         Theme t = currentTheme())
        : ChoiceNode(NodeKind::SegmentedButtons, std::move(m), std::move(v),
                     std::move(options_), std::move(t)) {}

    Size contentSize() const override { return {count() * (widest_ + 24), textH_ + 12}; }

    Rect segment(int i) const {
        const Rect b = innerBounds();
        const int x0 = b.x + b.w * i / count(), x1 = b.x + b.w * (i + 1) / count();
        return {x0, b.y, x1 - x0, b.h};
    }
    int optionAt(int x, int y) const override {
        for (int i = 0; i < count(); ++i)
            if (segment(i).contains(x, y)) return i;
        return -1;
    }

    void draw(Canvas& cv) override {
        const Rect b = innerBounds();
        if (b.w <= 0 || b.h <= 0) return;
        cv.fillRoundedRect(b, 6.f, theme.surface);
        const int sel = selected();
        const int hover = hovered ? optionAt(hoverX_, hoverY_) : -1;
        for (int i = 0; i < count(); ++i) {
            const Rect s = segment(i);
            const Rect inside{s.x + 3, s.y + 3, s.w - 6, s.h - 6};
            if (i == sel) cv.fillRoundedRect(inside, 4.f, theme.primary);
            else if (i == hover) cv.fillRoundedRect(inside, 4.f, hoverColor());
            if (i > 0 && i != sel && i - 1 != sel)
                cv.fillRect(Rect{s.x, s.y + 7, 1, std::max(0, s.h - 14)}, theme.border);
            drawLabel(cv, options[static_cast<size_t>(i)],
                      i == sel ? theme.onPrimary : theme.text, inside, true);
        }
        cv.strokeRoundedRect(b, 6.f, focused ? 2.f : 1.f,
                             focused ? theme.primary : theme.border);
    }
};

// ---------------------------------------------------------------------------
// RadioGroupNode — the options below each other, each with a round mark.
// ---------------------------------------------------------------------------
struct RadioGroupNode : ChoiceNode {
    static constexpr int kMark = 16;
    static constexpr int kRing = 3;   // between the mark and the focus ring's edge

    RadioGroupNode(Modifier m, ChoiceSelection v, std::vector<std::string> options_,
                   Theme t = currentTheme())
        : ChoiceNode(NodeKind::RadioGroup, std::move(m), std::move(v), std::move(options_),
                     std::move(t)) {}

    int rowHeight() const { return std::max(textH_, kMark) + 10; }
    Size contentSize() const override {
        return {kRing + kMark + 8 + widest_, count() * rowHeight()};
    }

    Rect row(int i) const {
        const Rect b = innerBounds();
        return {b.x, b.y + i * rowHeight(), b.w, rowHeight()};
    }
    int optionAt(int x, int y) const override {
        for (int i = 0; i < count(); ++i)
            if (row(i).contains(x, y)) return i;
        return -1;
    }

    void draw(Canvas& cv) override {
        const int sel = selected();
        const int hover = hovered ? optionAt(hoverX_, hoverY_) : -1;
        for (int i = 0; i < count(); ++i) {
            const Rect r = row(i);
            const Rect mark{r.x + kRing, r.y + (r.h - kMark) / 2, kMark, kMark};
            const float radius = kMark / 2.f;
            if (i == hover) cv.fillRoundedRect(mark, radius, hoverColor());
            cv.strokeRoundedRect(mark, radius, i == sel ? 2.f : 1.f,
                                 i == sel ? theme.primary : theme.textSecondary);
            if (i == sel) {
                cv.fillRoundedRect(Rect{mark.x + 4, mark.y + 4, kMark - 8, kMark - 8},
                                   radius - 4.f, theme.primary);
            }
            if (focused && i == std::max(sel, 0)) {
                cv.strokeRoundedRect(Rect{mark.x - kRing, mark.y - kRing, kMark + 2 * kRing,
                                          kMark + 2 * kRing},
                                     radius + kRing, 1.5f, theme.primary);
            }
            const int x = mark.right() + 8;
            drawLabel(cv, options[static_cast<size_t>(i)], theme.text,
                      Rect{x, r.y, r.right() - x, r.h});
        }
    }
};

// ---------------------------------------------------------------------------
// TabRowNode — tab titles in a row, each as wide as its title, on a line that
// runs under the whole row. The selected one has a bar under it.
// ---------------------------------------------------------------------------
struct TabRowNode : ChoiceNode {
    static constexpr int kPadX = 16;      // left and right of a title
    static constexpr int kPadY = 10;      // above and below it
    static constexpr int kIndicator = 3;  // the bar under the selected tab

    std::vector<int> widths_;   // of the tabs, from measure()

    TabRowNode(Modifier m, ChoiceSelection v, std::vector<std::string> options_,
               Theme t = currentTheme())
        : ChoiceNode(NodeKind::TabRow, std::move(m), std::move(v), std::move(options_),
                     std::move(t)) {}

    Size measure(const Constraints& c, Composer& comp) override {
        widths_.clear();
        for (const std::string& s : options)
            widths_.push_back(comp.measureText(s, font()).w + 2 * kPadX);
        return ChoiceNode::measure(c, comp);
    }
    Size contentSize() const override {
        int w = 0;
        for (int tw : widths_) w += tw;
        return {w, textH_ + 2 * kPadY};
    }

    Rect tab(int i) const {
        const Rect b = innerBounds();
        int x = b.x;
        for (int j = 0; j < i && j < static_cast<int>(widths_.size()); ++j) x += widths_[j];
        const int w = i < static_cast<int>(widths_.size()) ? widths_[i] : 0;
        return {x, b.y, w, b.h};
    }
    int optionAt(int x, int y) const override {
        if (!innerBounds().contains(x, y)) return -1;
        for (int i = 0; i < count(); ++i)
            if (tab(i).contains(x, y)) return i;
        return -1;
    }

    void draw(Canvas& cv) override {
        const Rect b = innerBounds();
        if (b.w <= 0 || b.h <= 0) return;
        cv.pushClip(b);
        cv.fillRect(Rect{b.x, b.bottom() - 1, b.w, 1}, theme.border);
        const int sel = selected();
        const int hover = hovered ? optionAt(hoverX_, hoverY_) : -1;
        for (int i = 0; i < count(); ++i) {
            const Rect t = tab(i);
            if (i == hover) cv.fillRect(t, hoverColor());
            if (i == sel) {
                cv.fillRoundedRect(Rect{t.x + 4, t.bottom() - kIndicator, t.w - 8, kIndicator},
                                   1.5f, theme.primary);
            }
            drawLabel(cv, options[static_cast<size_t>(i)],
                      i == sel ? theme.primary : theme.textSecondary, t, true);
            if (focused && i == std::max(sel, 0))
                cv.strokeRoundedRect(Rect{t.x + 2, t.y + 2, t.w - 4, t.h - 4}, 4.f, 2.f,
                                     theme.primary);
        }
        cv.popClip();
    }
};

// ---------------------------------------------------------------------------
// DropdownNode — shows the selected option; a click opens the list of all in a
// popup below, or above where there is more room. A long list scrolls.
// ---------------------------------------------------------------------------
struct DropdownNode : ChoiceNode {
    static constexpr int kMaxRows = 8;    // shown at once
    static constexpr int kPad = 4;        // above and below the rows
    static constexpr int kTextX = 12;
    static constexpr int kArrowW = 28;

    // Of the open list. Interaction state — preserved via node reuse.
    Rect list_{};
    int current_ = -1;   // the option that Enter takes
    int scroll_ = 0;
    bool barDragging_ = false;
    int barGrabY_ = 0;   // pointer offset from the thumb's top at press

    DropdownNode(Modifier m, ChoiceSelection v, std::vector<std::string> options_,
                 Theme t = currentTheme())
        : ChoiceNode(NodeKind::Dropdown, std::move(m), std::move(v), std::move(options_),
                     std::move(t)) {}

    void applyConfig(const Node& src) override {
        ChoiceNode::applyConfig(src);
        if (current_ >= count()) current_ = -1;
    }

    int rowHeight() const { return textH_ + 12; }
    Size contentSize() const override {
        return {kTextX + widest_ + kArrowW, rowHeight()};
    }

    // ---- the list ----
    Rect rows() const {   // the part of it that shows the options
        return {list_.x, list_.y + kPad, list_.w, list_.h - 2 * kPad};
    }
    int maxScroll() const { return std::max(0, count() * rowHeight() - rows().h); }
    int optionAt(int x, int y) const override {
        const Rect r = rows();
        if (!r.contains(x, y) || (maxScroll() > 0 && x >= r.right() - 12)) return -1;
        const int i = (y - r.y + scroll_) / rowHeight();
        return i < count() ? i : -1;
    }
    void reveal(int i) {
        if (i < 0) return;
        const int y = i * rowHeight();
        scroll_ = std::clamp(std::clamp(scroll_, y + rowHeight() - rows().h, y), 0, maxScroll());
    }

    Rect popupBounds(Size window) override {
        if (options.empty()) return {};
        const Rect box = innerBounds();
        constexpr int kGap = 2;
        const int all = count() * rowHeight() + 2 * kPad;
        const int wanted = std::min(all, kMaxRows * rowHeight() + 2 * kPad);
        const int below = window.h - box.bottom() - kGap, above = box.y - kGap;
        const bool up = wanted > below && above > below;
        const int h = std::min(wanted, std::max(up ? above : below, rowHeight() + 2 * kPad));
        const int w = std::min(
            window.w, std::max(box.w, widest_ + 2 * kTextX + (h < all ? 12 : 0)));
        list_ = {std::clamp(box.x, 0, window.w - w), up ? box.y - kGap - h : box.bottom() + kGap,
                 w, h};
        scroll_ = std::clamp(scroll_, 0, maxScroll());
        return list_;
    }

    void open(Composer& comp) {
        current_ = selected();
        barDragging_ = false;
        comp.openPopup(*this);
        scroll_ = 0;
        reveal(current_);
    }

    // ---- scrollbar ----
    int thumbHeight() const {
        const int h = rows().h;
        return std::min(h, std::max(24, h * h / std::max(1, count() * rowHeight())));
    }
    int thumbY() const {
        return rows().y + (rows().h - thumbHeight()) * scroll_ / std::max(1, maxScroll());
    }
    void dragThumb(int y) {
        const int travel = std::max(1, rows().h - thumbHeight());
        scroll_ = std::clamp((y - barGrabY_ - rows().y) * maxScroll() / travel, 0, maxScroll());
    }

    // ---- input ----
    void onFocus(Composer& comp, int x, int y) override {
        ChoiceNode::onFocus(comp, x, y);
        barDragging_ = comp.popupNode() == this && maxScroll() > 0 && rows().contains(x, y) &&
                       x >= rows().right() - 12;
        if (!barDragging_) return;
        const bool onThumb = y >= thumbY() && y < thumbY() + thumbHeight();
        barGrabY_ = onThumb ? y - thumbY() : thumbHeight() / 2;
        dragThumb(y);
    }
    void onDrag(Composer&, int, int y) override {
        if (barDragging_) dragThumb(y);
    }
    bool onHover(Composer& comp, int x, int y) override {
        // A pointer at rest must not undo what the keyboard does.
        if (x == hoverX_ && y == hoverY_) return false;
        hoverX_ = x;
        hoverY_ = y;
        if (comp.popupNode() != this || (pressed && barDragging_)) return false;
        const int i = optionAt(x, y);
        if (i < 0 || i == current_) return false;
        current_ = i;
        return true;
    }
    bool onScroll(int dips) override {
        const int before = scroll_;
        scroll_ = std::clamp(scroll_ - dips, 0, maxScroll());
        const int i = optionAt(hoverX_, hoverY_);
        if (i >= 0) current_ = i;
        return scroll_ != before;
    }
    void onClick(Composer& comp, int x, int y) override {
        if (comp.popupNode() != this) {
            open(comp);
            return;
        }
        const int i = optionAt(x, y);
        if (barDragging_ || i < 0 || i != optionAt(pressX_, pressY_)) return;
        choose(i);
        comp.closePopup();
    }
    bool handleKeyDown(const KeyEvent& e, Composer& comp) override {
        const bool enter = e.key == Key::Enter || e.key == Key::Space;
        if (comp.popupNode() != this) {
            if (!enter) return ChoiceNode::handleKeyDown(e, comp);
            open(comp);
            return true;
        }
        if (enter) {
            choose(current_);
            comp.closePopup();
            return true;
        }
        const int to = moved(current_, e.key);
        if (to < 0) return false;
        current_ = to;
        reveal(to);
        return true;
    }

    // ---- drawing ----
    void draw(Canvas& cv) override {
        const Rect b = innerBounds();
        if (b.w <= 0 || b.h <= 0) return;
        cv.fillRoundedRect(b, 6.f, theme.surface);
        if (hovered) cv.fillRoundedRect(b, 6.f, hoverColor());
        if (const int i = selected(); i >= 0) {
            drawLabel(cv, options[static_cast<size_t>(i)], theme.text,
                      Rect{b.x + kTextX, b.y, std::max(0, b.w - kTextX - kArrowW), b.h});
        }
        const float x = static_cast<float>(b.right()) - 15.f;
        const float y = static_cast<float>(b.y) + static_cast<float>(b.h) / 2.f;
        cv.drawPolyline({{x - 4.5f, y - 2.f}, {x, y + 2.5f}, {x + 4.5f, y - 2.f}},
                        theme.textSecondary, 1.5f);
        cv.strokeRoundedRect(b, 6.f, focused ? 2.f : 1.f,
                             focused ? theme.primary : theme.border);
    }

    void drawPopup(Canvas& cv) override {
        cv.fillRoundedRect(list_, 6.f, theme.surface);
        const Rect view = rows();
        const bool bar = maxScroll() > 0;
        const int sel = selected();
        cv.pushClip(view);
        for (int i = scroll_ / rowHeight(); i < count(); ++i) {
            const Rect r{view.x + kPad, view.y + i * rowHeight() - scroll_,
                         view.w - 2 * kPad - (bar ? 8 : 0), rowHeight()};
            if (r.y >= view.bottom()) break;
            if (i == current_) cv.fillRoundedRect(r, 4.f, theme.text.withAlpha(24));
            if (i == sel)
                cv.fillRoundedRect(Rect{r.x, r.y + 7, 3, r.h - 14}, 1.5f, theme.primary);
            drawLabel(cv, options[static_cast<size_t>(i)], theme.text,
                      Rect{view.x + kTextX, r.y, r.right() - view.x - kTextX, r.h});
        }
        cv.popClip();
        if (bar) {
            cv.fillRoundedRect(Rect{view.right() - 8, thumbY(), 4, thumbHeight()}, 2.f,
                               theme.textSecondary.withAlpha(160));
        }
        cv.strokeRoundedRect(list_, 6.f, 1.f, theme.border);
    }
};

// ---------------------------------------------------------------------------
// Pick one of several options by index. For values of the app's own type,
// see the typed choices below (Option).
// `selected` is the index of the option. Either a
// State<int> holds it, which is read and written like the value of a Slider:
//
//   static Element Speed() {
//       auto speed = rememberState(0);
//       return SegmentedButtons(speed, {"1x", "10x", "100x"});
//   }
//
// Or the app keeps it: each widget also takes the index itself and a function
// that is told which other option was chosen. The widget shows the choice only
// once the app passes the new index:
//
//   return SegmentedButtons(sim.status().speed, {"1x", "10x", "100x"},
//                           [](int i) { sim.send(SetSpeed{i}); });
//
// Any number that is not an index, such as -1, means that none is selected.
// ---------------------------------------------------------------------------

// A box with the selected option that opens a list of all. For many options, or
// little room.
inline Element Dropdown(State<int> selected, std::vector<std::string> options,
                        Modifier m = {}) {
    return Element(std::make_unique<DropdownNode>(std::move(m), std::move(selected),
                                                  std::move(options)));
}
inline Element Dropdown(int selected, std::vector<std::string> options,
                        std::function<void(int)> onSelect, Modifier m = {}) {
    return Element(std::make_unique<DropdownNode>(
        std::move(m), ChoiceSelection(selected, std::move(onSelect)), std::move(options)));
}

// All options in a row. For a few short ones.
inline Element SegmentedButtons(State<int> selected, std::vector<std::string> options,
                                Modifier m = {}) {
    return Element(std::make_unique<SegmentedButtonsNode>(std::move(m), std::move(selected),
                                                          std::move(options)));
}
inline Element SegmentedButtons(int selected, std::vector<std::string> options,
                                std::function<void(int)> onSelect, Modifier m = {}) {
    return Element(std::make_unique<SegmentedButtonsNode>(
        std::move(m), ChoiceSelection(selected, std::move(onSelect)), std::move(options)));
}

// All options below each other. For a few longer ones.
inline Element RadioGroup(State<int> selected, std::vector<std::string> options,
                          Modifier m = {}) {
    return Element(std::make_unique<RadioGroupNode>(std::move(m), std::move(selected),
                                                    std::move(options)));
}
inline Element RadioGroup(int selected, std::vector<std::string> options,
                          std::function<void(int)> onSelect, Modifier m = {}) {
    return Element(std::make_unique<RadioGroupNode>(
        std::move(m), ChoiceSelection(selected, std::move(onSelect)), std::move(options)));
}

// ---------------------------------------------------------------------------
// Tabs — switch between views. Each Tab names the value it stands for, its
// title, and the view it shows; only the view of the selected tab is built.
// The value can be an enum class, a number, a string, anything comparable.
//
//   enum class Page { map, dynamics };
//   auto page = rememberState(Page::map);
//
//   return Tabs(page,
//               Tab(Page::map, "Map", MapView),
//               Tab(Page::dynamics, "Dynamics", DynamicsView));
//
// The tabs fill the width, the view goes below them; Tabs fills the room it
// is given unless a Modifier says otherwise: Tabs(page, Modifier{}..., Tab...).
// A view that should take all the height left gives itself weight(1).
//
// For tabs apart from their views, such as in a toolbar, TabRow shows only the
// titles; leave the view out of each Tab:
//
//   TabRow(page, Tab(Page::map, "Map"), Tab(Page::dynamics, "Dynamics"))
//
// Both also take the selected value and a function told about a choice, in
// place of the State, when the app keeps it itself:
//
//   Tabs(sim.page(), [](Page p) { sim.send(ShowPage{p}); }, Tab(...), ...)
// ---------------------------------------------------------------------------
template <class T>
struct Tab {
    T value;
    std::string title;
    std::function<Element()> view;   // none: only a title, for TabRow

    Tab(T v, std::string t) : value(std::move(v)), title(std::move(t)) {}
    template <class F>
        requires std::is_invocable_r_v<Element, F&>
    Tab(T v, std::string t, F f)
        : value(std::move(v)), title(std::move(t)), view(std::move(f)) {}
};
template <class T>
Tab(T, const char*) -> Tab<T>;
template <class T, class F>
Tab(T, const char*, F) -> Tab<T>;

namespace detail {

// A choice of typed values with these labels. The selected value comes from
// `selected()`, read whenever the node needs it; a value that is not among
// them selects none.
template <class NodeT, class T>
Element typedChoice(std::function<T()> selected, std::function<void(T)> onSelect,
                    std::vector<T> valueList, std::vector<std::string> labels, Modifier m) {
    auto values = std::make_shared<std::vector<T>>(std::move(valueList));
    auto index = [values, selected = std::move(selected)] {
        const T v = selected();
        const auto it = std::find(values->begin(), values->end(), v);
        return it == values->end() ? -1 : static_cast<int>(it - values->begin());
    };
    auto choose = [values, onSelect = std::move(onSelect)](int i) {
        if (onSelect && i >= 0 && i < static_cast<int>(values->size()))
            onSelect((*values)[static_cast<std::size_t>(i)]);
    };
    return Element(std::make_unique<NodeT>(
        std::move(m), ChoiceSelection(std::move(index), std::move(choose)), std::move(labels)));
}

template <class T>
Element tabRow(std::function<T()> selected, std::function<void(T)> onSelect,
               const std::vector<Tab<T>>& tabs, Modifier m) {
    std::vector<std::string> titles;
    std::vector<T> values;
    for (const Tab<T>& t : tabs) {
        titles.push_back(t.title);
        values.push_back(t.value);
    }
    return typedChoice<TabRowNode, T>(std::move(selected), std::move(onSelect), std::move(values),
                                      std::move(titles), std::move(m));
}

template <class T>
std::function<T()> readFrom(State<T> state) {
    return [state] { return state.get(); };
}
template <class T>
std::function<T()> fixed(T value) {
    return [value = std::move(value)] { return value; };
}

template <class T>
Element tabs(std::function<T()> current, std::function<void(T)> onSelect,
             std::vector<Tab<T>> tabs, Modifier m) {
    const T selected = current();
    std::vector<Element> children;
    children.push_back(
        tabRow(std::move(current), std::move(onSelect), tabs, Modifier{}.fillMaxWidth()));
    bool shown = false;   // the first tab of the value, like the row
    for (Tab<T>& t : tabs) {
        const bool show = !shown && t.value == selected && t.view;
        shown = shown || t.value == selected;
        // A place for each tab, so that each view keeps its own state.
        children.push_back(show ? Element(std::move(t.view)) : Element::none());
    }
    return Column(std::move(m), std::move(children));
}

template <class T>
std::function<void(T)> writeTo(State<T> state) {
    return [state](T v) { state = std::move(v); };
}

inline Modifier fillAll() { return Modifier{}.fillMaxWidth().fillMaxHeight(); }

} // namespace detail

template <class T, class... Ts>
    requires(std::convertible_to<Ts, Tab<T>> && ...)
Element Tabs(State<T> selected, Modifier m, Ts... tabs) {
    return detail::tabs<T>(detail::readFrom(selected), detail::writeTo(selected), {Tab<T>(std::move(tabs))...},
                           std::move(m));
}
template <class T, class... Ts>
    requires(std::convertible_to<Ts, Tab<T>> && ...)
Element Tabs(State<T> selected, Ts... tabs) {
    return Tabs(std::move(selected), detail::fillAll(), std::move(tabs)...);
}
template <class T, class... Ts>
    requires(std::convertible_to<Ts, Tab<T>> && ...)
Element Tabs(T selected, std::type_identity_t<std::function<void(T)>> onSelect, Modifier m,
             Ts... tabs) {
    return detail::tabs<T>(detail::fixed(std::move(selected)), std::move(onSelect), {Tab<T>(std::move(tabs))...},
                           std::move(m));
}
template <class T, class... Ts>
    requires(std::convertible_to<Ts, Tab<T>> && ...)
Element Tabs(T selected, std::type_identity_t<std::function<void(T)>> onSelect, Ts... tabs) {
    return Tabs(std::move(selected), std::move(onSelect), detail::fillAll(), std::move(tabs)...);
}

template <class T, class... Ts>
    requires(std::convertible_to<Ts, Tab<T>> && ...)
Element TabRow(State<T> selected, Modifier m, Ts... tabs) {
    return detail::tabRow<T>(detail::readFrom(selected), detail::writeTo(selected), {Tab<T>(std::move(tabs))...},
                             std::move(m));
}
template <class T, class... Ts>
    requires(std::convertible_to<Ts, Tab<T>> && ...)
Element TabRow(State<T> selected, Ts... tabs) {
    return TabRow(std::move(selected), Modifier{}.fillMaxWidth(), std::move(tabs)...);
}
template <class T, class... Ts>
    requires(std::convertible_to<Ts, Tab<T>> && ...)
Element TabRow(T selected, std::type_identity_t<std::function<void(T)>> onSelect, Modifier m,
               Ts... tabs) {
    return detail::tabRow<T>(detail::fixed(std::move(selected)), std::move(onSelect), {Tab<T>(std::move(tabs))...},
                             std::move(m));
}
template <class T, class... Ts>
    requires(std::convertible_to<Ts, Tab<T>> && ...)
Element TabRow(T selected, std::type_identity_t<std::function<void(T)>> onSelect, Ts... tabs) {
    return TabRow(std::move(selected), std::move(onSelect), Modifier{}.fillMaxWidth(),
                  std::move(tabs)...);
}

// ---------------------------------------------------------------------------
// Typed choices — Dropdown, SegmentedButtons and RadioGroup of values rather
// than indexes, like Tabs. Each Option names its value and its label:
//
//   enum class Scale { real, ten, fastest };
//   auto scale = rememberState(Scale::real);
//
//   return SegmentedButtons(scale,
//                           Option(Scale::real, "×1"),
//                           Option(Scale::ten, "×10"),
//                           Option(Scale::fastest, "Fastest"));
//
// To pick from a list, name how each item reads; the items themselves are
// the values, or `value` gives each one's value, such as an id:
//
//   Dropdown(shipId, ships, &Ship::id, &Ship::name, Modifier{}.width(240))
//   Dropdown(unit, units, [](Unit u) { return std::string(unitName(u)); })
//
// Both also take the selected value and a function told about a choice, in
// place of the State. A value that is not among the options selects none.
// ---------------------------------------------------------------------------
template <class T>
struct Option {
    T value;
    std::string label;

    Option(T v, std::string l) : value(std::move(v)), label(std::move(l)) {}
};
template <class T>
Option(T, const char*) -> Option<T>;

namespace detail {

template <class NodeT, class T>
Element options(std::function<T()> selected, std::function<void(T)> onSelect,
                std::vector<Option<T>> list, Modifier m) {
    std::vector<T> values;
    std::vector<std::string> labels;
    for (Option<T>& o : list) {
        values.push_back(std::move(o.value));
        labels.push_back(std::move(o.label));
    }
    return typedChoice<NodeT, T>(std::move(selected), std::move(onSelect), std::move(values),
                                 std::move(labels), std::move(m));
}

template <class NodeT, class T, class Items, class ValueFn, class LabelFn>
Element fromList(std::function<T()> selected, std::function<void(T)> onSelect, const Items& items,
                 ValueFn value, LabelFn label, Modifier m) {
    std::vector<T> values;
    std::vector<std::string> labels;
    for (const auto& item : items) {
        values.push_back(std::invoke(value, item));
        labels.push_back(std::string(std::invoke(label, item)));
    }
    return typedChoice<NodeT, T>(std::move(selected), std::move(onSelect), std::move(values),
                                 std::move(labels), std::move(m));
}

inline constexpr auto itself = [](const auto& item) { return item; };

template <class Items, class F>
using ItemResult = std::invoke_result_t<F&, std::ranges::range_reference_t<const Items>>;

// The forms the typed choices take, written once for the three.
template <class NodeT, class T, class... Os>
    requires(sizeof...(Os) > 0 && (std::convertible_to<Os, Option<T>> && ...))
Element choose(State<T> selected, Modifier m, Os... list) {
    return options<NodeT, T>(readFrom(selected), writeTo(selected), {Option<T>(std::move(list))...},
                             std::move(m));
}
template <class NodeT, class T, class... Os>
    requires(sizeof...(Os) > 0 && (std::convertible_to<Os, Option<T>> && ...))
Element choose(State<T> selected, Os... list) {
    return choose<NodeT>(std::move(selected), Modifier{}, std::move(list)...);
}
template <class NodeT, class T, class... Os>
    requires(sizeof...(Os) > 0 && (std::convertible_to<Os, Option<T>> && ...))
Element choose(T selected, std::type_identity_t<std::function<void(T)>> onSelect, Modifier m,
               Os... list) {
    return options<NodeT, T>(fixed(std::move(selected)), std::move(onSelect),
                             {Option<T>(std::move(list))...}, std::move(m));
}
template <class NodeT, class T, class... Os>
    requires(sizeof...(Os) > 0 && (std::convertible_to<Os, Option<T>> && ...))
Element choose(T selected, std::type_identity_t<std::function<void(T)>> onSelect, Os... list) {
    return choose<NodeT>(std::move(selected), std::move(onSelect), Modifier{}, std::move(list)...);
}
template <class NodeT, class T, std::ranges::input_range Items, class ValueFn, class LabelFn>
    requires std::convertible_to<ItemResult<Items, ValueFn>, T>
Element choose(State<T> selected, const Items& items, ValueFn value, LabelFn label,
               Modifier m = {}) {
    return fromList<NodeT, T>(readFrom(selected), writeTo(selected), items, std::move(value),
                              std::move(label), std::move(m));
}
template <class NodeT, class T, std::ranges::input_range Items, class LabelFn>
    requires std::same_as<std::ranges::range_value_t<Items>, T>
Element choose(State<T> selected, const Items& items, LabelFn label, Modifier m = {}) {
    return choose<NodeT>(std::move(selected), items, itself, std::move(label), std::move(m));
}
template <class NodeT, class T, std::ranges::input_range Items, class ValueFn, class LabelFn>
    requires std::convertible_to<ItemResult<Items, ValueFn>, T>
Element choose(T selected, std::type_identity_t<std::function<void(T)>> onSelect,
               const Items& items, ValueFn value, LabelFn label, Modifier m = {}) {
    return fromList<NodeT, T>(fixed(std::move(selected)), std::move(onSelect), items,
                              std::move(value), std::move(label), std::move(m));
}

template <class NodeT, class... Args>
concept Choosable = requires(Args&&... args) { choose<NodeT>(std::forward<Args>(args)...); };

} // namespace detail

template <class... Args>
    requires detail::Choosable<DropdownNode, Args...>
Element Dropdown(Args&&... args) {
    return detail::choose<DropdownNode>(std::forward<Args>(args)...);
}
template <class... Args>
    requires detail::Choosable<SegmentedButtonsNode, Args...>
Element SegmentedButtons(Args&&... args) {
    return detail::choose<SegmentedButtonsNode>(std::forward<Args>(args)...);
}
template <class... Args>
    requires detail::Choosable<RadioGroupNode, Args...>
Element RadioGroup(Args&&... args) {
    return detail::choose<RadioGroupNode>(std::forward<Args>(args)...);
}

// Classic API.
inline void Dropdown(ComposeScope& s, State<int> selected, std::vector<std::string> options,
                     const Modifier& m = {}) {
    s.emit<DropdownNode>(m, std::move(selected), std::move(options));
}
inline void SegmentedButtons(ComposeScope& s, State<int> selected,
                             std::vector<std::string> options, const Modifier& m = {}) {
    s.emit<SegmentedButtonsNode>(m, std::move(selected), std::move(options));
}
inline void RadioGroup(ComposeScope& s, State<int> selected, std::vector<std::string> options,
                       const Modifier& m = {}) {
    s.emit<RadioGroupNode>(m, std::move(selected), std::move(options));
}
inline void Dropdown(ComposeScope& s, int selected, std::vector<std::string> options,
                     std::function<void(int)> onSelect, const Modifier& m = {}) {
    s.emit<DropdownNode>(m, ChoiceSelection(selected, std::move(onSelect)), std::move(options));
}
inline void SegmentedButtons(ComposeScope& s, int selected, std::vector<std::string> options,
                             std::function<void(int)> onSelect, const Modifier& m = {}) {
    s.emit<SegmentedButtonsNode>(m, ChoiceSelection(selected, std::move(onSelect)), std::move(options));
}
inline void RadioGroup(ComposeScope& s, int selected, std::vector<std::string> options,
                       std::function<void(int)> onSelect, const Modifier& m = {}) {
    s.emit<RadioGroupNode>(m, ChoiceSelection(selected, std::move(onSelect)), std::move(options));
}

} // namespace v1
} // namespace miune
