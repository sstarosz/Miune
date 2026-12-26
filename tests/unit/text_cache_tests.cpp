// Miune — the kept results of text layout (text_cache.hpp).

#include <cstdio>
#include <string>
#include <string_view>

#include "miune/core/canvas.hpp"
#include "text_cache.hpp"

using namespace miune;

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
Runner g_runner;
#define CHECK(cond) g_runner.check(!!(cond), #cond, __FILE__, __LINE__)

// A cache whose results are the texts themselves, and how often one was made.
struct Texts {
    detail::TextCache<std::string> cache;
    int made = 0;

    const std::string &at(std::string_view text, const Font &font = {}) {
        return cache.at(text, font, [&] {
            ++made;
            return std::string(text);
        });
    }
};

void testMakesEachOnce() {
    Texts texts;
    CHECK(texts.at("one") == "one");
    CHECK(texts.at("two") == "two");
    CHECK(texts.at("one") == "one");
    CHECK(texts.at("two") == "two");
    CHECK(texts.made == 2);
}

void testEachFontHasItsOwn() {
    Texts texts;
    const Font font;
    Font larger = font;
    larger.size += 0.5f;
    Font bolder = font;
    bolder.weight = FontWeight::Bold;
    Font other = font;
    other.family = "Other";
    for (int round = 0; round < 2; ++round) {
        for (const Font &each : {font, larger, bolder, other}) {
            texts.at("text", each);
        }
    }
    CHECK(texts.made == 4);
}

void testForgetsWhatIsNotUsed() {
    using Cache = detail::TextCache<std::string>;
    constexpr std::size_t kLength = 1000;
    constexpr int kTexts = static_cast<int>(4 * Cache::kHalf / kLength);
    const auto text = [](int number) {
        std::string digits = std::to_string(number);
        return digits + std::string(kLength - digits.size(), 'x');
    };
    Texts texts;
    for (int number = 0; number < kTexts; ++number) {
        texts.at("used all the time");
        texts.at(text(number));
    }
    CHECK(texts.made == kTexts + 1);
    texts.at(text(kTexts - 1)); // still there
    texts.at("used all the time");
    CHECK(texts.made == kTexts + 1);
    texts.at(text(0)); // long gone
    CHECK(texts.made == kTexts + 2);
}

void testTextLongerThanTheCache() {
    Texts texts;
    const std::string text(detail::TextCache<std::string>::kHalf * 2, 'x');
    CHECK(texts.at(text) == text);
    CHECK(texts.at(text) == text);
    CHECK(texts.made == 1);
}

} // namespace

int main() {
    testMakesEachOnce();
    testEachFontHasItsOwn();
    testForgetsWhatIsNotUsed();
    testTextLongerThanTheCache();
    std::printf("Text cache tests: %d passed, %d failed\n", g_runner.passed, g_runner.failed);
    return g_runner.failed == 0 ? 0 : 1;
}
