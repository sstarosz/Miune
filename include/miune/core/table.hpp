// Miune — Table: rows of text in columns that line up, under a header row.
#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/theme.hpp"

namespace miune {
inline namespace v1 {

// Where the text of a cell goes: at the start of its column, or at its end,
// for numbers.
enum class TextAlign { Start, End };

// A column of a Table: the title in the header row, and where the cells' text
// goes.
struct TableColumn {
    std::string title;
    TextAlign align = TextAlign::Start;
};

// ---------------------------------------------------------------------------
// TableNode — each column as wide as its widest cell; the first one takes what
// is left when the table is wider. A cell that does not fit is cut off.
// ---------------------------------------------------------------------------
struct TableNode : Node {
    static constexpr int kPadX = 10; // on each side of a cell
    static constexpr int kPadY = 6;  // above and below

    std::vector<TableColumn> columns;
    std::vector<std::vector<std::string>> rows;
    Theme theme;
    std::vector<int> widths_; // of each column, padding included
    int headerH_ = 0, rowH_ = 0;

    TableNode(Modifier m,
              std::vector<TableColumn> c,
              std::vector<std::vector<std::string>> r,
              Theme t = currentTheme())
        : Node(NodeKind::Table, std::move(m)), columns(std::move(c)), rows(std::move(r)),
          theme(std::move(t)) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const TableNode&>(src);
        columns = o.columns;
        rows = o.rows;
        theme = o.theme;
    }

    const std::string& cell(std::size_t row, std::size_t column) const {
        static const std::string none;
        return column < rows[row].size() ? rows[row][column] : none;
    }

    Size measure(const Constraints& c, Composer& comp) override {
        headerH_ = comp.measureText("Ag", theme.labelFont).h + 2 * kPadY;
        rowH_ = comp.measureText("Ag", theme.bodyFont).h + 2 * kPadY;
        widths_.assign(columns.size(), 0);
        for (std::size_t j = 0; j < columns.size(); ++j) {
            int w = comp.measureText(columns[j].title, theme.labelFont).w;
            for (std::size_t i = 0; i < rows.size(); ++i)
                w = std::max(w, comp.measureText(cell(i, j), theme.bodyFont).w);
            widths_[j] = w + 2 * kPadX;
        }
        int content = 0;
        for (int w : widths_) content += w;
        measuredSize = measureWithModifier(mod, c, [&](const Constraints&) {
            return Size{content, headerH_ + rowH_ * static_cast<int>(rows.size())};
        });
        return measuredSize;
    }

    void place(int x, int y) override { bounds = {x, y, measuredSize.w, measuredSize.h}; }

    // The columns' x ranges in b: the first takes what is left, or gives up
    // what is missing.
    std::vector<std::pair<int, int>> spans(const Rect& b) const {
        std::vector<std::pair<int, int>> out;
        int rest = 0;
        for (std::size_t j = 1; j < widths_.size(); ++j) rest += widths_[j];
        int x = b.x;
        for (std::size_t j = 0; j < widths_.size(); ++j) {
            const int w = j == 0 ? std::max(0, b.w - rest) : widths_[j];
            out.emplace_back(x, w);
            x += w;
        }
        return out;
    }

    void drawRow(Canvas& cv,
                 const std::vector<std::pair<int, int>>& at,
                 int y,
                 int h,
                 const Font& font,
                 Color color,
                 auto&& text) const {
        for (std::size_t j = 0; j < at.size(); ++j) {
            const std::string& s = text(j);
            if (s.empty()) continue;
            const Rect r{at[j].first + kPadX, y, at[j].second - 2 * kPadX, h};
            if (r.w <= 0) continue;
            const Size t = cv.measureText(s, font);
            const bool cut = t.w > r.w;
            if (cut) cv.pushClip(r);
            const int x = columns[j].align == TextAlign::End && !cut ? r.right() - t.w : r.x;
            cv.drawText(s, font, color, x, y + (h - t.h) / 2);
            if (cut) cv.popClip();
        }
    }

    void draw(Canvas& cv) override {
        const Rect b = innerBounds();
        if (b.w <= 0 || b.h <= 0) return;
        const auto at = spans(b);
        drawRow(cv,
                at,
                b.y,
                headerH_,
                theme.labelFont,
                theme.textSecondary,
                [&](std::size_t j) -> const std::string& { return columns[j].title; });
        int y = b.y + headerH_;
        cv.fillRect(Rect{b.x, y - 1, b.w, 1}, theme.border);
        for (std::size_t i = 0; i < rows.size(); ++i, y += rowH_) {
            if (i > 0) cv.fillRect(Rect{b.x, y, b.w, 1}, theme.border.withAlpha(110));
            drawRow(cv,
                    at,
                    y,
                    rowH_,
                    theme.bodyFont,
                    theme.text,
                    [&](std::size_t j) -> const std::string& { return cell(i, j); });
        }
    }
};

// Text in columns that line up, under a header row: each column names its
// title and where its text goes; each row lists its cells, left to right.
//
//   Table({{"Zig-zag 10/10"}, {"Trial", TextAlign::End}, {"Model", TextAlign::End}},
//         {{"First overshoot", "8.8°", "8.8°"},
//          {"Second overshoot", "8.1°", "17.8°"}},
//         Modifier{}.fillMaxWidth())
//
// Each column is as wide as its widest cell; the first takes the room left
// when the table is wider, or gives it up when it is narrower.
inline Element Table(std::vector<TableColumn> columns,
                     std::vector<std::vector<std::string>> rows,
                     Modifier m = {}) {
    return Element(std::make_unique<TableNode>(std::move(m), std::move(columns), std::move(rows)));
}

// Classic API.
inline void Table(ComposeScope& s,
                  std::vector<TableColumn> columns,
                  std::vector<std::vector<std::string>> rows,
                  const Modifier& m = {}) {
    s.emit<TableNode>(m, std::move(columns), std::move(rows));
}

} // namespace v1
} // namespace miune
