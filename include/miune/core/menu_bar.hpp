// Miune — MenuBar: a strip across the top of a window, with menus.
#pragma once

#include <algorithm>
#include <concepts>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/menu_item.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/theme.hpp"

namespace miune {
inline namespace v1 {

// One menu of a MenuBar: its title and its items.
struct Menu {
    std::string title;
    std::vector<MenuItem> items;

    Menu(std::string name, std::vector<MenuItem> lines)
        : title(std::move(name)), items(std::move(lines)) {}
};

// A click leaves the focus where it is, such as in a text; Tab moves it to the bar.
class MenuBarNode : public Node {
  public:
    MenuBarNode(Modifier m, std::vector<Menu> menus)
        : Node(NodeKind::MenuBar, std::move(m)), m_menus(std::move(menus)) {}

    void applyConfig(const Node &src) override {
        Node::applyConfig(src);
        const auto &other = static_cast<const MenuBarNode &>(src);
        m_menus = other.m_menus;
        m_theme = other.m_theme;
        m_current = std::min(m_current, count() - 1);
        m_open = m_open < count() ? m_open : -1;
    }

    Size measure(const Constraints &c, Composer &comp) override {
        m_widths.clear();
        int all = 2 * kPadX;
        for (const Menu &menu : m_menus) {
            m_widths.push_back(comp.measureText(menu.title, font()).w + 2 * kTitleX);
            all += m_widths.back();
        }
        const int height = comp.measureText("Ag", font()).h + 2 * kPadY + 1; // the line below
        measuredSize =
            measureWithModifier(mod, c, [&](const Constraints &) { return Size{all, height}; });
        return measuredSize;
    }
    void place(int x, int y) override { bounds = {x, y, measuredSize.w, measuredSize.h}; }

    bool isFocusable() const override { return true; }
    bool takesFocusOnClick() const override { return false; }

    bool onHover(Composer &, int x, int y) override {
        return std::exchange(m_hovered, titleAt(x, y)) != m_hovered;
    }
    void onClick(Composer &comp, int x, int y) override {
        open(titleAt(x, y), comp, MenuOpenedBy::Pointer);
    }
    bool handleKeyDown(const KeyEvent &e, Composer &comp) override {
        switch (e.key) {
        case Key::Left:
            m_current = beside(m_current, -1);
            return true;
        case Key::Right:
            m_current = beside(m_current, 1);
            return true;
        case Key::Enter:
        case Key::Space:
        case Key::Down:
            open(m_current, comp, MenuOpenedBy::Keyboard);
            return true;
        default:
            return false;
        }
    }

    Rect menuAnchor() const override {
        if (m_open < 0) {
            return bounds;
        }
        const Rect title = titleRect(m_open);
        return {title.x, bounds.y, title.w, bounds.h - 3}; // so that the menu touches the line
    }
    void onPointerBesideMenu(Composer &comp, int x, int y) override {
        const int title = titleAt(x, y);
        if (m_open < 0 || title < 0 || title == m_open) {
            return;
        }
        open(title, comp, MenuOpenedBy::Pointer);
        m_openedByHover = true;
    }
    bool onPressBesideMenu(Composer &comp, int x, int y) override {
        const int title = titleAt(x, y);
        if (m_open < 0 || title < 0) {
            return false;
        }
        if (title != m_open) {
            open(title, comp, MenuOpenedBy::Pointer);
            return true;
        }
        // The pointer opened it on its way to this click, which asks for it.
        return std::exchange(m_openedByHover, false);
    }
    void onMenuSideKey(Composer &comp, int step) override {
        if (m_open >= 0) {
            open(beside(m_open, step), comp, MenuOpenedBy::Keyboard);
        }
    }
    void onMenuClosed() override {
        m_open = -1;
        m_openedByHover = false;
    }

    void draw(Canvas &cv) override {
        const Rect strip = innerBounds();
        cv.fillRect(strip, m_theme.background);
        cv.fillRect(strip, m_theme.text.withAlpha(20));
        cv.fillRect(Rect{strip.x, strip.bottom() - 1, strip.w, 1}, m_theme.border);
        cv.pushClip(strip);
        for (int index = 0; index < count(); ++index) {
            const Rect title = titleRect(index);
            if (index == m_open || (hovered && index == m_hovered)) {
                cv.fillRoundedRect(title, 4.f, m_theme.text.withAlpha(index == m_open ? 26 : 16));
            }
            if (focusVisible && m_open < 0 && index == m_current) {
                cv.strokeRoundedRect(title, 4.f, 2.f, m_theme.primary);
            }
            const std::string &text = m_menus[static_cast<std::size_t>(index)].title;
            const int textHeight = cv.measureText(text, font()).h;
            cv.drawText(text,
                        font(),
                        m_theme.text,
                        title.x + kTitleX,
                        title.y + (title.h - textHeight) / 2);
        }
        cv.popClip();
    }

  private:
    static constexpr int kPadX = 4;    // before the first title
    static constexpr int kPadY = 6;    // above and below a title
    static constexpr int kTitleX = 10; // left and right of a title

    std::vector<Menu> m_menus;
    Theme m_theme = currentTheme();
    std::vector<int> m_widths; // of the titles, from measure()
    // Interaction state, kept when the section redraws.
    int m_open = -1;
    int m_current = 0; // the title that the keyboard is on
    int m_hovered = -1;
    bool m_openedByHover = false;

    Font font() const { return detail::menuFont(m_theme); }
    int count() const { return static_cast<int>(m_menus.size()); }
    int beside(int index, int step) const { return (index + step + count()) % count(); }

    Rect titleRect(int index) const {
        const Rect strip = innerBounds();
        int x = strip.x + kPadX;
        for (int before = 0; before < index; ++before) {
            x += m_widths[static_cast<std::size_t>(before)];
        }
        return {x, strip.y + 3, m_widths[static_cast<std::size_t>(index)], strip.h - 7};
    }
    // The title at a point, or -1. It reaches to the edges of the strip.
    int titleAt(int x, int y) const {
        const Rect strip = innerBounds();
        if (!strip.contains(x, y)) {
            return -1;
        }
        for (int index = 0; index < static_cast<int>(m_widths.size()); ++index) {
            const Rect title = titleRect(index);
            if (x >= title.x && x < title.right()) {
                return index;
            }
        }
        return -1;
    }

    void open(int index, Composer &comp, MenuOpenedBy by) {
        if (index < 0) {
            return;
        }
        comp.closePopup();
        m_current = index;
        m_open = index; // openMenu asks where the menu goes
        comp.openMenu(
            *this, m_menus[static_cast<std::size_t>(index)].items, m_theme, std::nullopt, by);
        if (!comp.popupNode()) { // it has no items
            m_open = -1;
        }
    }
};

// The menus of a window, in a strip of its own at the top of it:
//
//   Column(Modifier{}.fillMaxWidth().fillMaxHeight(),
//          MenuBar(Menu("File",
//                       {MenuItem("Save", save, {.shortcut = Mods::Ctrl + Key::S}),
//                        MenuItem("Clear...", askClear)}),
//                  Menu("View", {MenuItem("Dark", dark)})),
//          Page())
//
// It is as wide as its container; with a Modifier in front of the menus, that
// sets the width. While a menu is open, the pointer and the Left
// and Right keys go to the next one. The shortcuts work while the menus are
// closed. For a single button that opens a menu, see MenuButton.
template <std::same_as<Menu>... Menus> Element MenuBar(Modifier m, Menu first, Menus... rest) {
    std::vector<Menu> menus;
    menus.reserve(1 + sizeof...(rest));
    menus.push_back(std::move(first));
    (menus.push_back(std::move(rest)), ...);
    for (const Menu &menu : menus) {
        m.onKey(
            [items = menu.items](const KeyEvent &e) { return detail::runMenuShortcut(items, e); });
    }
    return Element(std::make_unique<MenuBarNode>(std::move(m), std::move(menus)));
}
template <std::same_as<Menu>... Menus> Element MenuBar(Menu first, Menus... rest) {
    return MenuBar(Modifier{}.fillMaxWidth(), std::move(first), std::move(rest)...);
}

} // namespace v1
} // namespace miune
