// Miune — tests for Table.

#include <cstdio>
#include <string>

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

} // namespace

int main() {
    test_center();
    test_columns_line_up();
    test_size();
    std::printf("Table tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
