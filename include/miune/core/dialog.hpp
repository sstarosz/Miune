// Miune — Dialog: a question or a form over the window, to answer first.
#pragma once

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "miune/core/composer.hpp"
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

struct DialogOptions {
    std::string title;
    int width = 420; // less in a narrow window
};

// A button at the bottom of a Dialog. It runs its action, if it has one, and
// then closes the dialog. When the action throws, the dialog stays open.
//
//   DialogButton("Cancel")
//   DialogButton("Rename", rename, {.enabled = !name.value().empty()})
//   DialogButton("Delete", deleteRoute, ButtonStyle::Danger)
struct DialogButton {
    std::string label;
    std::function<void()> action;
    ButtonOptions options;

    explicit DialogButton(std::string text)
        : label(std::move(text)), options{.style = ButtonStyle::Secondary} {}
    DialogButton(std::string text, std::function<void()> onClick, ButtonOptions o = {})
        : label(std::move(text)), action(std::move(onClick)), options(o) {}
    DialogButton(std::string text, std::function<void()> onClick, ButtonStyle style)
        : DialogButton(std::move(text), std::move(onClick), ButtonOptions{.style = style}) {}
};

// ---------------------------------------------------------------------------
// DialogNode — takes no room where it stands in the tree. Open, it covers the
// window, dims it, and centers its parts: the card, and on it the title, the
// content and the buttons. The content scrolls when the window is too low.
// ---------------------------------------------------------------------------
class DialogNode : public Node {
public:
    static constexpr int kMargin = 16; // to the edges of the window, at least

    DialogNode(bool open, int width)
        : Node(NodeKind::Dialog, open ? Modifier{}.background(Color{0, 0, 0, 90}) : Modifier{}),
          m_open(open), m_width(width) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& other = static_cast<const DialogNode&>(src);
        m_open = other.m_open;
        m_width = other.m_width;
    }

    bool isModal() const override { return m_open; }
    bool takesRoom() const override { return false; }

    Size measure(const Constraints& c, Composer& comp) override {
        m_parts.clear();
        if (m_open && contentGroup) {
            forEachNodeInGroup(*contentGroup, [this](Node& part) { m_parts.push_back(&part); });
        }
        if (m_parts.size() == kPartCount) {
            m_window = comp.viewport();
            const int width = std::max(0, std::min(m_width, m_window.w - 2 * kMargin));
            const auto measurePart = [&](Part part, int minHeight, int maxHeight) {
                Node& node = *m_parts[part];
                node.measuredSize =
                    node.measure(Constraints{width, width, minHeight, maxHeight}, comp);
                return node.measuredSize.h;
            };
            const int room = std::max(0, m_window.h - 2 * kMargin);
            const int fixed = measurePart(Title, 0, room) + measurePart(Buttons, 0, room);
            const int content = measurePart(Content, 0, std::max(0, room - fixed));
            measurePart(Card, fixed + content, fixed + content);
        }
        measuredSize = c.clamp({0, 0});
        return measuredSize;
    }

    void place(int x, int y) override {
        if (m_parts.size() != kPartCount) {
            bounds = {x, y, 0, 0};
            return;
        }
        bounds = {0, 0, m_window.w, m_window.h};
        const Size card = m_parts[Card]->measuredSize;
        const int left = (m_window.w - card.w) / 2;
        int top = std::max(0, (m_window.h - card.h) / 2);
        m_parts[Card]->place(left, top);
        for (const Part part : {Title, Content, Buttons}) {
            m_parts[part]->place(left, top);
            top += m_parts[part]->measuredSize.h;
        }
    }

    std::optional<Rect> childClip() const override {
        if (m_parts.size() != kPartCount) {
            return std::nullopt;
        }
        return m_parts[Card]->bounds;
    }
    bool clipContent(Canvas& cv) override {
        const std::optional<Rect> clip = childClip();
        if (clip) {
            cv.pushClip(*clip);
        }
        return clip.has_value();
    }

    void draw(Canvas&) override {}

