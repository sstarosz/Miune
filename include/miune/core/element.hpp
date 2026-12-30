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
//           Text("Hello",
//                {.font = Font{"Segoe UI", 24, FontWeight::Bold}, .color = Colors::primary}),
//           TelemetryRow,                            // auto recomposition boundary
//           If(show, Spacer(Modifier{}.size(0, 8))),  // conditional content
//           For(4, [](int) -> Element { return Text("row"); })  // loops
//       );
//   }
//
//   App({}, elementRoot(Screen))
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

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

#include "miune/core/composer.hpp"
#include "miune/core/keep.hpp"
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

    bool isEmpty() const { return !node_ && !fn_ && children.empty(); }
    bool isSection() const { return fn_ != nullptr; }
    bool isList() const { return !node_ && !fn_ && !children.empty(); }

    std::unique_ptr<Node>& node() { return node_; }
    std::function<Element()>& sectionFn() { return fn_; }
    const detail::SectionId& section() const { return section_; }

    std::vector<Element> children;  // of a container node, or the rows of a list

private:
    std::unique_ptr<Node> node_;
    detail::SectionId section_;   // of fn_
    std::function<Element()> fn_;
};

namespace detail {
// What Section() returns: an Element that is built later, in its own group. The
// type tells it apart from a finished one where that matters (WithTheme).
class SectionElement : public Element {
public:
    using Element::Element;
};
} // namespace detail

// ---------------------------------------------------------------------------
// Leaf widget builders — plain expressions, no scope.
// ---------------------------------------------------------------------------

// How a text looks. What is left out comes from the theme.
struct TextOptions {
    Font font = currentTheme().bodyFont;
    Color color = currentTheme().text;
    TextAlign align = TextAlign::Start;           // of each line; fillMaxWidth() gives room
    std::optional<int> maxLines = std::nullopt;   // then "…"; none: as many as it takes
};

// Text. It wraps where the width is limited, as in a Column or a full Row:
//
//   Text("Connected")
//   Text("Too hot", {.color = Colors::danger})
//   Text(file.name, {.maxLines = 1}, Modifier{}.weight(1))
inline Element Text(std::string_view text, TextOptions options = {}, Modifier m = {}) {
    auto node = std::make_unique<TextNode>(std::move(m), std::string(text),
                                           std::move(options.font), options.color);
    node->align = options.align;
    node->maxLines = options.maxLines;
    return Element(std::move(node));
}

// Text("Name", Modifier{}.width(80)). A template, so that Text("Name", {...})
// always means TextOptions.
template <std::same_as<Modifier> M>
inline Element Text(std::string_view text, M m) {
    return Text(text, TextOptions{}, std::move(m));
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
    return Text(text, {.font = currentTheme().titleFont}, std::move(m));
}
template <typename First, typename... Rest>
    requires std::formattable<std::remove_cvref_t<First>, char>
inline Element Title(std::format_string<First, Rest...> text, First&& first, Rest&&... rest) {
    return Title(std::format(text, std::forward<First>(first), std::forward<Rest>(rest)...));
}

// A label that the Modifier makes clickable.
inline Element Button(std::string_view label, Modifier m = {}) {
    const Theme& t = currentTheme();
    return Element(std::make_unique<ButtonNode>(std::move(m), std::string(label), t.primary,
                                                t.onPrimary, t.labelFont));
}

// How a button looks: Primary is filled with the theme's primary color, for the
// main action; Secondary is outlined on the surface, for the others; Text is
// only its label, for actions that should not draw the eye; Danger is filled
// with the danger color, for an action that throws something away.
enum class ButtonStyle { Primary, Secondary, Text, Danger };

struct ButtonOptions {
    ButtonStyle style = ButtonStyle::Primary;
    bool selected = false;   // a button that stays on, such as a mode: drawn as Primary
    bool enabled = true;     // false: dimmed, and clicks do nothing
};

