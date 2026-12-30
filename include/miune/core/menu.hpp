// Miune — MenuButton: a button that opens a menu.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/menu_item.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/theme.hpp"
#include "miune/core/widgets.hpp"

namespace miune {
inline namespace v1 {

struct MenuButtonNode : ButtonNode {
    std::vector<MenuItem> items;
    Theme theme = currentTheme();

    MenuButtonNode(Modifier m, std::string text, Color fill, Color textColor, Font textFont)
        : ButtonNode(std::move(m), std::move(text), fill, textColor, std::move(textFont)) {
        kind = NodeKind::MenuButton;
        trailing = 14;
    }

    void applyConfig(const Node& src) override {
        ButtonNode::applyConfig(src);
        const auto& other = static_cast<const MenuButtonNode&>(src);
        items = other.items;
        theme = other.theme;
    }

    bool isFocusable() const override { return true; }

    void onClick(Composer& comp, int, int) override {
        comp.openMenu(*this, items, theme, std::nullopt, MenuOpenedBy::Pointer);
    }
    bool handleKeyDown(const KeyEvent& e, Composer& comp) override {
        if (e.key != Key::Enter && e.key != Key::Space && e.key != Key::Down) {
            return false;
        }
        comp.openMenu(*this, items, theme, std::nullopt, MenuOpenedBy::Keyboard);
        return true;
    }

    void draw(Canvas& cv) override {
        ButtonNode::draw(cv);
        const float x = static_cast<float>(bounds.right()) - 15.f;
        const float y = static_cast<float>(bounds.y) + static_cast<float>(bounds.h) / 2.f;
        cv.drawPolyline({{x - 4.f, y - 2.f}, {x, y + 2.f}, {x + 4.f, y - 2.f}}, fg, 1.5f);
    }
};

// A button that opens a menu below it. Enter, Space and Down open it too; the
// arrows then move in it, Enter picks and Escape closes.
//
//   MenuButton("Route",
//              {MenuItem("Save", save, {.shortcut = Mods::Ctrl + Key::S}),
//               MenuItem("Show grid", gridShown),
//               MenuDivider(),
//               MenuItem("Delete...", askDelete)})
//
// The shortcuts of its items work while the menu is closed, like
// Modifier::shortcut. For a menu bar, put some in a Row with ButtonStyle::Text.
// For the menu of a right click, see Modifier::contextMenu.
inline Element MenuButton(std::string_view label,
                          std::vector<MenuItem> items,
                          ButtonStyle style = ButtonStyle::Secondary,
                          Modifier m = {}) {
    m.onKey([items](const KeyEvent& e) { return detail::runMenuShortcut(items, e); });
    auto node = detail::styledButton<MenuButtonNode>(label, {.style = style}, std::move(m));
    node->items = std::move(items);
    return Element(std::move(node));
}
inline Element MenuButton(std::string_view label, std::vector<MenuItem> items, Modifier m) {
    return MenuButton(label, std::move(items), ButtonStyle::Secondary, std::move(m));
}

} // namespace v1
} // namespace miune