private:
    enum Part : std::size_t { Card, Title, Content, Buttons, kPartCount };

    bool m_open;
    int m_width;
    Size m_window{};
    std::vector<Node*> m_parts;
};

namespace detail {

inline Element dialog(bool open,
                      std::function<void()> close,
                      DialogOptions options,
                      Element content,
                      std::vector<DialogButton> buttons) {
    Element result(std::make_unique<DialogNode>(open, options.width));
    if (!open) {
        return result;
    }
    const Theme theme = currentTheme();
    std::function<void()> onEnter;
    Element row = Row(Modifier{}.padding(20, 12, 20, 16));
    row.children.push_back(Spacer(Modifier{}.weight(1)));
    for (DialogButton& button : buttons) {
        const std::function<void()> press = [action = std::move(button.action), close] {
            if (action) {
                action();
            }
            close();
        };
        if (button.options.enabled && button.options.style == ButtonStyle::Primary) {
            onEnter = press;
        }
        row.children.push_back(Spacer(Modifier{}.width(8)));
        row.children.push_back(Button(button.label, press, button.options));
    }
    const auto onKey = [close, onEnter](const KeyEvent& e) {
        if (e.key == Key::Escape) {
            close();
            return true;
        }
        if (e.key == Key::Enter && e.mods.empty() && !e.repeat && onEnter) {
            onEnter();
            return true;
        }
        return false;
    };
    result.children.push_back(Box(Modifier{}
                                      .background(theme.surface)
                                      .border(theme.border)
                                      .cornerRadius(8)
                                      .onKey(onKey)));
    result.children.push_back(
        Box(Modifier{}.padding(20, 16, 20, 4), Title(options.title)));
    result.children.push_back(ScrollColumn(Modifier{}.padding(0, 4),
                                           Box(Modifier{}.fillMaxWidth().padding(20, 4),
                                               std::move(content))));
    result.children.push_back(std::move(row));
    return result;
}

} // namespace detail

// A dialog over the window while `open` is true. Until it is closed, nothing
// behind it takes the mouse or a key. It can stand anywhere in the tree, such
// as after the button that opens it, and takes no room there, not even the spacing of a Column:
//
//   Button("Delete route...", [asking] { asking = true; }),
//   Dialog(asking,
//          {.title = "Delete the route?"},
//          Text("It has 14 waypoints. This can't be undone."),
//          DialogButton("Cancel"),
//          DialogButton("Delete", deleteRoute, ButtonStyle::Danger))
//
// The content is an Element, or a function that returns one, which keeps its
// states only while the dialog is open. It scrolls when it is too tall.
//
// Every button closes the dialog, and so does Escape; a click beside it does
// not, so that a form is not lost by accident. The focus starts at the first
// element that takes it, stays inside, and goes back when the dialog closes.
// Enter presses the last enabled Primary button, never a Danger one, unless
// the focused element uses Enter itself.
template <class ContentType, std::same_as<DialogButton>... Buttons>
Element Dialog(State<bool> open, DialogOptions options, ContentType&& content, Buttons... buttons) {
    static_assert(sizeof...(Buttons) > 0, "A Dialog needs a DialogButton that closes it");
    return detail::dialog(
        open.value(),
        [open] { open = false; },
        std::move(options),
        detail::asElement(std::forward<ContentType>(content)),
        {std::move(buttons)...});
}

// The same, for an app that keeps whether it is open in another way: onClose
// is called after the action of a button, and on Escape.
//
//   Dialog(toDelete.value().has_value(), [toDelete] { toDelete = std::nullopt; }, ...)
template <class ContentType, std::same_as<DialogButton>... Buttons>
Element Dialog(bool open,
               std::function<void()> onClose,
               DialogOptions options,
               ContentType&& content,
               Buttons... buttons) {
    static_assert(sizeof...(Buttons) > 0, "A Dialog needs a DialogButton that closes it");
    return detail::dialog(open,
                          std::move(onClose),
                          std::move(options),
                          detail::asElement(std::forward<ContentType>(content)),
                          {std::move(buttons)...});
}

} // namespace v1
} // namespace miune
