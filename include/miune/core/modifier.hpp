// Miune — Modifier chain: declarative layout/draw/interaction options.
#pragma once

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>
#include <utility>

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/cursor.hpp"
#include "miune/core/key.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/menu_item.hpp"
#include "miune/core/pointer.hpp"
#include "miune/core/theme.hpp"

namespace miune { inline namespace v1 {

// Which GPU canvas renders the window (host config carried by the Modifier;
// consumed by App, ignored by widgets).
enum class Backend {
    Vulkan,   // the default; without it, App on Windows falls back to Direct2D and reports it
    D2D,      // Direct2D (Windows only)
};

// Where a child sits in a Box, on both axes: across (Start, Center, End) and
// down (Top, Center, Bottom). In a Row only the vertical part counts; in a
// Column only the horizontal one.
//
//   Box(Chart(), Button("Grid", toggle, Modifier{}.align(Alignment::TopEnd)))
enum class Alignment {
    TopStart, TopCenter, TopEnd,
    CenterStart, Center, CenterEnd,
    BottomStart, BottomCenter, BottomEnd,
};

// Immutable-ish chain of appearance/behavior options attached to a node,
// mirroring Compose's Modifier. Built with chained calls:
//
//   Modifier{}.padding(12).background(Colors::surface).cornerRadius(8)
//            .clickable(onClick).fillMaxWidth()
//
// Storage members carry a trailing underscore; the fluent methods do not.
struct Modifier {
    struct PaddingSpec    { int left = 0, top = 0, right = 0, bottom = 0; };
    struct SizeSpec       { int w = -1, h = -1; };          // -1 = unspecified
    struct BackgroundSpec { Color color; };
    struct BorderSpec     { Color color; float width = 1.f; };
    struct ClickableSpec  {
        std::function<void()> onClick;
        Color focusRing;      // around the element while the keyboard is on it, with
        Color focusRingGap;   // this line inside, to show on a fill of the same color
    };
    struct PointerSpec    { std::function<bool(const PointerEvent&)> onEvent; };
    struct TooltipSpec    { std::string text; Theme theme; };
    struct ContextMenuSpec { std::vector<MenuItem> items; Theme theme; };

    enum class Align { Start, Center, End };

    std::optional<PaddingSpec>    padding_;
    std::optional<SizeSpec>       size_;
    std::optional<BackgroundSpec> background_;
    std::optional<BorderSpec>     border_;
    std::optional<ClickableSpec>  clickable_;
    std::optional<PointerSpec>    pointerInput_;
    std::optional<TooltipSpec>    tooltip_;
    std::optional<ContextMenuSpec> contextMenu_;
    std::optional<Color>          hoverBackground_;
    std::function<void(bool)>     onHover_;
    std::optional<Align>          align_;     // on the cross axis, both in a Box
    std::optional<Align>          alignX_;    // across; wins over align_
    std::optional<Align>          alignY_;    // down; wins over align_
    Cursor cursor_ = Cursor::Default;
    std::vector<std::function<bool(const KeyEvent&)>> onKey_;
    float weight_ = 0.f;             // consumed by Row/Column parents
    int   cornerRadius_ = 0;         // used by background/border drawing
    bool  fillMaxWidth_ = false;
    bool  fillMaxHeight_ = false;
    float fillFraction_ = 1.f;       // fraction of max width for fillMaxWidth(f)
    std::string key_;                // stable identity hint for reconciliation
    std::string title_ = "Miune"; // app/window title (App only)
    int timerIntervalMs_ = 0;          // app periodic tick, ms (App only)
    Backend backend_ = Backend::Vulkan;  // app rendering backend (App only)

