// Miune — Table: rows in columns that line up, under a header row.
#pragma once

#include <algorithm>
#include <compare>
#include <concepts>
#include <cstddef>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <numeric>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/key.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/keep.hpp"
#include "miune/core/state.hpp"
#include "miune/core/text_align.hpp"
#include "miune/core/text_lines.hpp"
#include "miune/core/theme.hpp"

namespace miune {
inline namespace v1 {

// A column of a Table of plain text: the title in the header row, and where the
// cells' text goes.
struct TextColumn {
    std::string title;
    TextAlign align = TextAlign::Start;
};

// What the background and the border of a CellStyle go around.
enum class CellArea {
    Text,      // with rounded corners
    WholeCell, // from edge to edge, as in a spreadsheet
};

// How a cell stands out from the others. What is not set looks as usual.
struct CellStyle {
    std::optional<Color> color = std::nullopt;
    std::optional<Color> background = std::nullopt;
    std::optional<Color> border = std::nullopt;
    CellArea area = CellArea::Text;

    bool operator==(const CellStyle&) const = default;
};

// How a row stands out from the others. A CellStyle goes over it.
struct RowStyle {
    std::optional<Color> color = std::nullopt; // of its text
    std::optional<Color> background = std::nullopt;

    bool operator==(const RowStyle&) const = default;
};

struct TableOptions {
    // The background of every second row, as they are shown. The other rows
    // have the background of the Modifier.
    std::optional<Color> evenRows = std::nullopt;
};

namespace detail {

enum class SortDirection { Ascending, Descending };

// The column a table is sorted by. None: the order of the app.
struct TableSort {
    std::size_t column = 0;
    SortDirection direction = SortDirection::Ascending;

    bool operator==(const TableSort&) const = default;
};

// What a click on the header of a column leads to: up, down, the app's order.
constexpr std::optional<TableSort> nextSort(std::optional<TableSort> now, std::size_t column) {
    if (!now || now->column != column) {
        return TableSort{column, SortDirection::Ascending};
    }
    if (now->direction == SortDirection::Ascending) {
        return TableSort{column, SortDirection::Descending};
    }
    return std::nullopt;
}

struct TableHeader {
    std::string title;
    TextAlign align = TextAlign::Start;
    bool sortable = false;
};

// The text of a table, its rows in the order they are shown.
struct TableContent {
    std::vector<TableHeader> columns;
    std::vector<std::vector<std::string>> rows;
    std::vector<std::vector<CellStyle>> styles; // of each cell; empty when none has one
    std::vector<RowStyle> rowStyles;            // of each row; empty when none has one
    TableOptions options;
    std::optional<TableSort> sort;
    std::function<void(std::size_t column)> onSort;
    int selected = -1;                  // a row, or -1 for none
    std::function<void(int)> onSelect;  // none: rows cannot be selected
    bool revealSelected = false;        // scroll to it, once
};

} // namespace detail

// ---------------------------------------------------------------------------
// TableNode — each column as wide as its widest cell; the first one takes what
// is left when the table is wider. In a narrower one the widest columns give up
// their width first, and a text that does not fit ends in "…". With less height than its rows need, they scroll below the header. Only the rows
// in sight are drawn, and no row has a node of its own.
// ---------------------------------------------------------------------------
struct TableNode : Node {
    static constexpr int kPadX = 10;     // on each side of a cell
    static constexpr int kPadY = 6;      // above and below
    static constexpr int kFrameX = 7;    // of a cell's background, beside and
    static constexpr int kFrameY = 3;    // above and below the text
    static constexpr int kArrow = 14;    // room for the arrow of a sorted column
    static constexpr int kBar = 8;       // where a press takes the scrollbar
    static constexpr int kMinThumb = 24;
    static constexpr int kMinText = 70;  // a column of text gets no narrower before numbers do
    // Of a long column, only this many cells, the longest, are measured.
    static constexpr std::size_t kMeasured = 200;

    std::shared_ptr<const detail::TableContent> content;
    Theme theme;

    TableNode(Modifier m, detail::TableContent c, Theme t = currentTheme())
        : Node(NodeKind::Table, std::move(m)),
          content(std::make_shared<const detail::TableContent>(std::move(c))), theme(std::move(t)),
          m_reveal(content->revealSelected) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& other = static_cast<const TableNode&>(src);
        content = other.content;
        theme = other.theme;
        m_reveal = m_reveal || other.m_reveal;
    }

    int rowCount() const { return static_cast<int>(content->rows.size()); }
    bool selectable() const { return static_cast<bool>(content->onSelect); }
    bool sortable() const {
        return std::ranges::any_of(content->columns, &detail::TableHeader::sortable);
    }

    // ---- layout ----
    Size measure(const Constraints& c, Composer& comp) override {
        m_headerH = comp.measureText("Ag", theme.labelFont).h + 2 * kPadY;
        m_rowH = comp.measureText("Ag", theme.bodyFont).h + 2 * kPadY;
        m_widths.clear();
        int total = 0;
        for (std::size_t column = 0; column < content->columns.size(); ++column) {
            m_widths.push_back(columnWidth(column, comp));
            total += m_widths.back().wanted;
        }
        measuredSize = measureWithModifier(mod, c, [&](const Constraints& room) {
            const int height = m_headerH + rowsHeight();
            const bool scrolls = room.hasBoundedHeight() && height > room.maxH;
            return Size{total + (scrolls ? kBar : 0), scrolls ? room.maxH : height};
        });
        return measuredSize;
    }

    void place(int x, int y) override {
        bounds = {x, y, measuredSize.w, measuredSize.h};
        if (m_reveal && content->selected >= 0) {
            const int top = content->selected * m_rowH;
            m_scroll = std::min(std::max(m_scroll, top + m_rowH - rowsArea().h), top);
        }
        m_reveal = false;
        m_scroll = std::clamp(m_scroll, 0, maxScroll());
    }

    // Where the rows are seen, below the header.
    Rect rowsArea() const {
        const Rect inner = innerBounds();
        return {inner.x, inner.y + m_headerH, inner.w, std::max(0, inner.h - m_headerH)};
    }
    // The row at a point, or -1.
    int rowAt(int x, int y) const {
        const Rect area = rowsArea();
        if (m_rowH <= 0 || !area.contains(x, y)) {
            return -1;
        }
        const int row = (y - area.y + m_scroll) / m_rowH;
        return row < rowCount() ? row : -1;
    }
    // The column whose header is at a point, or -1.
    int headerAt(int x, int y) const {
        const Rect inner = innerBounds();
        if (!Rect{inner.x, inner.y, inner.w, m_headerH}.contains(x, y)) {
            return -1;
        }
        const std::vector<Span> columns = spans(inner);
        for (std::size_t column = 0; column < columns.size(); ++column) {
            if (x >= columns[column].x && x < columns[column].x + columns[column].w) {
                return static_cast<int>(column);
            }
        }
        return -1;
    }

    // ---- input ----
    bool isFocusable() const override { return selectable() || sortable() || maxScroll() > 0; }

    void onFocus(Composer&, int x, int y) override {
        m_press = {x, y};
        m_focusedByClick = bounds.contains(x, y);
    }

    bool onHover(Composer&, int x, int y) override {
        const Spot before = hot();
        m_pointer = {x, y};
        return hot() != before;
    }

    void onClick(Composer&, int x, int y) override {
        const Spot spot = spotAt({x, y});
        if (spot != spotAt(m_press)) {
            return;
        }
        if (spot.header >= 0) {
            scrollTo(0);
            content->onSort(static_cast<std::size_t>(spot.header));
        } else if (spot.row >= 0) {
            select(spot.row);
        }
    }

    bool handleKeyDown(const KeyEvent& e, Composer&) override {
        if (rowCount() == 0 || m_rowH <= 0 || e.mods != Mods::None) {
            return false;
        }
        const int page = std::max(1, rowsArea().h / m_rowH - 1);
        const int last = rowCount() - 1;
        const int from = selectable() ? content->selected : m_scroll / m_rowH;
        int to = 0;
        switch (e.key) {
        case Key::Up: to = from - 1; break;
        case Key::Down: to = from + 1; break;
        case Key::PageUp: to = from - page; break;
        case Key::PageDown: to = from + page; break;
        case Key::Home: to = 0; break;
        case Key::End: to = last; break;
        default: return false;
        }
        to = std::clamp(to, 0, last);
        if (selectable()) {
            select(to);
        } else {
            scrollTo(to * m_rowH);
        }
        return true;
    }

    // ---- scrolling ----
    bool isScrollContainer() const override { return maxScroll() > 0; }
    int maxScroll() const { return std::max(0, rowsHeight() - rowsArea().h); }
    int scroll() const { return m_scroll; }

    bool onScroll(int dips) override {
        const int before = m_scroll;
        m_scroll = std::clamp(m_scroll - dips, 0, maxScroll());
        return m_scroll != before;
    }
    bool scrollbarHit(int x, int y) override {
        const Rect area = rowsArea();
        if (maxScroll() <= 0 || !area.contains(x, y) || x < area.right() - kBar) {
            return false;
        }
        const Rect grip = thumb();
        const bool onThumb = y >= grip.y && y < grip.bottom();
        m_grab = onThumb ? y - grip.y : grip.h / 2;
        return true;
    }
    bool scrollbarDrag(int, int y) override {
        const Rect area = rowsArea();
        const int travel = std::max(1, area.h - thumb().h);
        const int before = m_scroll;
        m_scroll = std::clamp((y - m_grab - area.y) * maxScroll() / travel, 0, maxScroll());
        return m_scroll != before;
    }

    // ---- drawing ----
    void draw(Canvas& cv) override {
        const Rect inner = innerBounds();
        if (inner.w <= 0 || inner.h <= 0) {
            return;
        }
        const std::vector<Span> columns = spans(inner);
        cv.pushClip(inner);
        drawHeader(cv, inner, columns);
        cv.popClip();

        const Rect area = rowsArea();
        if (area.h > 0 && m_rowH > 0) {
            cv.pushClip(area);
            drawRows(cv, area, columns);
            if (maxScroll() > 0) {
                const Rect grip = thumb();
                cv.fillRoundedRect(
                    Rect{grip.x, area.y, grip.w, area.h}, 2.f, theme.border.withAlpha(90));
                cv.fillRoundedRect(grip, 2.f, theme.textSecondary.withAlpha(160));
            }
            cv.popClip();
        }
        // Not after a click: the selected row shows where the keys go. Inside of a border.
        if (focused && !m_focusedByClick) {
            cv.strokeRoundedRect(
                bounds.outset(-1), static_cast<float>(mod.cornerRadius_), 2.f, theme.primary);
        }
    }

private:
    struct Span {
        int x = 0;
        int w = 0;
    };
    struct Position {
        int x = -1;
        int y = -1;
    };
    // What reacts to the pointer: a header to sort by, or a row to select.
    struct Spot {
        int header = -1;
        int row = -1;
        bool operator==(const Spot&) const = default;
    };

    // Of a column, padding included.
    struct Width {
        int wanted = 0; // its title and its widest cell fit
        int least = 0;  // numbers are not cut before every column is this narrow
    };

    std::vector<Width> m_widths;
    int m_headerH = 0;
    int m_rowH = 0;
    bool m_reveal = false;
    bool m_focusedByClick = false;
    // Interaction state — preserved via node reuse.
    int m_scroll = 0;
    int m_grab = 0; // pointer offset from the thumb's top at press
    Position m_press;
    Position m_pointer;

    int rowsHeight() const { return rowCount() * m_rowH; }

    const std::string& cell(std::size_t row, std::size_t column) const {
        static const std::string none;
        const std::vector<std::string>& cells = content->rows[row];
        return column < cells.size() ? cells[column] : none;
    }

    CellStyle styleOf(std::size_t row, std::size_t column) const {
        return content->styles.empty() ? CellStyle{} : content->styles[row][column];
    }

    Width columnWidth(std::size_t column, Composer& comp) const {
        const detail::TableHeader& header = content->columns[column];
        const int title =
            comp.measureText(header.title, theme.labelFont).w + (header.sortable ? kArrow : 0);
        std::vector<std::string_view> texts;
        texts.reserve(content->rows.size());
        for (std::size_t row = 0; row < content->rows.size(); ++row) {
            texts.push_back(cell(row, column));
        }
        if (texts.size() > kMeasured) {
            std::ranges::nth_element(
                texts, texts.begin() + kMeasured, std::greater{}, &std::string_view::size);
            texts.resize(kMeasured);
        }
        int widest = 0;
        for (const std::string_view text : texts) {
            widest = std::max(widest, comp.measureText(text, theme.bodyFont).w);
        }
        const int wanted = std::max(title, widest) + 2 * kPadX;
        const bool numbers = header.align == TextAlign::End;
        return {wanted, numbers ? widest + 2 * kPadX : std::min(wanted, kMinText)};
    }

    // The widths in `room`, when the columns want more: none is wider than a
    // limit they share, so the widest give up the most.
    std::vector<int> narrowed(int room) const {
        const auto limited = [&](int limit, bool keepLeast) {
            std::vector<int> widths;
            for (const Width& width : m_widths) {
                widths.push_back(
                    std::max(std::min(width.wanted, limit), keepLeast ? width.least : 0));
            }
            return widths;
        };
        const auto fits = [&](const std::vector<int>& widths) {
            return std::accumulate(widths.begin(), widths.end(), 0) <= room;
        };
        const bool keepLeast = fits(limited(0, true));
        int fitting = 0;
        int tooWide = std::max(1, room + 1);
        while (tooWide - fitting > 1) {
            const int middle = fitting + (tooWide - fitting) / 2;
            (fits(limited(middle, keepLeast)) ? fitting : tooWide) = middle;
        }
        return limited(fitting, keepLeast);
    }

    // The columns' x ranges, beside the scrollbar. The first takes what is left.
    std::vector<Span> spans(const Rect& inner) const {
        const int room = std::max(0, inner.w - (maxScroll() > 0 ? kBar : 0));
        const std::vector<int> widths = narrowed(room);
        const int left = room - std::accumulate(widths.begin(), widths.end(), 0);
        std::vector<Span> columns;
        int x = inner.x;
        for (std::size_t column = 0; column < widths.size(); ++column) {
            const int width = widths[column] + (column == 0 ? std::max(0, left) : 0);
            columns.push_back({x, width});
            x += width;
        }
        return columns;
    }

    Spot spotAt(Position at) const {
        const int header = headerAt(at.x, at.y);
        if (header >= 0) {
            const bool sorts = content->columns[static_cast<std::size_t>(header)].sortable;
            return {.header = sorts ? header : -1};
        }
        return {.row = selectable() ? rowAt(at.x, at.y) : -1};
    }
    Spot hot() const { return spotAt(m_pointer); }

    void select(int row) const {
        if (row != content->selected) {
            content->onSelect(row);
        }
    }

    void scrollTo(int offset) { m_scroll = std::clamp(offset, 0, maxScroll()); }

    Rect thumb() const {
        const Rect area = rowsArea();
        const int height =
            std::min(area.h, std::max(kMinThumb, area.h * area.h / std::max(1, rowsHeight())));
        const int y = area.y + (area.h - height) * m_scroll / std::max(1, maxScroll());
        return {area.right() - 6, y, 4, height};
    }

    Color hoverColor() const { return theme.text.withAlpha(pressed ? 36 : 18); }

    // The background and the border of a cell.
    static void drawFrame(Canvas& cv, const CellStyle& style, const Rect& text, const Rect& cell) {
        const bool whole = style.area == CellArea::WholeCell;
        const float radius = whole ? 0.f : 6.f;
        const Rect frame = whole ? cell
                                 : Rect{text.x - kFrameX,
                                        text.y - kFrameY,
                                        text.w + 2 * kFrameX,
                                        text.h + 2 * kFrameY};
        if (style.background) {
            cv.fillRoundedRect(frame, radius, *style.background);
        }
        if (style.border) {
            cv.strokeRoundedRect(whole ? frame.outset(-1) : frame, radius, 1.f, *style.border);
        }
    }

    // Text in a cell. One that does not fit ends in "…".
    static void drawCell(Canvas& cv,
                         const std::string& text,
                         const Font& font,
                         Color color,
                         const Rect& room,
                         TextAlign align,
                         const CellStyle& style = {},
                         const Rect& cell = {}) {
        if (room.w <= 0) {
            return;
        }
        const auto widthOf = [&](std::string_view line) { return cv.measureText(line, font).w; };
        const Size size = cv.measureText(text, font);
        const bool fits = size.w <= room.w;
        const std::string shown =
            fits ? text : detail::breakLines(text, room.w, 1, widthOf).front();
        // Even one letter and the "…" may be too wide.
        const int width = fits ? size.w : std::min(room.w, widthOf(shown));
        const Rect place{room.x + detail::alignedOffset(align, room.w, width),
                         room.y + (room.h - size.h) / 2,
                         width,
                         size.h};
        if (!text.empty() || style.area == CellArea::WholeCell) {
            drawFrame(cv, style, place, cell);
        }
        if (!fits) {
            cv.pushClip(room);
        }
        cv.drawText(shown, font, style.color.value_or(color), place.x, place.y);
        if (!fits) {
            cv.popClip();
        }
    }

    void drawHeader(Canvas& cv, const Rect& inner, const std::vector<Span>& columns) const {
        const int hovering = hovered ? hot().header : -1;
        for (std::size_t column = 0; column < columns.size(); ++column) {
            const detail::TableHeader& header = content->columns[column];
            const Span& span = columns[column];
            if (static_cast<int>(column) == hovering) {
                cv.fillRect(Rect{span.x, inner.y, span.w, m_headerH}, hoverColor());
            }
            const bool sorted = content->sort && content->sort->column == column;
            Rect room{span.x + kPadX, inner.y, span.w - 2 * kPadX, m_headerH};
            if (sorted) {
                // Beside the title, on the side away from the edge the column lines up on.
                const int title = cv.measureText(header.title, theme.labelFont).w;
                const int x = header.align == TextAlign::End
                                  ? room.right() - title - kArrow
                                  : std::min(room.x + title, room.right() - kArrow);
                drawArrow(cv, x + kArrow / 2, inner.y + m_headerH / 2, content->sort->direction);
                if (header.align == TextAlign::Start) {
                    room.w -= kArrow;
                }
            }
            drawCell(cv,
                     header.title,
                     theme.labelFont,
                     sorted ? theme.text : theme.textSecondary,
                     room,
                     header.align);
        }
        cv.fillRect(Rect{inner.x, inner.y + m_headerH - 1, inner.w, 1}, theme.border);
    }

    void drawArrow(Canvas& cv, int centerX, int centerY, detail::SortDirection direction) const {
        const float x = static_cast<float>(centerX);
        const float y = static_cast<float>(centerY);
        const float tip = direction == detail::SortDirection::Ascending ? -2.5f : 2.5f;
        cv.fillPolygon({{x - 4.f, y - tip}, {x + 4.f, y - tip}, {x, y + tip}}, theme.primary);
    }

    void drawRows(Canvas& cv, const Rect& area, const std::vector<Span>& columns) const {
        const int hovering = hovered ? hot().row : -1;
        const int first = m_scroll / m_rowH;
        const int last = std::min(rowCount(), (m_scroll + area.h + m_rowH - 1) / m_rowH);
        for (int row = first; row < last; ++row) {
            const int y = area.y + row * m_rowH - m_scroll;
            const Rect line{area.x, y, area.w, m_rowH};
            const RowStyle style = content->rowStyles.empty()
                                       ? RowStyle{}
                                       : content->rowStyles[static_cast<std::size_t>(row)];
            if (style.background) {
                cv.fillRect(line, *style.background);
            } else if (content->options.evenRows && row % 2 == 1) { // the first row is 0
                cv.fillRect(line, *content->options.evenRows);
            }
            if (row == content->selected) {
                cv.fillRect(line, theme.primary.withAlpha(48));
            }
            if (row == hovering) {
                cv.fillRect(line, hoverColor());
            }
            if (row > 0) {
                cv.fillRect(Rect{area.x, y, area.w, 1}, theme.border.withAlpha(110));
            }
            for (std::size_t column = 0; column < columns.size(); ++column) {
                const Span& span = columns[column];
                drawCell(cv,
                         cell(static_cast<std::size_t>(row), column),
                         theme.bodyFont,
                         style.color.value_or(theme.text),
                         Rect{span.x + kPadX, y, span.w - 2 * kPadX, m_rowH},
                         content->columns[column].align,
                         styleOf(static_cast<std::size_t>(row), column),
                         Rect{span.x, y + 1, span.w, m_rowH - 1}); // below the line
            }
        }
    }
};

// ---------------------------------------------------------------------------
// Table of the app's own objects: each column names its title and the field it
// shows.
//
//   struct Recording {
//       int id;
//       std::string name;
//       double minutes;
//       Quality quality;
//   };
//
//   auto opened = watch(std::optional<int>{});
//
//   return Table(opened, recordings, keyedBy(&Recording::id),
//                TableColumn("Name", &Recording::name),
//                TableColumn("Length (min)", &Recording::minutes, {.decimals = 1}),
//                TableColumn("Quality", &Recording::quality, qualityName));
//
// A click on a row writes its id to `opened`; so do the arrow keys, Page Up,
// Page Down, Home and End. A click on a header sorts by that column, a second
// one the other way round, a third one goes back to the order of the app.
//
// In place of a field, a column takes any function of a row. A number is
// aligned to the end; one with a fraction needs its number of decimals. Text
// sorts without regard to case (of A to Z only). A value that is neither text
// nor a whole number needs a function that gives its text, and still sorts as
// the value.
//
// A cell stands out when styledBy() names a function that gives its CellStyle,
// from the value of the column or from the whole row:
//
//   CellStyle qualityStyle(Quality quality) {
//       return quality == Quality::Draft ? CellStyle{.color = red, .border = red} : CellStyle{};
//   }
//
//   TableColumn("Quality", &Recording::quality, qualityName, styledBy(qualityStyle))
//
// Before the columns, styledBy() names a function that gives the RowStyle of a
// whole row:
//
//   Table(opened, recordings, keyedBy(&Recording::id), styledBy(recordingStyle),
//         TableColumn(...), ...)
//
// TableOptions, such as {.evenRows = lightGray}, go before that, and a Modifier
// after it. With a height, the rows scroll below the header. Without the State and the key, rows cannot be selected:
//
//   Table(recordings, Modifier{}.fillMaxWidth().height(300), TableColumn(...), ...)
//
// As with Tabs, the selected value and a function told about a choice go in
// place of the State, when the app keeps it itself.
//
// The table keeps the order for as long as it is on the screen.
// ---------------------------------------------------------------------------
struct NumberColumnOptions {
    int decimals = 0;
};

template <class StyleOf>
struct StyledBy {
    StyleOf styleOf; // from a value, or a row, to a CellStyle
};
template <class StyleOf>
[[nodiscard]] constexpr StyledBy<StyleOf> styledBy(StyleOf styleOf) {
    return {std::move(styleOf)};
}

namespace detail {
struct OwnText {}; // the value is text, or a whole number
struct NoStyle {}; // no cell stands out
} // namespace detail

template <class Field, class TextOf = detail::OwnText, class StyleOf = detail::NoStyle>
struct TableColumn {
    std::string title;
    Field field;
    TextOf textOf;
    StyledBy<StyleOf> style;

