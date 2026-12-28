// Miune — expression-tree DSL front-end (no lambdas, no scopes).
//
// The classic API passes a (ComposeScope&) everywhere and wraps content in
// lambdas:
//
//   Column(s, Modifier{}.padding(16), [](ComposeScope& c) {
//       Text(c, "Hello");
//   });
//
// The DSL builds the same tree from plain expressions. Widgets are functions
// returning Element; containers take their children as arguments; sections
// are named functions placed directly in the child list — any zero-argument
// function returning Element is automatically wrapped into its own
// recomposition group. No scope parameter, no content lambda:
//
//   Element TelemetryRow() { ... }          // a section
//
//   Element Screen() {
//       return Column(
//           Modifier{}.fillMaxWidth().padding(16),
//           Text("Hello", Font{"Segoe UI", 24, FontWeight::Bold}, Colors::primary),
//           TelemetryRow,                            // auto recomposition boundary
//           If(show, Details),                        // conditional content
//           For(4, [](int) -> Element { return Text("row"); })  // loops
//       );
//   }
//
//   cfg.root = elementRoot(Screen);
//
// The Element tree is *materialized* into the engine's slot tables by
// materialize(), which reuses the exact same emit / scopedContent /
// section machinery as the classic API — so targeted recomposition,
// watch(), and dependency tracking behave identically. State reads happen
// while the tree is built (inside the owning group's run), so dependencies
// are recorded exactly like before.
//
// Capture rule: Section(fn) and clickable(...) callbacks may capture state
// by value (shared_ptr); capturing enclosing frames by reference is unsafe
// because groups can recompose independently, after the enclosing function
// has returned.

#pragma once

#include <cstddef>
#include <format>
#include <functional>
#include <memory>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "miune/core/composer.hpp"
#include "miune/core/store.hpp"
#include "miune/core/theme.hpp"
#include "miune/core/widgets.hpp"

namespace miune { inline namespace v1 {

// ---------------------------------------------------------------------------
// Element — one piece of UI: a leaf widget, a container with children, a
// deferred section group, or nothing. Move-only; owns its nodes.
// ---------------------------------------------------------------------------
class Element {
public:
    Element() = default;

    // Leaf or container widget (already constructed with a Modifier).
    Element(std::unique_ptr<Node> node) : node_(std::move(node)) {}

    // Deferred section: the callable is run inside its own group when the
    // tree is materialized, creating a recomposition boundary.
    Element(std::function<Element()> fn) : section_{fn.target_type()}, fn_(std::move(fn)) {
        if (const auto* function = fn_.target<Element (*)()>()) {
            section_ = detail::SectionId::of(*function);
        }
    }
    Element(std::function<Element()> fn, const detail::SectionId& section)
        : section_(section), fn_(std::move(fn)) {}

    Element(Element&&) = default;
    Element& operator=(Element&&) = default;
    Element(const Element&) = delete;
    Element& operator=(const Element&) = delete;

    // An empty element: emits nothing. Handy for conditional content:
    //   cond ? Text("yes") : Element::none()
    static Element none() { return Element(); }

    bool isEmpty() const { return !node_ && !fn_; }
    bool isSection() const { return fn_ != nullptr; }

    std::unique_ptr<Node>& node() { return node_; }
    std::function<Element()>& sectionFn() { return fn_; }
    const detail::SectionId& section() const { return section_; }