    // ---- fluent builders ----
    Modifier& padding(int l, int t, int r, int b) { padding_ = PaddingSpec{l, t, r, b}; return *this; }
    Modifier& padding(int h, int v) { return padding(h, v, h, v); }
    Modifier& padding(int all) { return padding(all, all, all, all); }
    Modifier& size(int w, int h) { size_ = SizeSpec{w, h}; return *this; }
    Modifier& width(int w) { auto s = size_.value_or(SizeSpec{}); s.w = w; size_ = s; return *this; }
    Modifier& height(int h) { auto s = size_.value_or(SizeSpec{}); s.h = h; size_ = s; return *this; }
    Modifier& background(Color c) { background_ = BackgroundSpec{c}; return *this; }
    Modifier& border(Color c, float w = 1.f) { border_ = BorderSpec{c, w}; return *this; }
    Modifier& cornerRadius(int r) { cornerRadius_ = r; return *this; }
    // Calls f on a click. A Tab stop: Enter and Space click it too.
    Modifier& clickable(std::function<void()> f) {
        const Theme theme = currentTheme();
        clickable_ = ClickableSpec{std::move(f), theme.primary, theme.surface};
        return *this;
    }
    // Raw mouse input with local coordinates: f(const PointerEvent&) is called
    // for every event on this element (see pointer.hpp).
    //
    //   Modifier{}.pointerInput([offset](const PointerEvent& e) {
    //       if (e.type == PointerEventType::Drag) offset = offset + e.dx;
    //   })
    //
    // f may return bool: false from a Press or Wheel declines it, and it goes
    // to whatever would get it without this handler (the element's own
    // clickable, what lies beneath, the enclosing scroll container). Write a
    // State to repaint.
    template <typename F>
    Modifier& pointerInput(F f) {
        if constexpr (std::is_void_v<std::invoke_result_t<F&, const PointerEvent&>>) {
            pointerInput_ = PointerSpec{[f = std::move(f)](const PointerEvent& e) mutable {
                f(e);
                return true;
            }};
        } else {
            pointerInput_ = PointerSpec{std::move(f)};
        }
        return *this;
    }
    // Key presses: f(const KeyEvent&) returns true when it used the key.
    // Handlers run for the focused element and the elements around it,
    // innermost first, then for every other element in the window. A key a
    // focused text field types is not offered to them.
    //
    //   Modifier{}.onKey([&](const KeyEvent& e) {
    //       if (e.key != Key::F5) return false;
    //       reload();
    //       return true;
    //   })
    //
    // An element can have several handlers; they run in the order added.
    Modifier& onKey(std::function<bool(const KeyEvent&)> f) {
        if (f) onKey_.push_back(std::move(f));
        return *this;
    }
    // A key that calls f. With a Key (Key::Space, Key::F5, Key::S), the held
    // Shift, Ctrl and Alt must be exactly mods. With a Char (Char{'+'}), the
    // key must type that character with the current layout: letters match
    // either case and Shift must be as given, other characters ignore Shift.
    // A held key does not repeat a shortcut.
    //
    //   Modifier{}.shortcut(Key::Space, [&] { playing = !playing; })
    //             .shortcut(Char{'+'}, [&] { speed = speed * 2; })
    //             .shortcut(Key::S, Mods::Ctrl, save)
    Modifier& shortcut(Key key, Mods mods, std::function<void()> f) {
        return onKey([key, mods, f = std::move(f)](const KeyEvent& e) {
            if (e.key != key || e.mods != mods) return false;
            if (!e.repeat && f) f();
            return true;
        });
    }
    Modifier& shortcut(Key key, std::function<void()> f) {
        return shortcut(key, Mods::None, std::move(f));
    }
    Modifier& shortcut(Char ch, Mods mods, std::function<void()> f) {
        return onKey([ch, mods, f = std::move(f)](const KeyEvent& e) {
            if (!detail::matchesChar(e, ch, mods)) return false;
            if (!e.repeat && f) f();
            return true;
        });
    }
    Modifier& shortcut(Char ch, std::function<void()> f) {
        return shortcut(ch, Mods::None, std::move(f));
    }
    // The mouse pointer over this element and the elements inside it that
    // set none themselves. It stays while a button pressed here is held, even
    // outside of the element. Change it with a State to show another one, e.g.
    // Cursor::Grabbing during a drag.
    //
    //   Modifier{}.cursor(dragging ? Cursor::Grabbing : Cursor::Grab)
    Modifier& cursor(Cursor c) { cursor_ = c; return *this; }
    // A line of text shown in a small box near the pointer once it has rested
    // on this element for a moment (Composer::kTooltipDelayMs), until it
    // leaves or a button or key is pressed. Long text wraps. Drawn above
    // everything else, in the colors of the theme in effect here, inverted.
    //
    //   Box(Modifier{}.tooltip("How fast the turn rate grows per degree of rudder"), Text("K'"))
    Modifier& tooltip(std::string text) {
        if (text.empty()) tooltip_.reset();
        else tooltip_ = TooltipSpec{std::move(text), currentTheme()};
        return *this;
    }
    // A menu that a right click on this element opens, at the pointer. The menu
    // key and Shift+F10 open it while the element, or one inside it, has the
    // focus, and the shortcuts of its items work then too.
    //
    //   Text(route.name, Modifier{}.contextMenu({MenuItem("Rename...", rename),
    //                                            MenuItem("Delete...", askDelete)}))
    //
    // It comes before this element's own pointerInput. A pointerInput of an
    // element inside gets the right button first; return false to pass it on.
    Modifier& contextMenu(std::vector<MenuItem> items) {
        if (items.empty()) {
            contextMenu_.reset();
        } else {
            contextMenu_ = ContextMenuSpec{std::move(items), currentTheme()};
        }
        return *this;
    }
    // While the pointer is over the element, also over its children: a
    // background in this color, drawn over background().
    //
    //   Modifier{}.fillMaxWidth().hoverBackground(currentTheme().text.withAlpha(20))
    Modifier& hoverBackground(Color c) { hoverBackground_ = c; return *this; }
    // Told true when the pointer comes over the element (or its children),
    // false when it leaves, for an app that needs to know, such as to mark the
    // same item in a chart.
    //
    //   Modifier{}.onHover([marked, id](bool over) { marked = over ? id : ""; })
    Modifier& onHover(std::function<void(bool)> f) { onHover_ = std::move(f); return *this; }
    Modifier& align(Align a) { align_ = a; return *this; }
    Modifier& align(Alignment a) {
        const int i = static_cast<int>(a);
        alignX_ = static_cast<Align>(i % 3);
        alignY_ = static_cast<Align>(i / 3);
        return *this;
    }
    // In a Row or Column: the children without weight() are measured first, and
    // the weighted ones split the width (Column: height) that is left, in
    // proportion to their weights, whatever the size of their content. Where
    // there is no limit, as along a ScrollColumn, weight() does nothing.
    // A child without weight() gets the width it wants. When a Row is too narrow
    // for all of them, the texts in it wrap, the widest first.
    Modifier& weight(float w) { weight_ = w; return *this; }
    Modifier& fillMaxWidth() { fillMaxWidth_ = true; fillFraction_ = 1.f; return *this; }
    // Compose-style partial fill: width = fraction * max width.
    Modifier& fillMaxWidth(float fraction) {
        fillMaxWidth_ = true;
        fillFraction_ = fraction;
        return *this;
    }
    Modifier& fillMaxHeight() { fillMaxHeight_ = true; return *this; }
    Modifier& key(std::string k) { key_ = std::move(k); return *this; }

