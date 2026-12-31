// Miune — SidePanel: a panel at the edge of the window that folds into a bar.
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "miune/core/animation.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/pointer.hpp"
#include "miune/core/state.hpp"
#include "miune/core/theme.hpp"
#include "miune/core/widgets.hpp"

namespace miune {
inline namespace v1 {

// What an open SidePanel does to the content beside it.
enum class SidePanelMode {
    Docked,  // opens beside the bar; the content gets narrower
    Overlay, // opens over the content, which is dimmed; a click there closes it
};

// Which edge of the window the panel is at. Its bar is always on that edge.
enum class Edge { Left, Right };

struct SidePanelOptions {
    std::string title; // on the bar, turned to read down it, and over the panel
    int width = 260;   // of the open panel, without the bar
    SidePanelMode mode = SidePanelMode::Docked;
    Edge edge = Edge::Right;
};

namespace detail {

inline constexpr int kSidePanelBar = 28;
inline constexpr std::uint8_t kScrimAlpha = 70;
inline constexpr long long kSidePanelSlideMs = 150;

// ---------------------------------------------------------------------------
// SidePanelNode — the bar, and while open the panel and, over the content, a
// scrim. Docked, it is as wide as the bar and the panel. Over the content, it
// is as wide as the bar alone: the panel and the scrim are placed beyond it,
// and drawn and hit after what comes before it.
// ---------------------------------------------------------------------------
// Whether `target` is n or inside it.
inline bool holds(Node& n, const Node* target) {
    if (&n == target) return true;
    bool found = false;
    if (n.contentGroup)
        forEachNodeInGroup(*n.contentGroup, [&](Node& ch) { found = found || holds(ch, target); });
    return found;
}

struct SidePanelNode : Node {
    SidePanelOptions options;
    bool open = false;
    float shown = 0.f; // how far out the panel is, from 0 to 1, as it slides
    std::vector<Node*> m_children;
    int m_windowW = 0;
    // Set when the panel has just opened or closed: where the focus goes at
    // the next layout.
    enum class MoveFocus { None, Panel, Bar } m_moveFocus = MoveFocus::None;

    SidePanelNode(Modifier m, SidePanelOptions o, bool isOpen, float shownPart)
        : Node(NodeKind::SidePanel, std::move(m)), options(std::move(o)), open(isOpen),
          shown(std::clamp(shownPart, 0.f, 1.f)) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& other = static_cast<const SidePanelNode&>(src);
        if (other.open != open) m_moveFocus = other.open ? MoveFocus::Panel : MoveFocus::Bar;
        options = other.options;
        open = other.open;
        shown = other.shown;
    }

    // Over the content, Tab stays in the panel and its bar.
    bool keepsFocus() const override { return overlay(); }

    // Open, or still sliding back in.
    bool out() const { return open || shown > 0.f; }
    bool overlay() const { return out() && options.mode == SidePanelMode::Overlay; }
    bool docked() const { return out() && options.mode == SidePanelMode::Docked; }
    int panelW() const { return std::max(0, options.width); }
    // The part of the panel that is out of the bar.
    int shownW() const {
        return static_cast<int>(std::lround(static_cast<float>(panelW()) * shown));
    }

    // The children are the scrim (over the content only), the panel (while
    // out) and the bar, in that order.
    Node* scrim() const { return overlay() && m_children.size() == 3 ? m_children[0] : nullptr; }
    Node* panel() const {
        if (!out() || m_children.size() < 2) return nullptr;
        return m_children[m_children.size() - 2];
    }
    Node* bar() const { return m_children.empty() ? nullptr : m_children.back(); }

    Size measure(const Constraints& c, Composer& comp) override {
        Size r = measureWithModifier(mod, c, [&](const Constraints& ic) {
            m_children.clear();
            if (contentGroup)
                forEachNodeInGroup(*contentGroup, [&](Node& ch) { m_children.push_back(&ch); });
            m_windowW = comp.viewport().w;
            int h = ic.hasBoundedHeight() ? ic.maxH : 0;
            const auto exact = [&](Node* n, int w) {
                if (!n) return;
                const Size s = n->measure(Constraints{w, w, h, h}, comp);
                n->measuredSize = {w, s.h};
            };
            if (!ic.hasBoundedHeight()) { // as tall as the panel's content
                for (Node* n : m_children)
                    h = std::max(h, n->measure(Constraints{0, panelW(), 0, ic.maxH}, comp).h);
            }
            exact(bar(), kSidePanelBar);
            exact(panel(), panelW());
            exact(scrim(), m_windowW); // cut to the content's side in place()
            // Into the panel as it opens; back to the bar as it closes, unless
            // the focus has gone elsewhere meanwhile.
            if (m_moveFocus == MoveFocus::Panel && panel()) comp.focusAfterLayout(*panel());
            if (m_moveFocus == MoveFocus::Bar && bar() &&
                (!comp.focusedNode() || (panel() && holds(*panel(), comp.focusedNode()))))
                comp.focusAfterLayout(*bar());
            m_moveFocus = MoveFocus::None;
            return Size{kSidePanelBar + (docked() ? shownW() : 0), h};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
        const int left = x + mod.padLeft();
        const int top = y + mod.padTop();
        const bool atLeft = options.edge == Edge::Left;
        if (Node* s = scrim()) { // from the bar to the far side of the window
            const int from = atLeft ? left + kSidePanelBar : 0;
            const int to = atLeft ? m_windowW : left;
            s->measuredSize.w = std::max(0, to - from);
            s->place(from, top);
        }
        if (Node* b = bar()) b->place(atLeft ? left : left + (docked() ? shownW() : 0), top);
        if (Node* p = panel()) { // its edge away from the bar goes out first
            const int px = atLeft ? left + kSidePanelBar + shownW() - panelW()
                                  : (docked() ? left + shownW() - panelW() : left - shownW());
            p->place(px, top);
        }
    }

    // The part of the panel still in the bar is cut off: docked, at the
    // element's bounds; over the content, at the bar's outer edge.
    std::optional<Rect> childClip() const override {
        if (docked()) return bounds;
        if (!overlay()) return std::nullopt;
        const bool atLeft = options.edge == Edge::Left;
        const int edge = atLeft ? bounds.x : bounds.right();
        return atLeft ? Rect{edge, bounds.y, std::max(0, m_windowW - edge), bounds.h}
                      : Rect{0, bounds.y, edge, bounds.h};
    }
    bool clipContent(Canvas& cv) override {
        const auto clip = childClip();
        if (!clip) return false;
        cv.pushClip(*clip);
        return true;
    }

    void draw(Canvas&) override {}
};

// The bar: a chevron that points the way the panel moves next, and the title
// turned to read from top to bottom.
inline Element sidePanelBar(const SidePanelOptions& o, bool open, std::function<void()> toggle) {
    const Theme& t = currentTheme();
    const bool atLeft = o.edge == Edge::Left;
    return DrawArea(Modifier{}
                        .key("side panel bar") // the same node as the panel comes and goes
                        .background(t.surface)
                        .clickable(std::move(toggle))
                        .hoverBackground(t.text.withAlpha(14)),
                    [title = o.title, open, atLeft, t](DrawScope& d) {
                        const auto w = static_cast<float>(d.width());
                        const auto h = static_cast<float>(d.height());
                        d.fillRect(RectF{0.f, 0.f, 1.f, h}, t.border);
                        d.fillRect(RectF{w - 1.f, 0.f, 1.f, h}, t.border);
                        // Toward the content closes it; away from it opens it.
                        const bool pointsRight = open != atLeft;
                        const char* chevron = pointsRight ? "\xE2\x80\xBA" : "\xE2\x80\xB9";
                        const Size cs = d.measureText(chevron, t.titleFont);
                        d.drawText(chevron, t.titleFont, t.textSecondary, (d.width() - cs.w) / 2, 6);
                        if (title.empty()) return;
                        const Size ts = d.measureText(title, t.labelFont);
                        const Point pivot{w / 2.f, 44.f};
                        d.pushTransform(Affine2D::rotate(90.f, pivot));
                        d.drawText(title,
                                   t.labelFont,
                                   t.text,
                                   static_cast<int>(pivot.x),
                                   static_cast<int>(pivot.y - static_cast<float>(ts.h) / 2.f));
                        d.popTransform();
                    });
}

inline Element sidePanelNow(bool open,
                            float shown,
                            std::function<void(bool)> setOpen,
                            SidePanelOptions o,
                            std::function<Element()> content,
                            Modifier m) {
    const Theme& t = currentTheme();
    const bool out = open || shown > 0.f;
    std::vector<Element> children;
    if (out && o.mode == SidePanelMode::Overlay) {
        const auto alpha = static_cast<std::uint8_t>(std::lround(kScrimAlpha * shown));
        children.push_back(Box(Modifier{}
                                   .background(Color{0, 0, 0, alpha})
                                   // not a Tab stop: only the panel and the bar are
                                   .pointerInput([setOpen](const PointerEvent& e) {
                                       if (e.type == PointerEventType::Click) setOpen(false);
                                   })
                                   .onKey([setOpen](const KeyEvent& e) {
                                       if (e.key != Key::Escape) return false;
                                       setOpen(false);
                                       return true;
                                   })));
    }
    if (out) {
        children.push_back(Column(
            Modifier{}.key("side panel").background(t.surface).border(t.border),
            o.title.empty()
                ? Element::none()
                : Row(Modifier{}.fillMaxWidth().padding(12, 8), Text(o.title,
                                                                     {.font = t.labelFont})),
            Box(Modifier{}.fillMaxWidth().weight(1).padding(12, 4, 12, 12),
                Element(std::move(content)))));
    }
    children.push_back(sidePanelBar(o, open, [setOpen, open] { setOpen(!open); }));
    Element e(std::make_unique<SidePanelNode>(m.fillMaxHeight(), std::move(o), open, shown));
    e.children = std::move(children);
    return e;
}

inline Element sidePanel(bool open,
                         std::function<void(bool)> setOpen,
                         SidePanelOptions o,
                         std::function<Element()> content,
                         Modifier m) {
    return Element(std::function<Element()>([open,
                                             setOpen = std::move(setOpen),
                                             o = std::move(o),
                                             content = std::move(content),
                                             m = std::move(m)] {
        const auto shown = animateTo(open ? 1.f : 0.f,
                                     std::chrono::milliseconds{kSidePanelSlideMs},
                                     Easing::Steady);
        return sidePanelNow(open, shown.value(), setOpen, o, content, m);
    }));
}

// Args may be a T& here, for the message of bindSection().
template <typename F, typename... Args>
concept SectionContent = std::is_invocable_r_v<Element, F&, Args&...>;

} // namespace detail

// A panel at the edge of the window that folds into a bar. The bar stays at
// the edge with the title on it; a click on it opens or closes the panel. Put
// it last in a Row for the right edge, first for the left one:
//
//   Row(Modifier{}.fillMaxWidth().fillMaxHeight(),
//       Content(Modifier{}.weight(1)),
//       SidePanel(settingsOpen, {.title = "Settings"}, SettingsForm));
//
// Docked (the default), the open panel takes room from the content. With
// .mode = SidePanelMode::Overlay it opens over the content, which is dimmed;
// a click there or Escape folds it back.
// Content with parameters gets them after it, copied as in Section(fn, args...):
//
//   SidePanel(settingsOpen, {.title = "Settings"}, SettingsForm, units)
template <typename F, typename... Args>
    requires detail::SectionContent<F, Args...>
Element SidePanel(State<bool> open,
                  SidePanelOptions options,
                  Modifier m,
                  F content,
                  Args... args) {
    return detail::sidePanel(
        open.value(),
        [open](bool v) { open = v; },
        std::move(options),
        detail::bindSection(std::move(content), std::move(args)...),
        std::move(m));
}
template <typename F, typename... Args>
    requires detail::SectionContent<F, Args...>
Element SidePanel(State<bool> open, SidePanelOptions options, F content, Args... args) {
    return SidePanel(std::move(open), std::move(options), Modifier{}, std::move(content),
                     std::move(args)...);
}

// The same, for an app that keeps whether it is open: onChange is called with
// the new value, and the panel shows what it is given.
template <typename F, typename... Args>
    requires detail::SectionContent<F, Args...>
Element SidePanel(bool open,
                  std::function<void(bool)> onChange,
                  SidePanelOptions options,
                  Modifier m,
                  F content,
                  Args... args) {
    return detail::sidePanel(open,
                             std::move(onChange),
                             std::move(options),
                             detail::bindSection(std::move(content), std::move(args)...),
                             std::move(m));
}
template <typename F, typename... Args>
    requires detail::SectionContent<F, Args...>
Element SidePanel(bool open, std::function<void(bool)> onChange, SidePanelOptions options,
                  F content, Args... args) {
    return SidePanel(open, std::move(onChange), std::move(options), Modifier{},
                     std::move(content), std::move(args)...);
}

} // namespace v1
} // namespace miune