    std::vector<Element> children;  // children of a container node

private:
    std::unique_ptr<Node> node_;
    detail::SectionId section_;   // of fn_
    std::function<Element()> fn_;
};

// ---------------------------------------------------------------------------
// Leaf widget builders — plain expressions, no scope.
// ---------------------------------------------------------------------------
inline Element Text(std::string_view text, Font font = currentTheme().bodyFont,
                    Color color = currentTheme().text, Modifier m = {}) {
    return Element(std::make_unique<TextNode>(std::move(m), std::string(text),
                                              std::move(font), color));
}

// A text with values in it, as in std::format; a wrong format does not compile:
//
//   Text("{:.1f} °C at {} V", now.celsius, now.volts)
//
// With no values the text is shown as it is, braces too.
template <typename First, typename... Rest>
    requires std::formattable<std::remove_cvref_t<First>, char>
inline Element Text(std::format_string<First, Rest...> text, First&& first, Rest&&... rest) {
    return Text(std::format(text, std::forward<First>(first), std::forward<Rest>(rest)...));
}

// A heading, in the title font of the theme:   Title("Device")
inline Element Title(std::string_view text, Modifier m = {}) {
    return Text(text, currentTheme().titleFont, currentTheme().text, std::move(m));
}
template <typename First, typename... Rest>
    requires std::formattable<std::remove_cvref_t<First>, char>
inline Element Title(std::format_string<First, Rest...> text, First&& first, Rest&&... rest) {
    return Title(std::format(text, std::forward<First>(first), std::forward<Rest>(rest)...));
}

inline Element Button(std::string_view label, Modifier m = {},
                      Color bg = currentTheme().primary,
                      Color fg = currentTheme().onPrimary,
                      Font font = currentTheme().labelFont) {
    return Element(std::make_unique<ButtonNode>(std::move(m), std::string(label),
                                                bg, fg, std::move(font)));
}

// How a button looks: Primary is filled with the theme's primary color, for the
// main action; Secondary is outlined on the surface, for the others; Text is
// only its label, for actions that should not draw the eye.
enum class ButtonStyle { Primary, Secondary, Text };

struct ButtonOptions {
    ButtonStyle style = ButtonStyle::Primary;
    bool selected = false;   // a button that stays on, such as a mode: drawn as Primary
    bool enabled = true;     // false: dimmed, and clicks do nothing
};

// A button with its action:
//
//   Button("Play", [clock] { clock->resume(); })
//   Button("Step", [clock] { clock->step(); }, ButtonStyle::Secondary)
//   Button("Follow ship", [mode] { mode = Mode::follow; },
//          {.style = ButtonStyle::Secondary, .selected = following})
//   Button("Save", save, {.enabled = changed})
inline Element Button(std::string_view label, std::function<void()> onClick,
                      ButtonOptions options = {}, Modifier m = {}) {
    const Theme& t = currentTheme();
    const ButtonStyle look = options.selected ? ButtonStyle::Primary : options.style;
    const Color bg = look == ButtonStyle::Primary     ? t.primary
                     : look == ButtonStyle::Secondary ? t.surface
                                                      : Color{0, 0, 0, 0};
    const Color fg = look == ButtonStyle::Primary     ? t.onPrimary
                     : look == ButtonStyle::Secondary ? t.text
                                                      : t.primary;
    if (options.enabled && onClick) m.clickable(std::move(onClick));
    auto node = std::make_unique<ButtonNode>(std::move(m), std::string(label), bg, fg, t.labelFont);
    if (look == ButtonStyle::Secondary) node->line = t.border;
    node->enabled = options.enabled;
    return Element(std::move(node));
}
inline Element Button(std::string_view label, std::function<void()> onClick, ButtonStyle style,
                      Modifier m = {}) {
    return Button(label, std::move(onClick), ButtonOptions{.style = style}, std::move(m));
}

inline Element Spacer(Modifier m = {}) {
    return Element(std::make_unique<SpacerNode>(std::move(m)));
}

// An area the app draws itself: charts, plots, custom controls. onDraw gets a
// DrawScope whose (0, 0) is the element's top-left corner (inside the padding)
// and which is clipped to the element.
//
//   DrawArea(Modifier{}.fillMaxWidth().height(120), [level](DrawScope& d) {
//       const int h = static_cast<int>(level * d.height());
//       d.fillRect({0, d.height() - h, d.width(), h}, currentTheme().primary);
//   })
//
// It has no size of its own, so give it one through the Modifier. onDraw runs
// on every repaint, after the section has returned: capture by value.
// States and currentTheme() read in it belong to the section that built the
// element, so a write recomposes that section and draws again. Do not write
// state or call watch() or store() in onDraw.
inline Element DrawArea(Modifier m, std::function<void(DrawScope&)> onDraw) {
    return Element(std::make_unique<DrawAreaNode>(std::move(m), std::move(onDraw)));
}

// A bitmap, e.g. from loadPng. Its size is the bitmap's, one pixel per DIP,
// made smaller to fit; a Modifier size scales it, as scale says.
//
//   Image(logo, Modifier{}.size(32, 32))
//   Image(photo, Modifier{}.fillMaxWidth().height(200), ContentScale::Crop)
inline Element Image(Bitmap bitmap, Modifier m = {}, ContentScale scale = ContentScale::Fit) {
    return Element(std::make_unique<ImageNode>(std::move(m), std::move(bitmap), scale));
}

inline Element Switch(bool on, Modifier m = {},
                      Color onColor = currentTheme().primary,
                      Color offColor = currentTheme().trackOff,
                      Color knobColor = currentTheme().onPrimary) {
    return Element(std::make_unique<SwitchNode>(std::move(m), on,
                                                onColor, offColor, knobColor));
}

// Single-line text input, controlled by a State<std::string>. Clicking
// focuses it and places the caret; typing / backspace / delete / arrow /
// home / end edit the text and write the State. The section that built the
// field is subscribed to the value, so edits recompose it.
inline Element TextField(State<std::string> value, Modifier m = {}) {
    return Element(std::make_unique<TextFieldNode>(std::move(m),
                                                   std::move(value)));
}

// Multi-line text input: word-wraps to the content width, scrolls vertically,
// and supports Enter / Up-Down / line-aware Home-End plus the same editing,
// selection, and State-controlled model as TextField.
inline Element TextArea(State<std::string> value, Modifier m = {}) {
    return Element(std::make_unique<TextAreaNode>(std::move(m),
                                                  std::move(value)));
}

// A horizontal value slider controlled by a State<float> in [min, max]:
// click/drag the track to set it, arrows nudge by one step, Home/End jump to
// the ends. steps > 0 snaps to (steps + 2) evenly spaced positions.
inline Element Slider(State<float> value, Modifier m = {},
                      float min = 0.f, float max = 1.f, int steps = 0) {
    return Element(std::make_unique<SliderNode>(std::move(m), std::move(value),
                                                min, max, steps));
}

// ---------------------------------------------------------------------------
// Container builders — children are plain arguments (or a moved vector for
// loops). An explicit Modifier is required so the overloads never collide.
// ---------------------------------------------------------------------------
namespace detail {
// True when T is a zero-argument callable whose result converts to Element
// and T itself is not an Element — i.e. a section that should be
// deferred into its own recomposition group.
template <typename T>
struct isSectionCallable {
private:
    template <typename U>
    static auto probe(int) -> decltype(std::declval<U&>()(), std::true_type{});
    template <typename>
    static std::false_type probe(...);
public:
    static constexpr bool value =
        !std::is_convertible<T, Element>::value &&
        decltype(probe<T>(0))::value;
};

// Convert a single child into an appendable item: an Element moves in, a
// zero-argument function returning Element becomes a deferred section
// (so bare section names work, `TelemetryRow,` == `Section(TelemetryRow)`),
// and a vector of Elements (e.g. from For/ForEach) passes through to be
// flattened by appendChildren.
//
//   Column(Modifier{}.padding(16),
//          Text("Hello"),
//          TelemetryRow,     // == Section(TelemetryRow)
//          For(4, ...),      // expands into several children
//          CounterCard)
inline Element asElement(Element&& e) { return std::move(e); }
inline Element asElement(const Element&) = delete;  // Elements are move-only
inline std::vector<Element> asElement(std::vector<Element>&& v) { return std::move(v); }

template <typename F,
          typename std::enable_if<
              isSectionCallable<typename std::decay<F>::type>::value, int>::type = 0>
inline Element asElement(F&& f) {
    return Element(std::function<Element()>(std::forward<F>(f)));
}

template <typename Branch>
constexpr void checkBranch() {
    static_assert(isSectionCallable<std::decay_t<Branch>>::value,
                  "miune: If takes functions, so that only the branch it shows is built. Give the "
                  "name of a section, or a lambda: If(ready, [] { return Text(\"Ready\"); }).");
}

// True when First is a Modifier or a ComposeScope — keeps the children-only
// container forms below from colliding with the Modifier forms, or with the
// classic API's Column(s, ...) / Row(s, ...) / Box(s, ...) (ComposeScope&
// first argument), so both front-ends can coexist in one TU.
template <typename T>
struct isContainerFirstArg {
    static constexpr bool value =
        std::is_same<typename std::decay<T>::type, Modifier>::value ||
        std::is_same<typename std::decay<T>::type, ComposeScope>::value;
};

// Append one already-converted child: an Element, or a vector of Elements
// (flattened).
inline void appendItem(std::vector<Element>& out, Element&& e) {
    out.emplace_back(std::move(e));
}
inline void appendItem(std::vector<Element>& out, std::vector<Element>&& v) {
    for (auto& e : v) out.emplace_back(std::move(e));
}

// Append any number of already-converted children (Elements or vectors).
inline void appendChildren(std::vector<Element>&) {}
template <typename Head, typename... Tail>
inline void appendChildren(std::vector<Element>& out, Head&& head, Tail&&... tail) {
    appendItem(out, std::forward<Head>(head));
    appendChildren(out, std::forward<Tail>(tail)...);
}
} // namespace detail

template <typename... Children>
inline Element Column(Modifier m, Children&&... children) {
    Element e(std::make_unique<ColumnNode>(std::move(m)));
    detail::appendChildren(e.children,
                           detail::asElement(std::forward<Children>(children))...);
    return e;
}
inline Element Column(Modifier m, std::vector<Element>&& children) {
    Element e(std::make_unique<ColumnNode>(std::move(m)));
    e.children = std::move(children);
    return e;
}
// Children-only form: Column(Text(...), Text(...)) — requires the first
// argument NOT to be a Modifier or ComposeScope, so it never collides with
// the forms above or the classic API's Column(s, ...).
template <typename First, typename... Rest,
          typename std::enable_if<!detail::isContainerFirstArg<First>::value, int>::type = 0>
inline Element Column(First&& first, Rest&&... rest) {
    return Column(Modifier{}, std::forward<First>(first), std::forward<Rest>(rest)...);
}

template <typename... Children>
inline Element Row(Modifier m, Children&&... children) {
    Element e(std::make_unique<RowNode>(std::move(m)));
    detail::appendChildren(e.children,
                           detail::asElement(std::forward<Children>(children))...);
    return e;
}
inline Element Row(Modifier m, std::vector<Element>&& children) {
    Element e(std::make_unique<RowNode>(std::move(m)));
    e.children = std::move(children);
    return e;
}
template <typename First, typename... Rest,
          typename std::enable_if<!detail::isContainerFirstArg<First>::value, int>::type = 0>
inline Element Row(First&& first, Rest&&... rest) {
    return Row(Modifier{}, std::forward<First>(first), std::forward<Rest>(rest)...);
}

template <typename... Children>
inline Element Box(Modifier m, Children&&... children) {
    Element e(std::make_unique<BoxNode>(std::move(m)));
    detail::appendChildren(e.children,
                           detail::asElement(std::forward<Children>(children))...);
    return e;
}
inline Element Box(Modifier m, std::vector<Element>&& children) {
    Element e(std::make_unique<BoxNode>(std::move(m)));
    e.children = std::move(children);
    return e;
}
template <typename First, typename... Rest,
          typename std::enable_if<!detail::isContainerFirstArg<First>::value, int>::type = 0>
inline Element Box(First&& first, Rest&&... rest) {
    return Box(Modifier{}, std::forward<First>(first), std::forward<Rest>(rest)...);
}

// A vertically scrollable viewport: children are laid out with unbounded
// height, clipped to the viewport, and scrolled with the mouse wheel (the
// scrollbar appears when the content overflows). Give it a bounded height —
// Modifier{}.height(200) or .fillMaxHeight() — otherwise it sizes to its
// content and there is nothing to scroll.
template <typename... Children>
inline Element ScrollColumn(Modifier m, Children&&... children) {
    Element e(std::make_unique<ScrollColumnNode>(std::move(m)));
    detail::appendChildren(e.children,
                           detail::asElement(std::forward<Children>(children))...);
    return e;
}
inline Element ScrollColumn(Modifier m, std::vector<Element>&& children) {
    Element e(std::make_unique<ScrollColumnNode>(std::move(m)));
    e.children = std::move(children);
    return e;
}
template <typename First, typename... Rest,
          typename std::enable_if<!detail::isContainerFirstArg<First>::value, int>::type = 0>
inline Element ScrollColumn(First&& first, Rest&&... rest) {
    return ScrollColumn(Modifier{}, std::forward<First>(first), std::forward<Rest>(rest)...);
}

// A horizontally scrollable viewport: children are laid out with unbounded
// width, clipped to the viewport, and scrolled with the horizontal wheel
// (WM_MOUSEHWHEEL) or Shift+wheel. Give it a bounded width —
// Modifier{}.width(200) or .fillMaxWidth() — otherwise it sizes to its
// content and there is nothing to scroll.
template <typename... Children>
inline Element ScrollRow(Modifier m, Children&&... children) {
    Element e(std::make_unique<ScrollRowNode>(std::move(m)));
    detail::appendChildren(e.children,
                           detail::asElement(std::forward<Children>(children))...);
    return e;
}
inline Element ScrollRow(Modifier m, std::vector<Element>&& children) {
    Element e(std::make_unique<ScrollRowNode>(std::move(m)));
    e.children = std::move(children);
    return e;
}
template <typename First, typename... Rest,
          typename std::enable_if<!detail::isContainerFirstArg<First>::value, int>::type = 0>
inline Element ScrollRow(First&& first, Rest&&... rest) {
    return ScrollRow(Modifier{}, std::forward<First>(first), std::forward<Rest>(rest)...);
}

// A LAZY scrollable list of fixed-height items: only the visible window
// (plus a small buffer) is composed, and item nodes are recycled as the list
// scrolls (each item carries a stable key). The scroll offset is observable
// state kept by this call site, so scrolling recomposes just the list
// window. The factory takes the item index and returns an Element sized to
// itemHeight (e.g. a Box with .height(itemHeight) or content that fits).
// Build inside a section (like WithTheme).
namespace detail {
// Forward declaration — materialize() converts an Element tree into slot
// entries. The LazyColumn factory wrappers emit each item through it so the
// item's CHILDREN are preserved (an item reduced to a bare node would draw
// nothing).
inline void materialize(ComposeScope& s, Element& e);
}
// Call is another type for each call in the code, as in store().
template <typename Call = decltype([] {}), typename F>
inline Element LazyColumn(Modifier m, int itemCount, int itemHeight, F&& factory) {
    const auto scroll = store<State<int>, Call>(mutableStateOf(0));
    auto w = std::make_shared<LazyColumnNode::Window>();
    w->itemCount = itemCount;
    w->itemHeight = itemHeight;
    w->factory = [factory = std::forward<F>(factory)](ComposeScope& is, int i) {
        Element e = factory(i);
        if (!e.isEmpty() && e.node())
            e.node()->key = "lazy-" + std::to_string(i);
        detail::materialize(is, e);
    };
    return Element(
        std::make_unique<LazyColumnNode>(std::move(m), std::move(w), scroll));
}

// Lazy list (classic API): the factory takes an item index and returns an
// Element sized to itemHeight. Only the visible window is composed and item
// nodes are recycled as the list scrolls. (Defined here, not in widgets.hpp,
// because it needs Element.)
template <typename Call = decltype([] {}), typename F>
inline void LazyColumn(ComposeScope& s, const Modifier& m, int itemCount,
                       int itemHeight, F&& factory) {
    const auto scroll = store<State<int>, Call>(mutableStateOf(0));
    auto w = std::make_shared<LazyColumnNode::Window>();
    w->itemCount = itemCount;
    w->itemHeight = itemHeight;
    w->factory = [factory = std::forward<F>(factory)](ComposeScope& is, int i) {
        Element e = factory(i);
        if (!e.isEmpty() && e.node())
            e.node()->key = "lazy-" + std::to_string(i);
        detail::materialize(is, e);
    };
    auto& n = s.emit<LazyColumnNode>(m, std::move(w), scroll);
    s.scopedContent(n, [w, scroll](ComposeScope& is) {
        LazyColumnNode::windowItems(is, w, scroll);
    });
}

// ---------------------------------------------------------------------------
// If - content that is there only sometimes. Each branch is a section, given as its
// function, and only the one that is shown is built. So a branch may use what exists
// only when the condition holds:
//
//   If(ship != nullptr, [ship] { return Text(ship->name); })   // show or hide
//   If(connected, LiveData, ConnectButton)                     // one or the other
//
// A branch runs after the function around it has returned: capture by value.
// ---------------------------------------------------------------------------
template <typename Then, typename Else>
inline Element If(bool condition, Then&& then, Else&& otherwise) {
    detail::checkBranch<Then>();
    detail::checkBranch<Else>();
    return condition ? detail::asElement(std::forward<Then>(then))
                     : detail::asElement(std::forward<Else>(otherwise));
}
template <typename Then>
inline Element If(bool condition, Then&& then) {
    detail::checkBranch<Then>();
    return condition ? detail::asElement(std::forward<Then>(then)) : Element::none();
}

// ---------------------------------------------------------------------------
// For / ForEach — build a list of children from a count or a range. The
// result is a vector that flattens into the container, so loops read inline:
//
//   Column(Modifier{}.fillMaxWidth(),
//          For(4, [](int i) -> Element { return Text(...); }),
//          ForEach(names, [](const std::string& n) -> Element { ... }))
// ---------------------------------------------------------------------------
template <typename F>
inline std::vector<Element> For(int count, F&& factory) {
    std::vector<Element> out;
    out.reserve(static_cast<size_t>(count > 0 ? count : 0));
    for (int i = 0; i < count; ++i) out.push_back(factory(i));
    return out;
}

template <typename Range, typename F>
inline std::vector<Element> ForEach(Range&& range, F&& factory) {
    std::vector<Element> out;
    for (auto& item : range) out.push_back(factory(item));
    return out;
}

namespace detail {
// C++11-safe index sequence (unpacks Section(fn, args...) arguments).
template <std::size_t... Is>
struct index_seq {};
template <std::size_t N, std::size_t... Is>
struct make_index_seq : make_index_seq<N - 1, N - 1, Is...> {};
template <std::size_t... Is>
struct make_index_seq<0, Is...> {
    using type = index_seq<Is...>;
};

template <typename Tuple, typename F, std::size_t... Is>
inline Element callWithArgs(Tuple& args, F& fn, index_seq<Is...>) {
    return fn(std::get<Is>(args)...);
}
} // namespace detail

// ---------------------------------------------------------------------------
// Section — explicit recomposition boundary. Usually unnecessary: a
// zero-argument function returning Element placed in a child list is
// auto-wrapped the same way (so `TelemetryRow,` == `Section(TelemetryRow)`).
// Keep it for conditional sections, where both ternary branches must be
// Element:
//
//   show ? Section(Details) : Element::none()
//
// For sections that take state (or any arguments), use the argument form —
// fn and its args are captured by value (State handles are cheap copies that
// share the same storage) and the call is deferred into its own group:
//
//   Section(TelemetryRow, passes, groups, nodes)
// ---------------------------------------------------------------------------
template <typename F>
inline Element Section(F&& fn) {
    static_assert(std::is_convertible<decltype(std::declval<F&>()()), Element>::value,
                  "Section(fn): fn must be callable with no arguments and "
                  "return Element");
    return Element(std::function<Element()>(std::forward<F>(fn)));
}

template <typename F, typename... Args>
inline Element Section(F&& fn, Args&&... args) {
    static_assert(
        std::is_convertible<
            decltype(std::declval<F&>()(std::declval<Args&>()...)), Element>::value,
        "Section(fn, args...): fn must return Element");
    static_assert(std::is_invocable_v<F&, const std::decay_t<Args>&...>,
                  "miune: a section gets its own copy of each argument, so a change through T& "
                  "would be lost. Take the argument by value or as const T&. To change something "
                  "of the caller, pass a State.");
    const auto section = detail::SectionId::of<std::decay_t<F>>(fn);
    return Element(std::function<Element()>(
        [fn = std::forward<F>(fn),
         args = std::make_tuple(std::forward<Args>(args)...)]() mutable {
            return detail::callWithArgs(
                args, fn,
                typename detail::make_index_seq<sizeof...(Args)>::type{});
        }), section);
}

// ---------------------------------------------------------------------------
// Materialization — converts an Element tree into engine slot entries.
// Internal; elementRoot() is the entry point you normally use.
// ---------------------------------------------------------------------------
namespace detail {

inline void materialize(ComposeScope& s, Element& e);

inline void materializeChildren(ComposeScope& s, std::vector<Element>& children) {
    for (auto& child : children) materialize(s, child);
}

inline void materialize(ComposeScope& s, Element& e) {
    if (e.isEmpty()) {
        s.leaveEmpty();
        return;
    }
    if (e.isSection()) {
        // Recomposition boundary: run fn inside its own group.
        auto fn = std::move(e.sectionFn());
        s.section([fn = std::move(fn)](ComposeScope& is) {
            Element inner = fn();
            materialize(is, inner);
        }, e.section());
        return;
    }
    Node* node = s.adopt(std::move(e.node()));  // ownership moves into the slot table
    if (node->kind == NodeKind::LazyColumn) {
        // Lazy list: the content group composes ONLY the visible window from
        // the shared Window + the observable scroll State. Reading the State
        // inside the group subscribes exactly this window to scroll changes.
        auto* ln = static_cast<LazyColumnNode*>(node);
        auto w = ln->window;
        auto scroll = ln->scroll;   // State copy — shares storage
        s.scopedContent(*node, [w, scroll](ComposeScope& is) mutable {
            LazyColumnNode::windowItems(is, w, scroll);
        });
        return;
    }
    if (node->kind == NodeKind::Column || node->kind == NodeKind::Row ||
        node->kind == NodeKind::Box || node->kind == NodeKind::Theme ||
        node->kind == NodeKind::ScrollColumn ||
        node->kind == NodeKind::ScrollRow || node->kind == NodeKind::Grid ||
        node->kind == NodeKind::SidePanel) {
        // The engine stores content lambdas in std::function, so they must be
        // copyable — keep the (move-only) children behind a shared_ptr.
        auto children = std::make_shared<std::vector<Element>>(std::move(e.children));
        if (node->kind == NodeKind::Theme) {
            // ThemeNode: push the theme for the WHOLE subtree materialization,
            // so deferred sections at any depth resolve currentTheme(). The
            // content group's fn is stored in a std::function that outlives
            // this pass, and reconciliation may destroy the fresh node — so
            // capture a State COPY (shares storage with the theme, never
            // dangles), NOT the ThemeNode* itself.
            State<Theme> ts = static_cast<ThemeNode*>(node)->themeState;
            s.scopedContent(*node, [ts, children](ComposeScope& is) mutable {
                detail::ThemeGuard guard(ts);
                materializeChildren(is, *children);
            });
        } else {
            s.scopedContent(*node, [children](ComposeScope& is) mutable {
                materializeChildren(is, *children);
            });
        }
    }
}

} // namespace detail

// Adapts a root section `Element F()` to the engine's RootFn. Pass it as
// AppConfig::root:
//
//   cfg.root = elementRoot(MainScreen);
template <typename F>
inline Composer::RootFn elementRoot(F&& rootFn) {
    // mutable: the root fn may write captured State handles, which requires a
    // non-const call operator.
    return [fn = std::forward<F>(rootFn)](ComposeScope& s) mutable {
        Element e = fn();
        detail::materialize(s, e);
    };
}

// Argument form — defers the whole root call into the composition, so main()
// needs no lambda wrapper:
//
//   cfg.root = elementRoot(MainScreen, passes, groups, nodes, progress);
//
// fn and its args are captured by value (State handles are cheap copies that
// share the same storage).
template <typename F, typename... Args>
inline Composer::RootFn elementRoot(F&& rootFn, Args&&... args) {
    static_assert(
        std::is_convertible<
            decltype(std::declval<F&>()(std::declval<Args&>()...)), Element>::value,
        "elementRoot(fn, args...): fn must return Element");
    return [fn = std::forward<F>(rootFn),
            args = std::make_tuple(std::forward<Args>(args)...)](ComposeScope& s) mutable {
        Element e = detail::callWithArgs(
            args, fn, typename detail::make_index_seq<sizeof...(Args)>::type{});
        detail::materialize(s, e);
    };
}

// Element form — adapts a pre-built or already-deferred Element as the root:
//
//   cfg.root = elementRoot(MainScreen());           // pre-built tree
//   cfg.root = elementRoot(Section(MainScreen)); // deferred group
//
// A deferred element (function name / Section) is re-run each pass so the
// root group can recompose; a pre-built tree runs once — its dynamic content
// lives in deferred child groups, so the root itself never recomposes.
inline Composer::RootFn elementRoot(Element root) {
    if (root.isSection()) {
        auto fn = std::move(root.sectionFn());
        return [fn = std::move(fn)](ComposeScope& s) {
            Element e = fn();
            detail::materialize(s, e);
        };
    }
    auto sp = std::make_shared<Element>(std::move(root));
    return [sp](ComposeScope& s) { detail::materialize(s, *sp); };
}

// ---------------------------------------------------------------------------
// WithTheme — establishes a color scheme + typography for a subtree.
//
//   WithTheme(Theme::Dark(),
//            CounterCard, ProgressCard)   // sections pick up the theme
//
// Emits a ThemeNode whose materialization keeps the theme active for the whole
// subtree, so deferred sections at ANY depth resolve currentTheme(). Changing
// the theme value (e.g. from a dark-mode toggle) recomposes the groups that
// read themed defaults. Pre-built (non-deferred) Elements are not re-themed —
// put theme-dependent content in sections.
// ---------------------------------------------------------------------------
template <typename Call = decltype([] {}), typename... Children>
inline Element WithTheme(const Theme& t, Children&&... children) {
    std::vector<Element> kids;
    detail::appendChildren(kids,
                           detail::asElement(std::forward<Children>(children))...);

    // Stable, observable theme storage for this call site, kept in the
    // enclosing group. Update it when the requested theme changes — the write
    // notifies every group that read themed defaults.
    const auto kept = store<State<Theme>, Call>(mutableStateOf(t));
    if (kept.get() != t) kept = t;

    Element e(std::make_unique<ThemeNode>(kept));  // shares storage
    e.children = std::move(kids);
    return e;
}

} // namespace v1
} // namespace miune
