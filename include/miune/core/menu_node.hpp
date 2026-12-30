// Miune — MenuNode: an open menu. Composer::openMenu shows one as its popup.
#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/menu_item.hpp"
#include "miune/core/node.hpp"
#include "miune/core/stroke.hpp"
#include "miune/core/theme.hpp"

namespace miune {
inline namespace v1 {

namespace detail {
// Of the texts in a menu and a menu bar: a little smaller than the page.
inline Font menuFont(const Theme& theme) {
    Font font = theme.bodyFont;
    font.size -= 1.f;
    return font;
}
} // namespace detail

// Not in the tree: the Composer owns it while it is open. The functions that
// use the Composer are defined in composer.hpp.
class MenuNode : public Node {
public:
    // Opens at a point or, without one, below the owner.
    MenuNode(std::vector<MenuItem> items, Theme theme, Node& owner, std::optional<Point> at)
        : Node(NodeKind::Menu, {}), m_items(std::move(items)), m_theme(std::move(theme)),
          m_owner(owner), m_at(at) {}

    // The sizes of the texts; once, before it opens.
    void measureItems(Composer& comp);
    void highlightFirst() { m_current = nextItem(-1, 1); }

    Size measure(const Constraints&, Composer&) override { return {}; }
    void place(int, int) override {}
    void draw(Canvas&) override {}

    Rect popupBounds(Size window) override {
        const int all = contentHeight() + 2 * kPad;
        const int w = std::min(m_width, window.w);
        const int h = std::min(all, window.h);
        int x = 0;
        int y = 0;
        if (m_at) { // to the other side of the point where there is no room
            x = static_cast<int>(m_at->x);
            y = static_cast<int>(m_at->y);
            x = x + w > window.w ? x - w : x;
            y = y + h > window.h ? y - h : y;
        } else {
            const Rect anchor = m_owner.menuAnchor();
            x = anchor.x;
            y = anchor.bottom() + kGap;
            if (y + h > window.h && anchor.y - kGap - h >= 0) {
                y = anchor.y - kGap - h;
            }
        }
        bounds = {std::clamp(x, 0, window.w - w), std::clamp(y, 0, window.h - h), w, h};
        m_scroll = std::clamp(m_scroll, 0, maxScroll());
        return bounds;
    }

    void onFocus(Composer&, int x, int y) override { m_pressed = itemAt(x, y); }
    bool onHover(Composer&, int x, int y) override {
        if (x == m_hoverX && y == m_hoverY) { // at rest: leave what the keyboard did
            return false;
        }
        m_hoverX = x;
        m_hoverY = y;
        const int before = std::exchange(m_current, itemAt(x, y));
        return m_current != before;
    }
    bool onScroll(int dips) override {
        const int before = m_scroll;
        m_scroll = std::clamp(m_scroll - dips, 0, maxScroll());
        return m_scroll != before;
    }
    void onClick(Composer& comp, int x, int y) override;
    bool handleKeyDown(const KeyEvent& e, Composer& comp) override;

    void drawPopup(Canvas& cv) override {
        cv.fillRoundedRect(bounds, 6.f, m_theme.surface);
        cv.pushClip(Rect{bounds.x, bounds.y + kPad, bounds.w, bounds.h - 2 * kPad});
        int y = bounds.y + kPad - m_scroll;
        for (int index = 0; index < count(); ++index) {
            const MenuItem& item = itemOf(index);
            const Rect row{bounds.x + kPad, y, bounds.w - 2 * kPad, heightOf(item)};
            y += row.h;
            if (item.divider) {
                cv.fillRect(Rect{row.x, row.y + row.h / 2, row.w, 1}, m_theme.border);
            } else {
                drawItem(cv, item, row, index == m_current);
            }
        }
        cv.popClip();
        cv.strokeRoundedRect(bounds, 6.f, 1.f, m_theme.border);
    }

private:
    static constexpr int kPad = 4;          // around the lines
    static constexpr int kGap = 2;          // to the owner
    static constexpr int kTextX = 10;       // in a line, on both sides
    static constexpr int kCheckWidth = 22;  // before the labels, when an item has a check mark
    static constexpr int kShortcutGap = 32; // at least, between a label and its shortcut
    static constexpr int kDividerHeight = 9;

    std::vector<MenuItem> m_items;
    Theme m_theme;
    Node& m_owner;
    std::optional<Point> m_at;
    int m_width = 0;
    int m_textHeight = 0;
    int m_labelX = kTextX;
    int m_current = -1; // the item that Enter picks
    int m_pressed = -1;
    int m_scroll = 0;
    int m_hoverX = -1;
    int m_hoverY = -1;

    Font font() const { return detail::menuFont(m_theme); }
    int count() const { return static_cast<int>(m_items.size()); }
    const MenuItem& itemOf(int index) const { return m_items[static_cast<std::size_t>(index)]; }
    int heightOf(const MenuItem& item) const {
        return item.divider ? kDividerHeight : m_textHeight + 8;
    }
    int contentHeight() const {
        int height = 0;
        for (const MenuItem& item : m_items) {
            height += heightOf(item);
        }
        return height;
    }
    int maxScroll() const { return std::max(0, contentHeight() - (bounds.h - 2 * kPad)); }

    // The item to pick at a point, or -1.
    int itemAt(int x, int y) const {
        if (!Rect{bounds.x, bounds.y + kPad, bounds.w, bounds.h - 2 * kPad}.contains(x, y)) {
            return -1;
        }
        int bottom = bounds.y + kPad - m_scroll;
        for (int index = 0; index < count(); ++index) {
            bottom += heightOf(itemOf(index));
            if (y < bottom) {
                return itemOf(index).canPick() ? index : -1;
            }
        }
        return -1;
    }
    // The next item to pick after `from`, down (1) or up (-1), around the ends.
    int nextItem(int from, int step) const {
        int index = from < 0 && step < 0 ? 0 : from;
        for (int tried = 0; tried < count(); ++tried) {
            index = (index + step + count()) % count();
            if (itemOf(index).canPick()) {
                return index;
            }
        }
        return -1;
    }
    void reveal(int index) {
        if (index < 0) {
            return;
        }
        int top = 0;
        for (int before = 0; before < index; ++before) {
            top += heightOf(itemOf(before));
        }
        const int room = bounds.h - 2 * kPad;
        const int lowest = top + heightOf(itemOf(index)) - room;
        m_scroll = std::clamp(std::max(std::min(m_scroll, top), lowest), 0, maxScroll());
    }
    void pick(int index, Composer& comp);

    void drawItem(Canvas& cv, const MenuItem& item, const Rect& row, bool current) const {
        const auto dim = [&item](Color c) {
            return item.options.enabled ? c : c.withAlpha(static_cast<std::uint8_t>(c.a * 45 / 100));
        };
        if (current) {
            cv.fillRoundedRect(row, 4.f, m_theme.text.withAlpha(24));
        }
        const int textY = row.y + (row.h - m_textHeight) / 2;
        if (item.checked.value_or(false)) {
            const auto x = static_cast<float>(row.x + kTextX);
            const auto middle = static_cast<float>(row.y) + static_cast<float>(row.h) / 2.f;
            cv.drawPolyline({{x, middle}, {x + 4.f, middle + 4.f}, {x + 11.f, middle - 4.f}},
                            dim(m_theme.primary),
                            {.width = 2.f, .join = StrokeJoin::Round, .cap = StrokeCap::Round});
        }
        cv.drawText(item.label, font(), dim(m_theme.text), row.x + m_labelX, textY);
        const std::string keys = item.options.shortcut.text();
        if (!keys.empty()) {
            const int keysWidth = cv.measureText(keys, font()).w;
            cv.drawText(keys,
                        font(),
                        dim(m_theme.textSecondary),
                        row.right() - kTextX - keysWidth,
                        textY);
        }
    }
};

} // namespace v1
} // namespace miune
