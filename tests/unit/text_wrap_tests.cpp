// Miune — tests for Text that wraps to its width, or ends in "…".

#include <algorithm>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "miune/core/element.hpp"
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
        return Column(Modifier{}.width(140),
                      Text(kSentence, Font{}, Colors::text, Modifier{}.key("text")),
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
                          Column(m, Text(kSentence, Font{}, Colors::text, Modifier{}.key("text"))));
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

    Scene free(elementRoot([] { return Row(Modifier{}.width(140), Text(kSentence)); }));
    CHECK(free.canvas.findText(kSentence));
    std::printf("ok: a weighted text in a Row is cut, a free one keeps its line\n");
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
    Scene scene(elementRoot(
        [words] { return Column(Modifier{}.width(140), Text(words.value(), Font{.size = 14})); }));
    words = std::string("Then it turns to the next leg");
    scene.frame();
    CHECK(scene.canvas.findText("Then it turns to the\nnext leg"));
    std::printf("ok: a changed text is broken into lines anew\n");
}

void test_options() {
    const Font big{.size = 20};
    Scene scene(elementRoot([big] {
        return Column(Text("title", {.maxLines = 1, .font = big, .color = Colors::danger}),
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
    Scene scene(elementRoot([] {
        return Column(Modifier{}.width(0),
                      Text(kSentence, Font{}, Colors::text, Modifier{}.key("text")));
    }));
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
    test_max_lines_changes();
    test_text_changes();
    test_options();
    test_no_width();
    std::printf("text wrap tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
