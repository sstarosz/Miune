// Miune — tests for Text that wraps to its width, or ends in "…".

#include <algorithm>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "miune/core/element.hpp"
#include "miune/core/row_widths.hpp"
#include "miune/core/text_lines.hpp"
#include "miune/core/widgets.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;
using test::Scene;

namespace {

struct Runner {
    int passed = 0;
    int failed = 0;
    void check(bool ok, const char *expr, const char *file, int line) {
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

// One unit wide per character, so a width counts characters.
constexpr int characters(std::string_view line) {
    return static_cast<int>(std::ranges::count_if(
        line, [](char c) { return !utf8IsContinuation(static_cast<std::uint8_t>(c)); }));
}

constexpr bool breaksInto(std::string_view text, int width, std::optional<int> maxLines,
                          std::initializer_list<std::string_view> expected) {
    return std::ranges::equal(detail::breakLines(text, width, maxLines, characters), expected);
}

constexpr auto kAll = std::nullopt;

// Between words; the space at the break is left out.
static_assert(breaksInto("one two three", 13, kAll, {"one two three"}));
static_assert(breaksInto("one two three", 12, kAll, {"one two", "three"}));
static_assert(breaksInto("one two three", 7, kAll, {"one two", "three"}));
static_assert(breaksInto("one two three", 6, kAll, {"one", "two", "three"}));
static_assert(breaksInto("one   two", 5, kAll, {"one", "two"}));
static_assert(breaksInto("one two   ", 7, kAll, {"one two"}));
static_assert(breaksInto("", 5, kAll, {""}));

// A newline always breaks, and an indent stays.
static_assert(breaksInto("a\nb", 9, kAll, {"a", "b"}));
static_assert(breaksInto("a\r\n\n  b", 9, kAll, {"a", "", "  b"}));
static_assert(breaksInto("a\n", 9, kAll, {"a", ""}));

// A word wider than the line breaks between characters, never inside of one.
static_assert(breaksInto("abcdefgh", 3, kAll, {"abc", "def", "gh"}));
static_assert(breaksInto("ab cdefgh", 4, kAll, {"ab", "cdef", "gh"}));
static_assert(breaksInto("  abcdef", 4, kAll, {"  ab", "cdef"}));
static_assert(breaksInto("\u017c\u00f3\u0142\u0107", 3, kAll, {"\u017c\u00f3\u0142", "\u0107"}));
static_assert(breaksInto("\u017c\u00f3", 0, kAll, {"\u017c", "\u00f3"}));

// A no-break space keeps a number with its unit.
static_assert(breaksInto("at 12\u00a0kn", 6, kAll, {"at", "12\u00a0kn"}));

// After a hyphen or a slash between words, at the last place that fits.
static_assert(breaksInto("harbour-approach-chart", 18, kAll, {"harbour-approach-", "chart"}));
static_assert(breaksInto("north/south", 7, kAll, {"north/", "south"}));
static_assert(breaksInto("a well-known way", 7, kAll, {"a well-", "known", "way"}));
static_assert(breaksInto("łódź-żuraw", 6, kAll, {"łódź-", "żuraw"}));
static_assert(breaksInto("at 12 km/h", 8, kAll, {"at 12", "km/h"}));
static_assert(breaksInto("an e-mail", 6, kAll, {"an", "e-mail"}));
static_assert(breaksInto("on 2026-12-25", 10, kAll, {"on", "2026-12-25"}));
static_assert(breaksInto("see https://x.org", 14, kAll, {"see", "https://x.org"}));
static_assert(breaksInto("from -5 to", 6, kAll, {"from", "-5 to"}));
static_assert(breaksInto("ab--cd", 4, kAll, {"ab--", "cd"}));

// How a Row that is too narrow shares its width: the widest give way first.
constexpr int limitOf(std::initializer_list<detail::ChildWidth> children, int room) {
    return detail::commonLimit(std::span(children.begin(), children.size()), room);
}
static_assert(limitOf({{300, 0}, {40, 0}}, 200) == 160);
static_assert(limitOf({{300, 0}, {300, 0}}, 200) == 100);
static_assert(limitOf({{300, 0}, {80, 80}}, 200) == 120);  // a button keeps its width
static_assert(limitOf({{300, 40}, {180, 180}}, 200) == 0); // no room: as narrow as can be

// The last line ends in "…" when there is more.
static_assert(breaksInto("one two three", 13, 1, {"one two three"}));
static_assert(breaksInto("one two three", 12, 1, {"one two thr\u2026"}));
static_assert(breaksInto("one two three", 5, 1, {"one\u2026"}));
static_assert(breaksInto("one two three", 7, 2, {"one two", "three"}));
static_assert(breaksInto("one two three four", 7, 2, {"one two", "three\u2026"}));
static_assert(breaksInto("one\ntwo", 9, 1, {"one\u2026"}));
static_assert(breaksInto("one\n", 9, 1, {"one"}));
static_assert(breaksInto("one", 0, 1, {"\u2026"}));
static_assert(breaksInto("one two", 3, 0, {"on\u2026"})); // one line at least

// Any width keeps every word in order, within the width.
void test_every_width() {
    std::string text;
    for (int i = 0; i < 60; ++i) {
        text += (i ? " " : "") + std::string(static_cast<std::size_t>(1 + i * 7 % 9), 'a') +
                std::to_string(i);
    }
    for (int width = 11; width < 700; ++width) { // the longest word has 11
        std::string joined;
        bool within = true;
        for (const std::string &line : detail::breakLines(text, width, kAll, characters)) {
            within = within && characters(line) <= width;
            joined += (joined.empty() ? "" : " ") + line;
        }
        CHECK(within);
        CHECK(joined == text);
    }
    std::printf("ok: no width loses a word or passes the edge\n");
}

// A character is 7 wide and a line 14 high in a Scene.
constexpr std::string_view kSentence = "The ship keeps its heading until the next waypoint";

void test_wraps_in_a_column() {
    Scene scene(elementRoot([] {
        return Column(Modifier{}.width(140), Text(kSentence, Modifier{}.key("text")),
                      Spacer(Modifier{}.size(10, 10).key("below")));
    }));
    CHECK(scene.canvas.findText("The ship keeps its\nheading until the\nnext waypoint"));
    const Node *text = scene.node("text");
    CHECK(text && text->bounds.h == 3 * 14 && text->bounds.w == 18 * 7);
    const Node *below = scene.node("below");
    CHECK(below && below->bounds.y == 3 * 14);
    std::printf("ok: a text in a narrow Column is as tall as its lines\n");
}

void test_follows_the_width() {
    Scene scene(elementRoot([] { return Column(Text(kSentence)); }), 140);
    CHECK(!scene.canvas.findText(kSentence));
    scene.composer.setViewport(800, 600);
    scene.frame();
    CHECK(scene.canvas.findText(kSentence));
    scene.composer.setViewport(200, 600);
    scene.frame();
    CHECK(scene.canvas.findText("The ship keeps its heading\nuntil the next waypoint"));
    std::printf("ok: a text wraps anew when its width changes\n");
}

// The width that counts is the one inside of the padding, a fraction, or a
// size cut by the parent.
void test_the_width_that_counts() {
    const auto widthIn = [](Modifier m) {
        Scene scene(elementRoot([m] {
            return Column(Modifier{}.width(280),
                          Column(m, Text(kSentence, Modifier{}.key("text"))));
        }));
        const Node *text = scene.node("text");
        return text ? text->bounds.w : -1;
    };
    CHECK(widthIn(Modifier{}.padding(70, 0)) == 18 * 7);
    CHECK(widthIn(Modifier{}.fillMaxWidth(0.5f)) == 18 * 7);
    CHECK(widthIn(Modifier{}.width(1000)) == 36 * 7);
    std::printf("ok: padding, a fraction and a cut size count\n");
}

void test_row() {
    Scene scene(elementRoot([] {
        return Row(Modifier{}.width(140),
                   Text("voyage-2026-12-25.csv", {.maxLines = 1}, Modifier{}.weight(1)),
                   Text("12 MB"));
    }));
    CHECK(scene.canvas.findText("voyage-2026-12\u2026"));
    const auto *size = scene.canvas.findText("12 MB");
    CHECK(size && size->rect.x == 140 - 5 * 7);

    std::printf("ok: a weighted text in a Row is cut\n");
}

// A Row with less room than its children want: the text wraps, the rest stays.
void test_full_row() {
    const auto row = [](int width, auto... children) {
        return Scene(elementRoot([=] { return Row(Modifier{}.width(width), children()...); }));
    };
    const auto icon = [] { return Box(Modifier{}.size(14, 14).key("icon")); };
    const auto sentence = [] { return Text(kSentence, Modifier{}.key("text")); };
    const auto size = [] { return Text("12 MB", Modifier{}.key("size")); };

    Scene full = row(14 + 140 + 35, icon, sentence, size);
    CHECK(full.canvas.findText("The ship keeps its\nheading until the\nnext waypoint"));
    CHECK(full.canvas.findText("12 MB"));
    CHECK(full.node("icon")->bounds.w == 14);
    CHECK(full.node("text")->bounds.w == 18 * 7);
    CHECK(full.node("size")->bounds.right() <= 14 + 140 + 35);

    Scene wide = row(1000, icon, sentence, size);
    CHECK(wide.canvas.findText(kSentence));
    CHECK(wide.node("size")->bounds.x == 14 + 50 * 7);

    // Inside of a Column in the Row, and next to a weight.
    Scene nested = row(154, icon, [&] { return Column(sentence()); });
    CHECK(nested.node("text")->bounds.h == 3 * 14);
    Scene weighted = row(154, icon, sentence, [] { return Spacer(Modifier{}.weight(1)); });
    CHECK(weighted.node("text")->bounds.h == 3 * 14);

    // A text with its own width keeps it, and one with no room keeps a few letters.
    Scene fixed = row(154, icon, [] { return Text(kSentence, Modifier{}.width(300).key("text")); });
    CHECK(fixed.node("text")->bounds.w == 300);
    Scene none = row(20, icon, sentence);
    CHECK(none.node("text")->bounds.w > 14);

    // Along a ScrollRow there is no limit.
    Scene scroll(elementRoot([&] { return ScrollRow(Modifier{}.width(140), sentence()); }));
    CHECK(scroll.canvas.findText(kSentence));
    std::printf("ok: in a full Row a text wraps and the rest keeps its width\n");
}

void test_align() {
    const auto xOf = [](TextAlign align, std::string_view line) {
        Scene scene(elementRoot([align] {
            return Column(Modifier{}.width(140),
                          Text("one\nthree", {.align = align}, Modifier{}.fillMaxWidth()));
        }));
        const auto *text = scene.canvas.findText(line);
        return text ? text->rect.x : -1;
    };
    CHECK(xOf(TextAlign::Start, "one\nthree") == 0);
    CHECK(xOf(TextAlign::Center, "one") == (140 - 3 * 7) / 2);
    CHECK(xOf(TextAlign::Center, "three") == (140 - 5 * 7) / 2);
    CHECK(xOf(TextAlign::End, "one") == 140 - 3 * 7);

    Scene scene(elementRoot(
        [] { return Column(Modifier{}.width(140), Text(kSentence, {.align = TextAlign::End})); }));
    const auto *first = scene.canvas.findText("The ship keeps its");
    const auto *last = scene.canvas.findText("next waypoint");
    CHECK(first && last && last->rect.y == 2 * 14 && last->rect.x == (18 - 13) * 7);
    std::printf("ok: each line of a text goes to the start, the center or the end\n");
}

void test_max_lines_changes() {
    const State<int> lines{1};
    Scene scene(elementRoot([lines] {
        return Column(Modifier{}.width(140), Text(kSentence, {.maxLines = lines.value()}));
    }));
    CHECK(scene.canvas.findText("The ship keeps its\u2026"));
    lines = 2;
    scene.frame();
    CHECK(scene.canvas.findText("The ship keeps its\nheading until the n\u2026"));
    std::printf("ok: maxLines can change\n");
}

// What is kept between frames follows the text and the font.
void test_text_changes() {
    const State<std::string> words{std::string(kSentence)};
    Scene scene(elementRoot([words] {
        return Column(Modifier{}.width(140), Text(words.value(), {.font = Font{.size = 14}}));
    }));
    words = std::string("Then it turns to the next leg");
    scene.frame();
    CHECK(scene.canvas.findText("Then it turns to the\nnext leg"));
    std::printf("ok: a changed text is broken into lines anew\n");
}

void test_options() {
    const Font big{.size = 20};
    Scene scene(elementRoot([big] {
        return Column(Text("title", {.font = big, .color = Colors::danger, .maxLines = 1}),
                      Text("body", {.maxLines = 1}));
    }));
    const auto *title = scene.canvas.findText("title");
    CHECK(title && title->font == big && title->color == Colors::danger);
    const auto *body = scene.canvas.findText("body");
    CHECK(body && body->font == Theme::Light().bodyFont && body->color == Theme::Light().text);
    std::printf("ok: options set the font and the color, or leave the theme's\n");
}

// A panel folded to nothing does not grow tall.
void test_no_width() {
    Scene scene(elementRoot(
        [] { return Column(Modifier{}.width(0), Text(kSentence, Modifier{}.key("text"))); }));
    const Node *text = scene.node("text");
    CHECK(text && text->bounds.h == 14);
    std::printf("ok: a text with no width stays one line high\n");
}

} // namespace

int main() {
    test_every_width();
    test_wraps_in_a_column();
    test_follows_the_width();
    test_the_width_that_counts();
    test_row();
    test_full_row();
    test_align();
    test_max_lines_changes();
    test_text_changes();
    test_options();
    test_no_width();
    std::printf("text wrap tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