namespace detail {
// A ButtonNode, or a kind of it, with the colors of its style.
template <std::derived_from<ButtonNode> NodeType>
std::unique_ptr<NodeType> styledButton(std::string_view label, ButtonOptions options, Modifier m) {
    const Theme t = currentTheme();
    const ButtonStyle look = options.selected ? ButtonStyle::Primary : options.style;
    const Color bg = look == ButtonStyle::Primary     ? t.primary
                     : look == ButtonStyle::Danger    ? t.danger
                     : look == ButtonStyle::Secondary ? t.surface
                                                      : Color{0, 0, 0, 0};
    const Color fg = look == ButtonStyle::Primary || look == ButtonStyle::Danger ? t.onPrimary
                     : look == ButtonStyle::Secondary                            ? t.text
                                                                                 : t.primary;
    auto node = std::make_unique<NodeType>(std::move(m), std::string(label), bg, fg, t.labelFont);
    if (look == ButtonStyle::Secondary) {
        node->line = t.border;
    }
    node->enabled = options.enabled;
    return node;
}
} // namespace detail

// A button with its action:
//
//   Button("Play", [clock] { clock->resume(); })
//   Button("Step", [clock] { clock->step(); }, ButtonStyle::Secondary)
//   Button("Follow ship", [mode] { mode = Mode::follow; },
//          {.style = ButtonStyle::Secondary, .selected = following})
//   Button("Save", save, {.enabled = changed})
inline Element Button(std::string_view label, std::function<void()> onClick,
                      ButtonOptions options = {}, Modifier m = {}) {
    if (options.enabled && onClick) m.clickable(std::move(onClick));
    return Element(detail::styledButton<ButtonNode>(label, options, std::move(m)));
}
inline Element Button(std::string_view label, std::function<void()> onClick, ButtonStyle style,
                      Modifier m = {}) {
    return Button(label, std::move(onClick), ButtonOptions{.style = style}, std::move(m));
}
template <std::same_as<Modifier> M>
inline Element Button(std::string_view label, std::function<void()> onClick, M m) {
    return Button(label, std::move(onClick), ButtonOptions{}, std::move(m));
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
// state or call watch() or keep() in onDraw.
inline Element DrawArea(Modifier m, std::function<void(DrawScope&)> onDraw) {
    return Element(std::make_unique<DrawAreaNode>(std::move(m), std::move(onDraw)));
}

// A bitmap, e.g. from loadPng. Its size is the bitmap's, one pixel per DIP,
// made smaller to fit; a Modifier size scales it, as scale says.
//
//   Image(logo, Modifier{}.size(32, 32))
//   Image(photo, ContentScale::Crop, Modifier{}.fillMaxWidth().height(200))
inline Element Image(Bitmap bitmap, ContentScale scale = ContentScale::Fit, Modifier m = {}) {
    return Element(std::make_unique<ImageNode>(std::move(m), std::move(bitmap), scale));
}
inline Element Image(Bitmap bitmap, Modifier m) {
    return Image(std::move(bitmap), ContentScale::Fit, std::move(m));
}

struct SwitchOptions {
    bool enabled = true; // false: dimmed, and clicks do nothing
};

// A switch for a setting that takes effect at once. A click, or Space while it
// has focus, flips it. A State is read and written:
//
//   Switch(darkMode)
//   Switch(smoothing, {.enabled = hasData})
//
// A value that the app keeps elsewhere comes with what to do on a change:
//
//   Switch(engine.running(), [](bool on) { send(RunEngine{on}); })
//
// A bool alone does not compile: nothing would flip it.
inline Element Switch(bool on,
                      std::function<void(bool)> onChange,
                      SwitchOptions options = {},
                      Modifier m = {}) {
    if (options.enabled && onChange) {
        m.clickable([onChange = std::move(onChange), on] { onChange(!on); });
    } else {
        m.clickable_.reset();
    }
    const Theme& theme = currentTheme();
    auto node = std::make_unique<SwitchNode>(
        std::move(m), on, theme.primary, theme.trackOff, theme.onPrimary);
    node->enabled = options.enabled;
    return Element(std::move(node));
}
inline Element Switch(State<bool> on, SwitchOptions options = {}, Modifier m = {}) {
    // The value at the click, not the one shown: two clicks can come before the next frame.
    return Switch(on.value(), [on](bool) { on.set(!on.value()); }, options, std::move(m));
}
Element Switch(bool on, std::nullptr_t, SwitchOptions = {}, Modifier = {}) = delete;
template <std::same_as<Modifier> M>
inline Element Switch(State<bool> on, M m) {
    return Switch(std::move(on), SwitchOptions{}, std::move(m));
}
template <std::same_as<Modifier> M>
inline Element Switch(bool on, std::function<void(bool)> onChange, M m) {
    return Switch(on, std::move(onChange), SwitchOptions{}, std::move(m));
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

// A number set by dragging a thumb along a track. A click on the track jumps
// there, arrows go to the next stop, Home and End to the ends. It is as wide as
// its Modifier says. A State<float> or State<double> is read and written:
//
//   Slider(volume)                                       // 0 to 1
//   Slider(speed, {.min = 0.5, .max = 4, .step = 0.5})   // stops at 0.5, 1, ... 4
//   Slider(speed, {.max = 4, .enabled = hasData})        // dimmed while there is no data
//
// A value that the app keeps elsewhere comes with what to do on a change:
//
//   Slider(engine.power(), [](double power) { send(SetPower{power}); }, {.max = 100})
inline Element Slider(double value,
                      std::function<void(double)> onChange,
                      SliderOptions options = {},
                      Modifier m = {}) {
    return Element(std::make_unique<SliderNode>(
        std::move(m), [value] { return value; }, std::move(onChange), options));
}
template <std::floating_point Number>
inline Element Slider(State<Number> value, SliderOptions options = {}, Modifier m = {}) {
    return Element(std::make_unique<SliderNode>(
        std::move(m),
        [value]() -> double { return value.value(); },
        [value](double changed) {
            const auto rounded = static_cast<Number>(changed);
            if (rounded != value.value()) value.set(rounded);
        },
        options));
}
Element Slider(double value, std::nullptr_t, SliderOptions = {}, Modifier = {}) = delete;
template <std::floating_point Number, std::same_as<Modifier> M>
inline Element Slider(State<Number> value, M m) {
    return Slider(std::move(value), SliderOptions{}, std::move(m));
}
template <std::same_as<Modifier> M>
inline Element Slider(double value, std::function<void(double)> onChange, M m) {
    return Slider(value, std::move(onChange), SliderOptions{}, std::move(m));
}

// ---------------------------------------------------------------------------
// Container builders — children are plain arguments (or a moved vector for
// loops). An explicit Modifier is required so the overloads never collide.
// ---------------------------------------------------------------------------
// How a Row or a Column lays out its children: `spacing` between one and the
// next, none before the first or after the last. A child that shows nothing,
// such as an If that is false, has no spacing either.
//
//   Column({.spacing = 8}, Text("Name"), TextField(name), Text("Hello"))
//   Row({.spacing = 8}, Modifier{}.padding(16), Button("Play", play), Button("Stop", stop))
struct StackOptions {
    int spacing = 0;
};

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
// (so bare section names work, `TelemetryRow,` == `Section(TelemetryRow)`).
//
//   Column(Modifier{}.padding(16),
//          Text("Hello"),
//          TelemetryRow,     // == Section(TelemetryRow)
//          For(4, ...),      // expands into several children
//          CounterCard)
inline Element asElement(Element&& e) { return std::move(e); }
inline Element asElement(const Element&) = delete;  // Elements are move-only

template <typename V>
    requires std::same_as<std::remove_cvref_t<V>, Modifier>
Element asElement(V&&) {
    static_assert(sizeof(V) == 0,
                  "miune: the Modifier of a container goes before its children: "
                  "Column(Modifier{}.padding(16), Text(...)).");
    return Element::none();
}

template <typename V>
    requires std::same_as<std::remove_cvref_t<V>, std::vector<Element>>
Element asElement(V&&) {
    static_assert(sizeof(V) == 0,
                  "miune: a container does not take a vector of elements. Write the list as "
                  "ForEach(items, keyedBy(&Item::id), ItemRow).");
    return Element::none();
}

template <typename F,
          typename std::enable_if<
              isSectionCallable<typename std::decay<F>::type>::value, int>::type = 0>
inline Element asElement(F&& f) {
    return Element(std::function<Element()>(std::forward<F>(f)));
}

// A section, or a function that builds one: not a finished Element.
template <typename T>
concept BuiltLater = std::same_as<std::remove_cvref_t<T>, SectionElement> ||
                     std::is_invocable_r_v<Element, std::decay_t<T>&>;

// True when First is a Modifier, StackOptions or a ComposeScope — keeps the children-only
// container forms below from colliding with the Modifier forms, or with the
// classic API's Column(s, ...) / Row(s, ...) / Box(s, ...) (ComposeScope&
// first argument), so both front-ends can coexist in one TU.
template <typename T>
struct isContainerFirstArg {
    static constexpr bool value =
        std::is_same<typename std::decay<T>::type, Modifier>::value ||
        std::is_same<typename std::decay<T>::type, StackOptions>::value ||
        std::is_same<typename std::decay<T>::type, ComposeScope>::value;
};

// Appends any number of already-converted children.
template <std::same_as<Element>... Children>
void appendChildren(std::vector<Element>& out, Children&&... children) {
    out.reserve(out.size() + sizeof...(children));
    (out.push_back(std::move(children)), ...);
}
} // namespace detail

template <typename... Children>
inline Element Column(Modifier m, Children&&... children) {
    Element e(std::make_unique<ColumnNode>(std::move(m)));
    detail::appendChildren(e.children,
                           detail::asElement(std::forward<Children>(children))...);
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
inline Element Column(StackOptions options, Modifier m, Children&&... children) {
    Element e(std::make_unique<ColumnNode>(std::move(m), std::max(0, options.spacing)));
    detail::appendChildren(e.children,
                           detail::asElement(std::forward<Children>(children))...);
    return e;
}
template <typename First, typename... Rest>
    requires(!std::same_as<std::decay_t<First>, Modifier>)
inline Element Column(StackOptions options, First&& first, Rest&&... rest) {
    return Column(options, Modifier{}, std::forward<First>(first), std::forward<Rest>(rest)...);
}

template <typename... Children>
inline Element Row(Modifier m, Children&&... children) {
    Element e(std::make_unique<RowNode>(std::move(m)));
    detail::appendChildren(e.children,
                           detail::asElement(std::forward<Children>(children))...);
    return e;
}
template <typename First, typename... Rest,
          typename std::enable_if<!detail::isContainerFirstArg<First>::value, int>::type = 0>
inline Element Row(First&& first, Rest&&... rest) {
    return Row(Modifier{}, std::forward<First>(first), std::forward<Rest>(rest)...);
}
template <typename... Children>
inline Element Row(StackOptions options, Modifier m, Children&&... children) {
    Element e(std::make_unique<RowNode>(std::move(m), std::max(0, options.spacing)));
    detail::appendChildren(e.children,
                           detail::asElement(std::forward<Children>(children))...);
    return e;
}
template <typename First, typename... Rest>
    requires(!std::same_as<std::decay_t<First>, Modifier>)
inline Element Row(StackOptions options, First&& first, Rest&&... rest) {
    return Row(options, Modifier{}, std::forward<First>(first), std::forward<Rest>(rest)...);
}

template <typename... Children>
inline Element Box(Modifier m, Children&&... children) {
    Element e(std::make_unique<BoxNode>(std::move(m)));
    detail::appendChildren(e.children,
                           detail::asElement(std::forward<Children>(children))...);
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

// Item i as exactly one node, whose place in the list follows from its number:
// one that is nothing, or a section function, goes in a Box.
inline Element lazyItem(Element item, int i) {
    if (item.isEmpty() || !item.node()) {
        item = Box(Modifier{}.fillMaxWidth(), std::move(item));
    }
    item.node()->key = "lazy-" + std::to_string(i);
    return item;
}
} // namespace detail
// Call is another type for each call in the code, which tells them apart.
template <typename Call = decltype([] {}), typename F>
inline Element LazyColumn(int itemCount, int itemHeight, Modifier m, F&& factory) {
    const auto scroll = detail::keepForCall<State<int>, Call>(0);
    auto w = std::make_shared<LazyColumnNode::Window>();
    w->itemCount = itemCount;
    w->itemHeight = itemHeight;
    w->factory = [factory = std::forward<F>(factory)](ComposeScope& is, int i) {
        Element e = detail::lazyItem(factory(i), i);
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
    const auto scroll = detail::keepForCall<State<int>, Call>(0);
    auto w = std::make_shared<LazyColumnNode::Window>();
    w->itemCount = itemCount;
    w->itemHeight = itemHeight;
    w->factory = [factory = std::forward<F>(factory)](ComposeScope& is, int i) {
        Element e = detail::lazyItem(factory(i), i);
        detail::materialize(is, e);
    };
    auto& n = s.emit<LazyColumnNode>(m, std::move(w), scroll);
    s.scopedContent(n, [w, scroll](ComposeScope& is) {
        LazyColumnNode::windowItems(is, w, scroll);
    });
}

// ---------------------------------------------------------------------------
// If — conditional content. Branches may be Elements or section functions
// (auto-wrapped). With two arguments the "else" branch is nothing.
//
//   If(enabled, Spacer(...))            // show / hide
//   If(enabled, Box(...), Text("off"))  // if / else
//   If(show, TelemetryRow)              // conditional section (auto group)
// ---------------------------------------------------------------------------
template <typename T, typename F>
inline Element If(bool cond, T&& then, F&& els) {
    return cond ? detail::asElement(std::forward<T>(then))
                : detail::asElement(std::forward<F>(els));
}
template <typename T>
inline Element If(bool cond, T&& then) {
    return cond ? detail::asElement(std::forward<T>(then)) : Element::none();
}

// ---------------------------------------------------------------------------
// ForEach — one row for each item, and what identifies a row:
//
//   Column(ForEach(ships, keyedBy(&Ship::id), ShipRow))
//
// Each row is a section. What it keeps follows its key, wherever the item
// stands in the list, and is destroyed when the item is gone. The key is a
// number, an enum or a text, and two items may not have the same one. Items
// that are such a value themselves are keyedBy(std::identity{}).
//
// The row runs again on its own, so a lambda captures by value.
// ---------------------------------------------------------------------------
template <typename Projection>
struct KeyedBy {
    Projection projection;   // from an item to its key
};

template <typename Projection>
[[nodiscard]] constexpr KeyedBy<Projection> keyedBy(Projection projection) {
    return {std::move(projection)};
}

namespace detail {
template <typename K>
concept RowKey = std::integral<K> || std::is_enum_v<K> || std::convertible_to<K, std::string_view>;

template <RowKey K>
std::string keyText(const K& key) {
    if constexpr (std::is_enum_v<K>) {
        return std::to_string(std::to_underlying(key));
    } else if constexpr (std::integral<K>) {
        return std::to_string(key);
    } else {
        // Marked, as an empty text is a key too.
        return '"' + std::string(std::string_view(key)) + '"';
    }
}
} // namespace detail

template <std::ranges::input_range Range, typename Projection, typename F>
[[nodiscard]] Element ForEach(Range&& items, KeyedBy<Projection> key, F row) {
    using Item = std::ranges::range_value_t<Range>;
    static_assert(std::invocable<Projection&, const Item&>,
                  "miune: keyedBy takes a member of the item, keyedBy(&Item::id), or a function "
                  "of the item.");
    static_assert(std::is_invocable_r_v<Element, F&, const Item&>,
                  "miune: the row takes the item and returns an Element. It gets the item to "
                  "look at, so take it as Item or const Item&.");
    if constexpr (std::invocable<Projection&, const Item&> &&
                  std::is_invocable_r_v<Element, F&, const Item&>) {
        using Key = std::remove_cvref_t<std::invoke_result_t<Projection&, const Item&>>;
        static_assert(detail::RowKey<Key>,
                      "miune: the key of a row is a number, an enum or a text.");
        // The rows share one copy of the items, as each may run again later.
        struct List {
            std::vector<Item> items;
            std::vector<detail::SectionId> rows;
            F row;
        };
        auto list = std::make_shared<List>(List{{}, {}, std::move(row)});
        std::unordered_set<std::string> keys;
        for (auto&& item : items) {
            const Item& added = list->items.emplace_back(std::forward<decltype(item)>(item));
            auto id = detail::SectionId::of<F>(list->row);
            id.key = detail::keyText<Key>(std::invoke(key.projection, added));
            if (!keys.insert(id.key).second) {
                throw std::logic_error("miune: two rows of a ForEach have the same key, " + id.key +
                                       ". Pass keyedBy() something that differs for each item.");
            }
            list->rows.push_back(std::move(id));
        }
        // In a section of its own, so that the elements after the list keep their place when
        // it grows.
        const auto section = detail::SectionId::of<F>(list->row);
        return Element(std::function<Element()>([list] {
            Element rows;
            rows.children.reserve(list->items.size());
            for (std::size_t i = 0; i < list->items.size(); ++i) {
                rows.children.push_back(Element(
                    std::function<Element()>(
                        [list, i] { return list->row(std::as_const(list->items[i])); }),
                    list->rows[i]));
            }
            return rows;
        }), section);
    } else {
        return Element::none();
    }
}

template <typename Range, typename F>
Element ForEach(Range&&, F&&) {
    static_assert(sizeof(F) == 0,
                  "miune: say what identifies a row, ForEach(items, keyedBy(&Item::id), ItemRow). "
                  "What a row keeps, such as a watch, follows that key when the list changes.");
    return Element::none();
}

// For — the same element a number of times. The row takes its number, from 0, which is
// also its key:
//
//   Column(For(4, [](int i) { return Text("row {}", i); }))
template <typename F>
[[nodiscard]] Element For(int count, F row) {
    return ForEach(std::views::iota(0, std::max(count, 0)), keyedBy(std::identity{}),
                   std::move(row));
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
inline detail::SectionElement Section(F&& fn) {
    static_assert(std::is_convertible<decltype(std::declval<F&>()()), Element>::value,
                  "Section(fn): fn must be callable with no arguments and "
                  "return Element");
    return detail::SectionElement(std::function<Element()>(std::forward<F>(fn)));
}

template <typename F, typename... Args>
inline detail::SectionElement Section(F&& fn, Args&&... args) {
    static_assert(
        std::is_convertible<
            decltype(std::declval<F&>()(std::declval<Args&>()...)), Element>::value,
        "Section(fn, args...): fn must return Element");
    static_assert(std::is_invocable_v<F&, const std::decay_t<Args>&...>,
                  "miune: a section gets its own copy of each argument, so a change through T& "
                  "would be lost. Take the argument by value or as const T&. To change something "
                  "of the caller, pass a State.");
    const auto section = detail::SectionId::of<std::decay_t<F>>(fn);
    return detail::SectionElement(std::function<Element()>(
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
    if (e.isList()) {
        materializeChildren(s, e.children);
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
        node->kind == NodeKind::SidePanel || node->kind == NodeKind::Dialog ||
        node->kind == NodeKind::Split) {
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

// Adapts a root section `Element F()` to the engine's RootFn. Pass it to
// an App:
//
//   App({}, elementRoot(MainScreen))
template <typename F>
    requires(!std::derived_from<std::remove_cvref_t<F>, Element>)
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
//   App({}, elementRoot(MainScreen, passes, groups, nodes, progress))
//
// fn and its args are captured by value (State handles are cheap copies that
// share the same storage).
template <typename F, typename... Args>
    requires(sizeof...(Args) > 0)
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
//   App({}, elementRoot(MainScreen()))          // pre-built tree
//   App({}, elementRoot(Section(MainScreen)))   // deferred group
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
// WithTheme — the colors and fonts of everything in it.
//
//   WithTheme(Theme::Dark(), CounterCard, ProgressCard)
//   WithTheme(Theme::Dark(), [] { return Text("Hello"); })
//
// It takes sections, which are built while the theme is active. A finished
// Element, such as Text("Hello"), has the colors of the theme around the
// WithTheme already, so it does not compile here.
//
// Around the whole app, it also sets what the window shows behind the content.
// A change of the theme builds again the sections that read it.
// ---------------------------------------------------------------------------
template <typename Call = decltype([] {}), typename... Sections>
inline Element WithTheme(const Theme& t, Sections&&... sections) {
    static_assert((detail::BuiltLater<Sections> && ...),
                  "miune: WithTheme takes sections, as a finished element has its colors already. "
                  "Put it in a function: WithTheme(theme, [] { return Text(\"Hello\"); }).");
    std::vector<Element> kids;
    detail::appendChildren(kids, detail::asElement(std::forward<Sections>(sections))...);

    // The theme in a State of this call site: a change tells every section that read it.
    const auto kept = detail::keepForCall<State<Theme>, Call>(t);
    if (kept.value() != t) kept = t;

    Element e(std::make_unique<ThemeNode>(kept));  // shares storage
    e.children = std::move(kids);
    return e;
}

} // namespace v1
} // namespace miune
