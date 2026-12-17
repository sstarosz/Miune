// Miune — Grid: items in rows that wrap, as many to a row as fit.
#pragma once

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/widgets.hpp"

namespace miune {
inline namespace v1 {

// How a Grid lays out its items: cells at least `minCellWidth` wide, and
// `spacing` between them, across and down.
struct GridOptions {
    int minCellWidth = 160;
    int spacing = 8;
};

// ---------------------------------------------------------------------------
// GridNode — as many columns as fit the width, cells as wide as each other and
// filling it; each row as tall as its tallest cell. Where the width has no
// limit, all items go in one row, each minCellWidth wide.
// ---------------------------------------------------------------------------
struct GridNode : Node {
    GridOptions options;
    std::vector<Node*> m_children;
    int m_columns = 1;
    int m_cellW = 0;
    std::vector<int> m_rowHeights;

    GridNode(Modifier m, GridOptions o) : Node(NodeKind::Grid, std::move(m)), options(o) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        options = static_cast<const GridNode&>(src).options;
    }

    Size measure(const Constraints& c, Composer& comp) override {
        Size r = measureWithModifier(mod, c, [&](const Constraints& ic) {
            m_children.clear();
            if (contentGroup)
                forEachNodeInGroup(*contentGroup, [&](Node& ch) { m_children.push_back(&ch); });
            const int n = static_cast<int>(m_children.size());
            const int gap = std::max(0, options.spacing);
            const int minW = std::max(1, options.minCellWidth);
            if (ic.hasBoundedWidth()) {
                m_columns = std::max(1, (ic.maxW + gap) / (minW + gap));
                m_cellW = std::max(0, (ic.maxW - gap * (m_columns - 1)) / m_columns);
            } else {
                m_columns = std::max(1, n);
                m_cellW = minW;
            }
            m_rowHeights.assign(static_cast<std::size_t>((n + m_columns - 1) / m_columns), 0);
            for (int i = 0; i < n; ++i) {
                Node* ch = m_children[static_cast<std::size_t>(i)];
                const Constraints cc{m_cellW, m_cellW, 0, Constraints::kUnbounded};
                const Size s = ch->measure(cc, comp);
                ch->measuredSize = {m_cellW, s.h};
                int& rowH = m_rowHeights[static_cast<std::size_t>(i / m_columns)];
                rowH = std::max(rowH, s.h);
            }
            int h = 0;
            for (int rowH : m_rowHeights) h += rowH;
            h += gap * std::max(0, static_cast<int>(m_rowHeights.size()) - 1);
            const int used = std::min(n, m_columns);
            const int w =
                ic.hasBoundedWidth() ? ic.maxW : used * m_cellW + gap * std::max(0, used - 1);
            return Size{w, h};
        });
        measuredSize = r;
        return r;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
        const int gap = std::max(0, options.spacing);
        int top = y + mod.padTop();
        for (std::size_t row = 0; row < m_rowHeights.size(); ++row) {
            for (int col = 0; col < m_columns; ++col) {
                const std::size_t i =
                    row * static_cast<std::size_t>(m_columns) + static_cast<std::size_t>(col);
                if (i >= m_children.size()) break;
                m_children[i]->place(x + mod.padLeft() + col * (m_cellW + gap), top);
            }
            top += m_rowHeights[row] + gap;
        }
    }

    void draw(Canvas&) override {}
};

// Items in rows that wrap: as many columns as fit, each at least
// minCellWidth wide, sharing the width; a row is as tall as its tallest item.
// For a gallery of cards, thumbnails or presets. In a ScrollColumn it scrolls.
//
//   ScrollColumn(Modifier{}.fillMaxWidth().weight(1),
//                Grid({.minCellWidth = 220, .spacing = 12}, std::move(cards)))
inline Element Grid(GridOptions options, Modifier m, std::vector<Element>&& items) {
    Element e(std::make_unique<GridNode>(std::move(m), options));
    e.children = std::move(items);
    return e;
}
inline Element Grid(GridOptions options, std::vector<Element>&& items) {
    return Grid(options, Modifier{}.fillMaxWidth(), std::move(items));
}
template <typename... Items>
    requires(sizeof...(Items) > 0 && !(std::same_as<std::decay_t<Items>, Modifier> || ...))
inline Element Grid(GridOptions options, Items&&... items) {
    std::vector<Element> list;
    detail::appendChildren(list, detail::asElement(std::forward<Items>(items))...);
    return Grid(options, std::move(list));
}

} // namespace v1
} // namespace miune
