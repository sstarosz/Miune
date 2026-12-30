// Miune — tests for Table.

#include <array>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "miune/core/element.hpp"
#include "miune/core/table.hpp"
#include "miune/core/widgets.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;
using test::Scene;

namespace {

struct Runner {
    int passed = 0;
    int failed = 0;
    void check(bool ok, const char* expr, const char* file, int line) {
        if (ok) {
            ++passed;
        } else {
            ++failed;
            std::printf("  FAIL %s:%d  %s\n", file, line, expr);
        }
    }
};
static Runner g_runner;
#define CHECK(cond) g_runner.check(!!(cond), #cond, __FILE__, __LINE__)

// The drawn text, with where it is and its font.
const test::DrawCall* find(const Scene& s, const std::string& text) {
    for (const test::DrawCall& c : s.canvas.calls)
        if (c.kind == test::DrawCall::Kind::Text && c.text == text) return &c;
    return nullptr;
}

Element Overshoots() {
    return Table({{"Zig-zag"}, {"Trial", TextAlign::End}, {"Model", TextAlign::End}},
                 {{"First overshoot", "8.8", "8.8"}, {"Second overshoot", "8.1", "17.8"}},
                 Modifier{}.fillMaxWidth());
}

void test_columns_line_up() {
    Scene s(elementRoot(Overshoots), 400, 300);
    CHECK(s.errors.empty());
    const auto* first = find(s, "First overshoot");
    const auto* second = find(s, "Second overshoot");
    const auto* header = find(s, "Zig-zag");
    CHECK(first && second && header);
    if (!first || !second || !header) return;
    CHECK(first->rect.x == second->rect.x && first->rect.x == header->rect.x); // start aligned
    // End aligned: the right edges of "8.8", "17.8" and "Model" meet.
    const auto right = [&](const std::string& t) {
        const auto* c = find(s, t);
        return c ? static_cast<int>(c->rect.right()) : -1;
    };
    CHECK(right("Model") == 400 - 10);
    CHECK(right("17.8") == 400 - 10);
    const auto* model = find(s, "17.8");
    const auto* trialHeader = find(s, "Trial");
    CHECK(model && trialHeader);
    // The rows go down, below the header.
    CHECK(header->rect.y < first->rect.y && first->rect.y < second->rect.y);
    // The header in the label font, the cells in the body font.
    CHECK(header->font == Theme::Light().labelFont);
    CHECK(first->font == Theme::Light().bodyFont);
    std::printf("ok: columns line up\n");
}

void test_size() {
    // Without fillMaxWidth: as wide as the columns, 7 per character plus 20.
    Scene s(elementRoot([]() -> Element {
                return Table({{"ab"}, {"c", TextAlign::End}}, {{"abcd", "1"}, {"x"}});
            }),
            400,
            300);
    const Node* t = s.composer.rootNode();
    CHECK(t->bounds.w == (28 + 20) + (7 + 20));
    CHECK(t->bounds.h == 3 * (14 + 12));
    CHECK(find(s, "x")); // a short row leaves the rest empty
    std::printf("ok: a table is as large as its cells\n");
}

void test_center() {
    Scene s(elementRoot([]() -> Element {
                return Table({{"ab"}, {"head", TextAlign::Center}}, {{"abcd", "1"}});
            }),
            400,
            300);
    const auto* header = find(s, "head");
    const auto* value = find(s, "1");
    CHECK(header && value);
    CHECK(value->rect.x == header->rect.x + (4 * 7 - 7) / 2);
    std::printf("ok: a column can be centered\n");
}

// ---- a table of objects ---------------------------------------------------
enum class Quality { Draft, Good };

struct Recording {
    int id = 0;
    std::string name;
    double minutes = 0;
    int takes = 0;
    Quality quality = Quality::Draft;
};

std::string qualityName(Quality quality) { return quality == Quality::Good ? "good" : "draft"; }

const std::vector<Recording> kRecordings = {{7, "Rain", 12.25, 3, Quality::Good},
                                            {4, "birds", 3.5, 12, Quality::Draft},
                                            {9, "Train", 48, 3, Quality::Good}};

// The names in the order they are drawn, top to bottom.
std::vector<std::string> shownNames(const Scene& s) {
    std::vector<std::string> found;
    for (const std::string& text : s.canvas.texts()) {
        for (const Recording& recording : kRecordings) {
            if (recording.name == text) found.push_back(text);
        }
    }
    return found;
}
using Names = std::vector<std::string>;

const TableNode& tableOf(const Scene& s) {
    return static_cast<const TableNode&>(*s.nodes(NodeKind::Table).at(0));
}

void test_columns_show_fields() {
    Scene s(elementRoot([]() -> Element {
                return Table(kRecordings,
                             TableColumn("Name", &Recording::name),
                             TableColumn("Minutes", &Recording::minutes, {.decimals = 1}),
                             TableColumn("Takes", &Recording::takes),
                             TableColumn("Quality", &Recording::quality, qualityName),
                             TableColumn("Per take",
                                         [](const Recording& r) { return r.minutes / r.takes; },
                                         {.decimals = 2}));
            }),
            600,
            300);
    CHECK(s.errors.empty());
    CHECK((shownNames(s) == Names{"Rain", "birds", "Train"}));
    CHECK(s.canvas.findText("48.0") && s.canvas.findText("12"));
    CHECK(s.canvas.findText("draft") && s.canvas.findText("16.00"));
    // Text starts at the start of its column; numbers end at its end.
    CHECK(find(s, "Name")->rect.x == find(s, "Rain")->rect.x);
    CHECK(find(s, "Quality")->rect.x == find(s, "good")->rect.x);
    CHECK(find(s, "Minutes")->rect.right() == find(s, "48.0")->rect.right());
    CHECK(find(s, "Takes")->rect.right() == find(s, "12")->rect.right());
    // As wide as its room, unless a Modifier says otherwise.
    CHECK(tableOf(s).bounds.w == 600);
    std::printf("ok: columns show fields\n");
}

void test_sort() {
    Scene s(elementRoot([]() -> Element {
                return Table(kRecordings,
                             TableColumn("Name", &Recording::name),
                             TableColumn("Minutes", &Recording::minutes, {.decimals = 1}),
                             TableColumn("Takes", &Recording::takes),
                             TableColumn("Quality", &Recording::quality, qualityName));
            }),
            600,
            300);
    const auto sortBy = [&s](const char* title) {
        s.clickText(title);
        s.frame();
        return shownNames(s);
    };
    // By the value, not its text: "12.2" comes before "3.5" as text.
    CHECK((sortBy("Minutes") == Names{"birds", "Rain", "Train"}));
    CHECK(s.canvas.of(test::DrawCall::Kind::Polygon).size() == 1); // the arrow
    CHECK((sortBy("Minutes") == Names{"Train", "Rain", "birds"}));
    CHECK((sortBy("Minutes") == Names{"Rain", "birds", "Train"})); // the app's order
    CHECK(s.canvas.of(test::DrawCall::Kind::Polygon).empty());
    CHECK((sortBy("Name") == Names{"birds", "Rain", "Train"})); // without regard to case
    // Another column starts over; equal rows keep the app's order, both ways.
    CHECK((sortBy("Takes") == Names{"Rain", "Train", "birds"}));
    CHECK((sortBy("Takes") == Names{"birds", "Rain", "Train"}));
    // By the order of the enum, not by its text.
    CHECK((sortBy("Quality") == Names{"birds", "Rain", "Train"}));
    // The title stays where it is when the arrow comes.
    const float before = find(s, "Takes")->rect.x;
    sortBy("Takes");
    CHECK(find(s, "Takes")->rect.x == before);
    CHECK(s.canvas.clipsBalanced() && s.errors.empty());
    std::printf("ok: a click on a header sorts\n");
}

void test_values_with_no_order() {
    struct Shade {
        int level = 0;
    };
    struct Paint {
        std::string name;
        Shade shade;
    };
    const std::vector<Paint> paints = {{"b", {2}}, {"a", {1}}};
    Scene s(elementRoot([&]() -> Element {
                return Table(paints,
                             TableColumn("Name", &Paint::name),
                             TableColumn("Shade", &Paint::shade, [](const Shade& shade) {
                                 return "#" + std::to_string(shade.level);
                             }));
            }),
            400,
            300);
    s.clickText("Shade");
    s.frame();
    CHECK(find(s, "b")->rect.y < find(s, "a")->rect.y);
    s.clickText("Name");
    s.frame();
    CHECK(find(s, "a")->rect.y < find(s, "b")->rect.y);
    std::printf("ok: a column with no order does not sort\n");
}

void test_select() {
    const auto opened = State<std::optional<int>>(std::nullopt);
    Scene s(elementRoot([opened]() -> Element {
                return Table(opened,
                             kRecordings,
                             keyedBy(&Recording::id),
                             TableColumn("Name", &Recording::name),
                             TableColumn("Takes", &Recording::takes));
            }),
            400,
            300);
    CHECK(tableOf(s).content->selected == -1);
    s.clickText("Train");
    s.frame();
    CHECK(opened.value() == 9);
    CHECK(tableOf(s).content->selected == 2);
    // The selection stays with its row when the order changes.
    s.clickText("Name");
    s.clickText("Name");
    s.frame();
    CHECK((shownNames(s) == Names{"Train", "Rain", "birds"}));
    CHECK(opened.value() == 9 && tableOf(s).content->selected == 0);
    // The keys follow the order on the screen.
    s.composer.handleKeyDown(Key::Down);
    s.frame();
    CHECK(opened.value() == 7);
    s.composer.handleKeyDown(Key::End);
    s.frame();
    CHECK(opened.value() == 4);
    s.composer.handleKeyDown(Key::Down);
    CHECK(opened.value() == 4);
    s.composer.handleKeyDown(Key::Home);
    CHECK(opened.value() == 9);
    // Below the last row there is nothing to select.
    s.frame();
    s.click(50, 290);
    CHECK(opened.value() == 9);
    // A press on one row and a release on another selects neither.
    s.composer.handleMouseDown(50, 26 + 13);
    s.composer.handleMouseUp(50, 2 * 26 + 13);
    CHECK(opened.value() == 9);
    std::printf("ok: a click or a key selects a row\n");
}

void test_app_keeps_selection() {
    int asked = 0;
    Scene s(elementRoot([&asked]() -> Element {
                return Table(4,
                             [&asked](int id) { asked = id; },
                             kRecordings,
                             keyedBy(&Recording::id),
                             Modifier{}.width(300),
                             TableColumn("Name", &Recording::name));
            }),
            400,
            300);
    CHECK(tableOf(s).content->selected == 1);
    s.clickText("birds"); // is selected already
    CHECK(asked == 0);
    s.clickText("Rain");
    s.frame();
    CHECK(asked == 7);
    CHECK(tableOf(s).content->selected == 1);
    CHECK(tableOf(s).bounds.w == 300);
    std::printf("ok: the app may keep the selection\n");
}

struct Reading {
    int number = 0;
};
std::vector<Reading> readings(int count) {
    std::vector<Reading> all;
    for (int number = 0; number < count; ++number) all.push_back({number});
    return all;
}

void test_scroll() {
    const auto chosen = State<int>(500);
    Scene s(elementRoot([chosen]() -> Element {
                return Table(chosen,
                             readings(1000),
                             keyedBy(&Reading::number),
                             Modifier{}.fillMaxWidth().height(26 * 6),
                             TableColumn("Number", &Reading::number));
            }),
            400,
            300);
    const auto see = [&s](const char* text) { return s.canvas.findText(text) != nullptr; };
    // The selected row is in sight from the start. Only the rows in sight are drawn.
    CHECK(see("500") && s.canvas.texts().size() <= 7);
    s.composer.handleMouseWheel(50, 60, -1.f);
    const int scrolled = tableOf(s).scroll();
    s.frame();
    CHECK(scrolled > 496 * 26 && see("Number")); // the header stays
    // A selected row out of sight does not hold the scrolling back.
    for (int notch = 0; notch < 20; ++notch) s.composer.handleMouseWheel(50, 60, -1.f);
    s.frame();
    CHECK(!see("500"));
    // Unless the app selects another one.
    chosen.set(2);
    s.frame();
    CHECK(see("2") && tableOf(s).scroll() == 2 * 26);
    s.click(50, 40);
    s.composer.handleKeyDown(Key::PageDown);
    s.frame();
    CHECK(chosen.value() == 6 && see("6"));
    s.composer.handleKeyDown(Key::End);
    s.frame();
    CHECK(see("999") && tableOf(s).scroll() == tableOf(s).maxScroll());
    // Sorting starts at the top.
    s.clickText("Number");
    s.frame();
    CHECK(tableOf(s).scroll() == 0 && see("0"));
    // The scrollbar, not a row, takes a press at the edge.
    s.composer.handleMouseMove(396, 26 + 10);
    s.composer.handleMouseDown(396, 26 + 10);
    s.composer.handleMouseMove(396, 26 * 6 + 50);
    s.composer.handleMouseUp(396, 26 * 6 + 50);
    s.frame();
    CHECK(chosen.value() == 999 && tableOf(s).scroll() == tableOf(s).maxScroll());
    CHECK(s.canvas.clipsBalanced() && s.errors.empty());
    std::printf("ok: rows scroll below the header\n");
}

CellStyle qualityStyle(Quality quality) {
    if (quality == Quality::Good) return {};
    return {.color = Color{1, 2, 3}, .background = Color{4, 5, 6}, .border = Color{7, 8, 9}};
}

void test_cells_stand_out() {
    using Kind = test::DrawCall::Kind;
    using Box = std::array<int, 4>; // x, y, width, height
    const Color stripe{10, 20, 30};
    Scene s(elementRoot([stripe]() -> Element {
                return Table(kRecordings,
                             {.evenRows = stripe},
                             TableColumn("Name", &Recording::name),
                             TableColumn("Takes", &Recording::takes, styledBy([](const Recording& r) {
                                 return r.id == 9 ? CellStyle{.color = Color{9, 9, 9},
                                                       .background = Color{8, 8, 8},
                                                       .area = CellArea::WholeCell}
                                           : CellStyle{};
                             })),
                             TableColumn("Quality",
                                         &Recording::quality,
                                         qualityName,
                                         styledBy(qualityStyle)));
            }),
            400,
            300);
    const auto colored = [&s](Kind kind, Color color) {
        std::vector<Box> found;
        for (const test::DrawCall& call : s.canvas.of(kind)) {
            if (call.color == color) {
                found.push_back({static_cast<int>(call.rect.x),
                                 static_cast<int>(call.rect.y),
                                 static_cast<int>(call.rect.w),
                                 static_cast<int>(call.rect.h)});
            }
        }
        return found;
    };
    // The frame is around the text of the one draft, inside of its row.
    const auto* draft = find(s, "draft");
    CHECK(draft && draft->color == (Color{1, 2, 3}));
    const std::vector<Box> frames = colored(Kind::FillRoundedRect, Color{4, 5, 6});
    CHECK(frames.size() == 1 && colored(Kind::StrokeRoundedRect, Color{7, 8, 9}) == frames);
    CHECK(frames.at(0)[0] < draft->rect.x && frames.at(0)[0] + frames.at(0)[2] > draft->rect.right());
    CHECK(frames.at(0)[1] > 2 * 26 && frames.at(0)[1] + frames.at(0)[3] < 3 * 26);
    CHECK(find(s, "good")->color == Theme::Light().text);
    // By the whole row: only one of the two threes.
    CHECK(find(s, "12")->color == Theme::Light().text);
    CHECK(colored(Kind::Text, Color{9, 9, 9}).size() == 1);
    // From where the column before it ends to where the next one starts, in the third row.
    const std::vector<Box> whole = colored(Kind::FillRoundedRect, Color{8, 8, 8});
    CHECK(whole.size() == 1 && whole.at(0)[1] == 3 * 26 + 1 && whole.at(0)[3] == 25);
    CHECK(whole.at(0)[0] + whole.at(0)[2] == find(s, "Quality")->rect.x - 10);
    // Every second row, by its place on the screen: the same one when the order changes.
    CHECK((colored(Kind::FillRect, stripe) == std::vector<Box>{{0, 2 * 26, 400, 26}}));
    s.clickText("Name");
    s.frame();
    CHECK((colored(Kind::FillRect, stripe) == std::vector<Box>{{0, 2 * 26, 400, 26}}));
    std::printf("ok: a cell stands out, and so does every second row\n");
}

void test_row_stands_out() {
    const Color stripe{10, 20, 30};
    const Color red{200, 0, 0};
    const auto style = [red](const Recording& recording) {
        return recording.minutes < 20 ? RowStyle{.color = red, .background = red.withAlpha(40)}
                                      : RowStyle{};
    };
    Scene s(elementRoot([=]() -> Element {
                return Table(kRecordings,
                             {.evenRows = stripe},
                             styledBy(style),
                             Modifier{}.width(300),
                             TableColumn("Name", &Recording::name),
                             TableColumn("Quality",
                                         &Recording::quality,
                                         qualityName,
                                         styledBy(qualityStyle)));
            }),
            400,
            300);
    std::vector<int> tinted;
    for (const test::DrawCall& call : s.canvas.of(test::DrawCall::Kind::FillRect)) {
        CHECK(!(call.color == stripe)); // the second row has a color of its own
        if (call.color == red.withAlpha(40)) {
            CHECK(call.rect.w == 300);
            tinted.push_back(static_cast<int>(call.rect.y));
        }
    }
    CHECK((tinted == std::vector<int>{26, 2 * 26}));
    CHECK(find(s, "Rain")->color == red && find(s, "Train")->color == Theme::Light().text);
    CHECK(find(s, "draft")->color == (Color{1, 2, 3})); // the style of a cell goes first
    std::printf("ok: a whole row stands out\n");
}

void test_narrow_table() {
    // "Length in km" wants 12 * 7 + 14 + 20 = 118; its number needs 4 * 7 + 20 = 48.
    struct River {
        std::string name;
        std::string continent;
        int length = 0;
    };
    const std::vector<River> rivers = {{"Yellow River", "Asia", 1234}};
    const auto at = [&](int width) {
        return Scene(elementRoot([rivers]() -> Element {
                         return Table(rivers,
                                      TableColumn("Name", &River::name),
                                      TableColumn("Continent", &River::continent),
                                      TableColumn("Length in km", &River::length));
                     }),
                     width,
                     200);
    };
    // The title of the numbers and the texts give way; the number is whole.
    const Scene narrow = at(230);
    CHECK(narrow.canvas.findText("1234") && find(narrow, "1234")->rect.right() == 230 - 10);
    CHECK(narrow.canvas.findText("Asia"));
    CHECK(!narrow.canvas.findText("Length in km"));
    // Every column keeps a part, in order, inside of the table.
    for (const int width : {100, 150, 190, 230, 280}) {
        const Scene s = at(width);
        const std::vector<test::DrawCall> texts = s.canvas.of(test::DrawCall::Kind::Text);
        CHECK(texts.size() == 6);
        for (std::size_t i = 0; i + 1 < texts.size(); ++i) {
            CHECK(i == 2 || texts[i].rect.x < texts[i + 1].rect.x);
        }
        CHECK(texts.back().rect.x < width && s.canvas.clipsBalanced());
    }
    std::printf("ok: a narrow table shows a part of every column\n");
}

void test_room_for_the_scrollbar() {
    const auto edge = [](int height) {
        Scene s(elementRoot([height]() -> Element {
                    return Table(readings(10),
                                 Modifier{}.fillMaxWidth().height(height),
                                 TableColumn("Number", &Reading::number));
                }),
                400,
                400);
        return std::pair{find(s, "1")->rect.right(), find(s, "Number")->rect.right()};
    };
    CHECK((edge(26 * 11) == std::pair{390.f, 390.f})); // all rows in sight: no scrollbar
    CHECK((edge(26 * 5) == std::pair{382.f, 382.f}));
    std::printf("ok: numbers keep clear of the scrollbar\n");
}

void test_short_table_leaves_the_wheel() {
    Scene s(elementRoot([]() -> Element {
                return ScrollColumn(Modifier{}.fillMaxWidth().height(100),
                                    Table(kRecordings, TableColumn("Name", &Recording::name)),
                                    Spacer(Modifier{}.height(500)));
            }),
            400,
            300);
    s.composer.handleMouseWheel(50, 60, -1.f);
    s.frame();
    CHECK(tableOf(s).bounds.y < 0);
    std::printf("ok: a table with all rows in sight leaves the wheel to what is around it\n");
}

void test_no_rows() {
    Scene s(elementRoot([]() -> Element {
                return Table(State<int>(0),
                             std::vector<Recording>{},
                             keyedBy(&Recording::id),
                             TableColumn("Name", &Recording::name));
            }),
            400,
            300);
    s.composer.handleKeyDown(Key::Tab);
    s.composer.handleKeyDown(Key::Down);
    s.click(50, 40);
    s.clickText("Name");
    s.frame();
    CHECK(s.canvas.findText("Name") && s.errors.empty());
    std::printf("ok: a table with no rows shows its header\n");
}

// ---- checked while compiling ----------------------------------------------
using detail::compareText;
using detail::nextSort;
using detail::SortDirection;
using detail::TableSort;
static_assert(nextSort({}, 1) == TableSort{1, SortDirection::Ascending});
static_assert(nextSort(TableSort{1, SortDirection::Ascending}, 1) ==
              TableSort{1, SortDirection::Descending});
static_assert(nextSort(TableSort{1, SortDirection::Descending}, 1) == std::nullopt);
static_assert(nextSort(TableSort{1, SortDirection::Descending}, 0) ==
              TableSort{0, SortDirection::Ascending});
static_assert(compareText("apple", "Banana") < 0 && compareText("a", "A") == 0);
static_assert(compareText("Zoo", "\xC5\x81") < 0); // letters past ASCII come last

} // namespace

int main() {
    test_center();
    test_columns_line_up();
    test_size();
    test_columns_show_fields();
    test_sort();
    test_values_with_no_order();
    test_select();
    test_app_keeps_selection();
    test_scroll();
    test_short_table_leaves_the_wheel();
    test_no_rows();
    test_cells_stand_out();
    test_row_stands_out();
    test_narrow_table();
    test_room_for_the_scrollbar();
    std::printf("Table tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