    constexpr TableColumn(std::string title_, Field field_, StyledBy<StyleOf> style_ = {})
        requires std::same_as<TextOf, detail::OwnText>
        : title(std::move(title_)), field(std::move(field_)), textOf{}, style(std::move(style_)) {}
    constexpr TableColumn(std::string title_,
                          Field field_,
                          TextOf textOf_,
                          StyledBy<StyleOf> style_ = {})
        : title(std::move(title_)), field(std::move(field_)), textOf(std::move(textOf_)),
          style(std::move(style_)) {}
};
template <class Field>
TableColumn(std::string, Field) -> TableColumn<Field>;
template <class Field, class StyleOf>
TableColumn(std::string, Field, StyledBy<StyleOf>) -> TableColumn<Field, detail::OwnText, StyleOf>;
template <class Field>
TableColumn(std::string, Field, NumberColumnOptions) -> TableColumn<Field, NumberColumnOptions>;
template <class Field, class StyleOf>
TableColumn(std::string, Field, NumberColumnOptions, StyledBy<StyleOf>)
    -> TableColumn<Field, NumberColumnOptions, StyleOf>;
template <class Field, class TextOf>
TableColumn(std::string, Field, TextOf) -> TableColumn<Field, TextOf>;
template <class Field, class TextOf, class StyleOf>
TableColumn(std::string, Field, TextOf, StyledBy<StyleOf>) -> TableColumn<Field, TextOf, StyleOf>;

namespace detail {

template <class T>
inline constexpr bool isTableColumn = false;
template <class Field, class TextOf, class StyleOf>
inline constexpr bool isTableColumn<TableColumn<Field, TextOf, StyleOf>> = true;

template <class T>
concept TextValue = std::convertible_to<const T&, std::string_view>;
template <class T>
concept WholeNumber =
    std::integral<T> && !std::same_as<T, bool> && !std::same_as<T, char> &&
    !std::same_as<T, wchar_t> && !std::same_as<T, char8_t> && !std::same_as<T, char16_t> &&
    !std::same_as<T, char32_t>;
template <class T>
concept OrderedValue = requires(const T& left, const T& right) {
    std::compare_weak_order_fallback(left, right);
};

constexpr char foldCase(char letter) {
    return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
}
constexpr std::weak_ordering compareText(std::string_view left, std::string_view right) {
    return std::lexicographical_compare_three_way(
        left.begin(), left.end(), right.begin(), right.end(), [](char one, char other) {
            return static_cast<unsigned char>(foldCase(one)) <=>
                   static_cast<unsigned char>(foldCase(other));
        });
}
template <class T>
constexpr std::weak_ordering compareValues(const T& left, const T& right) {
    if constexpr (TextValue<T>) {
        return compareText(left, right);
    } else {
        return std::compare_weak_order_fallback(left, right); // also puts NaN in its place
    }
}

template <class Rows>
using RowOf = std::ranges::range_reference_t<const Rows&>;

// What the column gives for a row, after checking that it can.
template <class Row, class Field, class TextOf, class StyleOf>
constexpr auto columnValue(const TableColumn<Field, TextOf, StyleOf>&) {
    static_assert(std::is_invocable_v<const Field&, Row>,
                  "miune: a TableColumn reads a field that the rows of this Table do not have.");
    if constexpr (std::is_invocable_v<const Field&, Row>) {
        using Value = std::remove_cvref_t<std::invoke_result_t<const Field&, Row>>;
        if constexpr (std::same_as<TextOf, OwnText>) {
            static_assert(!std::floating_point<Value>,
                          "miune: say how many decimals this TableColumn shows, such as "
                          "TableColumn(\"Speed\", &Ship::speed, {.decimals = 1}).");
            static_assert(std::floating_point<Value> || TextValue<Value> || WholeNumber<Value>,
                          "miune: this TableColumn needs a function that gives the text of its "
                          "value, such as TableColumn(\"State\", &Job::state, stateName).");
        } else if constexpr (std::same_as<TextOf, NumberColumnOptions>) {
            static_assert(std::floating_point<Value>,
                          "miune: only a number with a fraction has decimals.");
        } else {
            static_assert(std::is_invocable_r_v<std::string, const TextOf&, const Value&>,
                          "miune: the function of a TableColumn takes its value and returns a "
                          "std::string.");
        }
        static_assert(std::same_as<StyleOf, NoStyle> ||
                          std::is_invocable_r_v<CellStyle, const StyleOf&, const Value&> ||
                          std::is_invocable_r_v<CellStyle, const StyleOf&, Row>,
                      "miune: the function of styledBy() takes the value of its column, or the "
                      "whole row, and returns a CellStyle.");
        return std::type_identity<Value>{};
    }
}
template <class Row, class Column>
using ColumnValue = typename decltype(columnValue<Row>(std::declval<const Column&>()))::type;

template <class Value, class TextOf>
std::string cellText(const Value& value, const TextOf& textOf) {
    if constexpr (std::same_as<TextOf, NumberColumnOptions>) {
        return std::format("{:.{}f}", value, std::max(0, textOf.decimals));
    } else if constexpr (!std::same_as<TextOf, OwnText>) {
        return std::invoke(textOf, value);
    } else if constexpr (TextValue<Value>) {
        return std::string(std::string_view(value));
    } else {
        return std::to_string(value);
    }
}

inline CellStyle cellStyle(const auto& row, const auto& value, const auto& styleOf) {
    if constexpr (std::same_as<std::remove_cvref_t<decltype(styleOf)>, NoStyle>) {
        return {};
    } else if constexpr (std::is_invocable_v<decltype(styleOf), decltype(value)>) {
        return std::invoke(styleOf, value);
    } else {
        return std::invoke(styleOf, row);
    }
}

template <class Row, class Column>
TableHeader tableHeader(const Column& column) {
    using Value = ColumnValue<Row, Column>;
    return {column.title,
            std::is_arithmetic_v<Value> && !std::same_as<Value, bool> ? TextAlign::End
                                                                      : TextAlign::Start,
            OrderedValue<Value>};
}

// Sorts rows, given as iterators, by the values of a column. Equal ones keep
// their order, in both directions.
template <class Iterator, class Column>
void sortRows(std::vector<Iterator>& rows, const Column& column, SortDirection direction) {
    using Value = ColumnValue<std::iter_reference_t<Iterator>, Column>;
    if constexpr (OrderedValue<Value>) {
        std::ranges::stable_sort(rows, [&](const Iterator& left, const Iterator& right) {
            const std::weak_ordering order = compareValues<Value>(
                std::invoke(column.field, *left), std::invoke(column.field, *right));
            return direction == SortDirection::Ascending ? order < 0 : order > 0;
        });
    }
}

// The rows in the order they are shown, and the content but for the selection.
template <class Call, class Rows, class RowStyleOf, class... Columns>
auto tableContent(const Rows& rows,
                  TableOptions options,
                  const RowStyleOf& rowStyleOf,
                  const Columns&... columns) {
    using Iterator = std::ranges::iterator_t<const Rows>;
    const auto sort = keepForCall<State<std::optional<TableSort>>, Call>(std::optional<TableSort>{});

    std::vector<Iterator> shown;
    for (Iterator row = std::ranges::begin(rows); row != std::ranges::end(rows); ++row) {
        shown.push_back(row);
    }
    TableContent content;
    content.columns = {tableHeader<RowOf<Rows>>(columns)...};
    content.options = options;
    content.sort = sort.value();
    if (content.sort) {
        std::size_t position = 0;
        ((position++ == content.sort->column
              ? sortRows(shown, columns, content.sort->direction)
              : void()),
         ...);
    }
    content.rows.reserve(shown.size());
    for (const Iterator& row : shown) {
        content.rows.push_back({cellText<ColumnValue<RowOf<Rows>, Columns>>(
            std::invoke(columns.field, *row), columns.textOf)...});
    }
    if constexpr (!(std::same_as<decltype(columns.style), StyledBy<NoStyle>> && ...)) {
        content.styles.reserve(shown.size());
        for (const Iterator& row : shown) {
            content.styles.push_back({cellStyle(
                *row, std::invoke(columns.field, *row), columns.style.styleOf)...});
        }
    }
    if constexpr (!std::same_as<RowStyleOf, NoStyle>) {
        constexpr bool takesRow = std::is_invocable_r_v<RowStyle, const RowStyleOf&, RowOf<Rows>>;
        static_assert(takesRow,
                      "miune: the function of styledBy() before the columns takes a row and "
                      "returns a RowStyle. For a CellStyle, put it in a TableColumn.");
        if constexpr (takesRow) {
            for (const Iterator& row : shown) {
                content.rowStyles.push_back(std::invoke(rowStyleOf, *row));
            }
        }
    }
    content.onSort = [sort](std::size_t column) { sort.set(nextSort(sort.value(), column)); };
    return std::pair{std::move(content), std::move(shown)};
}

template <class Call, class T, class Rows, class Key, class RowStyleOf, class... Columns>
Element selectTable(const T& selected,
                    std::function<void(T)> onSelect,
                    const Rows& rows,
                    const Key& key,
                    TableOptions options,
                    const RowStyleOf& rowStyleOf,
                    Modifier m,
                    const Columns&... columns) {
    auto [content, shown] = tableContent<Call>(rows, options, rowStyleOf, columns...);
    std::vector<T> keys;
    keys.reserve(shown.size());
    for (const auto& row : shown) {
        keys.push_back(std::invoke(key, *row));
    }
    const auto found = std::ranges::find(keys, selected);
    content.selected = found == keys.end() ? -1 : static_cast<int>(found - keys.begin());

    auto& revealed = keepForCall<std::optional<T>, Call>(std::nullopt);
    content.revealSelected = !revealed || !(*revealed == selected);
    revealed.emplace(selected);

    content.onSelect = [keys = std::move(keys), onSelect = std::move(onSelect)](int row) {
        onSelect(keys[static_cast<std::size_t>(row)]);
    };
    return Element(std::make_unique<TableNode>(std::move(m), std::move(content)));
}

template <class Rows, class Key, class T>
concept KeyOf = std::ranges::forward_range<const Rows&> && std::equality_comparable<T> &&
                std::is_invocable_r_v<T, const Key&, RowOf<Rows>>;

// What ends a call of Table: the columns. A styledBy() for the rows, a Modifier
// or both may be before them.
template <class First, class... Rest>
inline constexpr bool isTableEnd = isTableColumn<First> && (isTableColumn<Rest> && ...);
template <class... Rest>
inline constexpr bool isTableEnd<Modifier, Rest...> =
    sizeof...(Rest) > 0 && (isTableColumn<Rest> && ...);
template <class StyleOf, class... Rest>
inline constexpr bool isTableEnd<StyledBy<StyleOf>, Rest...> = false;
template <class StyleOf, class Next, class... Rest>
inline constexpr bool isTableEnd<StyledBy<StyleOf>, Next, Rest...> = isTableEnd<Next, Rest...>;
template <class... End>
concept TableEnd = sizeof...(End) > 0 && isTableEnd<End...>;

// Calls make(rowStyleOf, modifier, columns...).
template <class Make, class RowStyleOf, class First, class... Rest>
Element withModifier(const Make& make, const RowStyleOf& rowStyleOf, First first, Rest... rest) {
    if constexpr (std::same_as<First, Modifier>) {
        return make(rowStyleOf, std::move(first), rest...);
    } else {
        return make(rowStyleOf, Modifier{}.fillMaxWidth(), first, rest...);
    }
}
template <class Make, class... End>
Element withTableEnd(const Make& make, End... end) {
    return withModifier(make, NoStyle{}, std::move(end)...);
}
template <class Make, class StyleOf, class... End>
Element withTableEnd(const Make& make, StyledBy<StyleOf> style, End... end) {
    return withModifier(make, style.styleOf, std::move(end)...);
}

} // namespace detail

// Call is another type for each call in the code, which tells them apart.
template <class Call = decltype([] {}), std::ranges::forward_range Rows, class... End>
    requires detail::TableEnd<End...>
Element Table(const Rows& rows, TableOptions options, End... end) {
    return detail::withTableEnd(
        [&](const auto& rowStyleOf, Modifier m, const auto&... columns) {
            return Element(std::make_unique<TableNode>(
                std::move(m),
                std::move(detail::tableContent<Call>(rows, options, rowStyleOf, columns...).first)));
        },
        std::move(end)...);
}
template <class Call = decltype([] {}), std::ranges::forward_range Rows, class... End>
    requires detail::TableEnd<End...>
Element Table(const Rows& rows, End... end) {
    return Table<Call>(rows, TableOptions{}, std::move(end)...);
}

template <class Call = decltype([] {}), class T, class Rows, class Key, class... End>
    requires(detail::KeyOf<Rows, Key, T> && detail::TableEnd<End...>)
Element Table(T selected,
              std::type_identity_t<std::function<void(T)>> onSelect,
              const Rows& rows,
              KeyedBy<Key> key,
              TableOptions options,
              End... end) {
    return detail::withTableEnd(
        [&](const auto& rowStyleOf, Modifier m, const auto&... columns) {
            return detail::selectTable<Call, T>(selected,
                                                std::move(onSelect),
                                                rows,
                                                key.projection,
                                                options,
                                                rowStyleOf,
                                                std::move(m),
                                                columns...);
        },
        std::move(end)...);
}
template <class Call = decltype([] {}), class T, class Rows, class Key, class... End>
    requires(detail::KeyOf<Rows, Key, T> && detail::TableEnd<End...>)
Element Table(T selected,
              std::type_identity_t<std::function<void(T)>> onSelect,
              const Rows& rows,
              KeyedBy<Key> key,
              End... end) {
    return Table<Call>(std::move(selected),
                       std::move(onSelect),
                       rows,
                       std::move(key),
                       TableOptions{},
                       std::move(end)...);
}

template <class Call = decltype([] {}), class T, class Rows, class Key, class... End>
    requires(detail::KeyOf<Rows, Key, T> && detail::TableEnd<End...>)
Element Table(
    State<T> selected, const Rows& rows, KeyedBy<Key> key, TableOptions options, End... end) {
    return Table<Call>(
        selected.value(),
        [selected](T value) { selected.set(std::move(value)); },
        rows,
        std::move(key),
        options,
        std::move(end)...);
}
template <class Call = decltype([] {}), class T, class Rows, class Key, class... End>
    requires(detail::KeyOf<Rows, Key, T> && detail::TableEnd<End...>)
Element Table(State<T> selected, const Rows& rows, KeyedBy<Key> key, End... end) {
    return Table<Call>(
        std::move(selected), rows, std::move(key), TableOptions{}, std::move(end)...);
}

template <class T, class Rows, class Key, class... Rest>
    requires detail::KeyOf<Rows, Key, T>
Element Table(State<T>, const Rows&, Key, Rest&&...) {
    static_assert(sizeof(Key) == 0,
                  "miune: say what identifies a row, Table(selected, items, keyedBy(&Item::id), "
                  "TableColumn(...), ...).");
    return Element::none();
}

// ---------------------------------------------------------------------------
// Table of plain text, for a few fixed rows that are not objects of the app:
// each column names its title and where its text goes; each row lists its
// cells, left to right.
//
//   Table({{"Zig-zag 10/10"}, {"Trial", TextAlign::End}, {"Model", TextAlign::End}},
//         {{"First overshoot", "8.8°", "8.8°"},
//          {"Second overshoot", "8.1°", "17.8°"}},
//         Modifier{}.fillMaxWidth())
// ---------------------------------------------------------------------------
namespace detail {
inline TableContent plainTable(std::vector<TextColumn> columns,
                               std::vector<std::vector<std::string>> rows) {
    TableContent content;
    content.rows = std::move(rows);
    for (TextColumn& column : columns) {
        content.columns.push_back({std::move(column.title), column.align});
    }
    return content;
}
} // namespace detail

inline Element Table(std::vector<TextColumn> columns,
                     std::vector<std::vector<std::string>> rows,
                     Modifier m = {}) {
    return Element(std::make_unique<TableNode>(
        std::move(m), detail::plainTable(std::move(columns), std::move(rows))));
}

// Classic API.
inline void Table(ComposeScope& s,
                  std::vector<TextColumn> columns,
                  std::vector<std::vector<std::string>> rows,
                  const Modifier& m = {}) {
    s.emit<TableNode>(m, detail::plainTable(std::move(columns), std::move(rows)));
}

} // namespace v1
} // namespace miune
