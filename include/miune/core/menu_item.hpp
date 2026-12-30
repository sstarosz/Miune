// Miune — MenuItem: one line of a menu (MenuButton, Modifier::contextMenu).
#pragma once

#include <concepts>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "miune/core/key.hpp"
#include "miune/core/state.hpp"

namespace miune {
inline namespace v1 {

struct MenuItemOptions {
    Shortcut shortcut = {}; // shown at the end of the line, and works with the menu closed
    bool enabled = true; // false: dimmed, and can't be picked
};

// A line to pick, with what it does:
//
//   MenuItem("Save", save, {.shortcut = Mods::Ctrl + Key::S, .enabled = changed})
//
// With a State<bool> in place of the action, it has a check mark while the
// state is true, and picking it turns the state over:
//
//   MenuItem("Show grid", gridShown)
struct MenuItem {
    std::string label;
    std::function<void()> action;
    MenuItemOptions options;
    std::optional<bool> checked;
    bool divider = false; // see MenuDivider()

    template <std::invocable Action>
    MenuItem(std::string text, Action onPick, MenuItemOptions o = {})
        : label(std::move(text)), action(std::move(onPick)), options(o) {}
    MenuItem(std::string text, State<bool> value, MenuItemOptions o = {})
        : label(std::move(text)), action([value] { value = !value.value(); }), options(o),
          checked(value.value()) {}

    bool canPick() const { return !divider && options.enabled; }

private:
    friend MenuItem MenuDivider();
    MenuItem() : divider(true) {}
};

// A thin line between two groups of items.
inline MenuItem MenuDivider() { return MenuItem(); }

namespace detail {
// Runs the item whose shortcut e is. False when there is none.
inline bool runMenuShortcut(const std::vector<MenuItem>& items, const KeyEvent& e) {
    for (const MenuItem& item : items) {
        if (!item.canPick() || !item.options.shortcut.matches(e)) {
            continue;
        }
        if (!e.repeat && item.action) {
            const std::function<void()> action = item.action;
            action();
        }
        return true;
    }
    return false;
}
} // namespace detail

} // namespace v1
} // namespace miune