    // App/window config — consumed by App, ignored by widgets.
    Modifier& title(std::string t) { title_ = std::move(t); return *this; }
    Modifier& timerIntervalMs(int ms) { timerIntervalMs_ = ms; return *this; }
    Modifier& backend(Backend b) { backend_ = b; return *this; }

    // ---- accessors ----
    int padLeft() const { return padding_ ? padding_->left : 0; }
    int padTop() const { return padding_ ? padding_->top : 0; }
    int padRight() const { return padding_ ? padding_->right : 0; }
    int padBottom() const { return padding_ ? padding_->bottom : 0; }
};

// The width (height) an element has for its content: the size the modifier gives
// it, or else what the parent offers, less the padding. Never more than the
// parent offers. Constraints::kUnbounded when there is no limit.
inline int contentRoomW(const Modifier& m, const Constraints& c) {
    int w = c.maxW;
    if (m.size_ && m.size_->w >= 0) w = m.size_->w;
    if (m.fillMaxWidth_ && c.hasBoundedWidth()) {
        w = static_cast<int>(static_cast<float>(c.maxW) * m.fillFraction_);
    }
    if (w >= Constraints::kUnbounded) {
        return Constraints::kUnbounded;
    }
    return std::max(0, c.clampW(w) - m.padLeft() - m.padRight());
}
inline int contentRoomH(const Modifier& m, const Constraints& c) {
    int h = c.maxH;
    if (m.size_ && m.size_->h >= 0) h = m.size_->h;
    if (m.fillMaxHeight_ && c.hasBoundedHeight()) h = c.maxH;
    if (h >= Constraints::kUnbounded) {
        return Constraints::kUnbounded;
    }
    return std::max(0, c.clampH(h) - m.padTop() - m.padBottom());
}

// Measures a node's *content* (inner) against the room it has inside the
// modifier's size and padding, then applies size/fill constraints and clamps.
// The inner callable takes the content Constraints and returns its Size.
template <typename F>
inline Size measureWithModifier(const Modifier& m, const Constraints& c, F&& inner) {
    const int pl = m.padLeft(), pt = m.padTop(), pr = m.padRight(), pb = m.padBottom();
    Constraints ic;
    ic.maxW = contentRoomW(m, c);
    ic.minW = std::clamp(c.minW - pl - pr, 0, ic.maxW);
    ic.maxH = contentRoomH(m, c);
    ic.minH = std::clamp(c.minH - pt - pb, 0, ic.maxH);

    Size s = inner(ic);
    int w = s.w + pl + pr;
    int h = s.h + pt + pb;
    if (m.size_) {
        if (m.size_->w >= 0) w = m.size_->w;
        if (m.size_->h >= 0) h = m.size_->h;
    }
    if (m.fillMaxWidth_ && c.hasBoundedWidth()) {
        w = static_cast<int>(static_cast<float>(c.maxW) * m.fillFraction_);
    }
    if (m.fillMaxHeight_ && c.hasBoundedHeight()) h = c.maxH;
    return c.clamp({w, h});
}

} // namespace v1
} // namespace miune
