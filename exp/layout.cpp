#include <chrono>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <variant>
#include <vector>
#include "miune/core/element.hpp"
#include "miune/core/section_thread.hpp"
#include "miune/core/shared_state.hpp"
using namespace miune;

template <class F> constexpr bool ok(const F&) { return std::is_standard_layout_v<F>; }
#define SHOW(what, ...) std::printf("%-44s %s\n", what, ok(__VA_ARGS__) ? "accepted" : "REFUSED")

struct Mixed { int a = 1; int get() const { return b; } private: int b = 2; };
struct Base { int a = 1; }; struct Derived : Base { int b = 2; };
struct Virtual { virtual ~Virtual() = default; int a = 1; };
struct Ship { int id = 0; std::string name; };

int Boost() { std::printf("name: %s\n", std::source_location::current().function_name()); return 0; }
Element Gauge(int) { std::printf("name: %s\n", std::source_location::current().function_name()); return Element::none(); }
struct Page { static Element Title() { std::printf("name: %s\n", std::source_location::current().function_name()); return Element::none(); } };
template <class T> Element Tmpl(T) { std::printf("name: %s\n", std::source_location::current().function_name()); return Element::none(); }
auto Auto() { std::printf("name: %s\n", std::source_location::current().function_name()); return 1; }
constexpr auto global = std::source_location::current();

struct Widget {
    int x = 1;
    void run() { SHOW("[this]                     can dangle", [this] { return x; }); }
};
template <class V> void byValue(const char* what, V v) { SHOW(what, [v] { (void)v; }); }

int main() {
    int x = 42; int* p = &x; std::string s; State<int> count = mutableStateOf(0);
    std::puts("-- by reference, should be refused");
    SHOW("[&x]", [&x] { (void)x; });
    SHOW("[&] { x }", [&] { return x; });
    SHOW("[&] { count }", [&] { return count.value(); });
    SHOW("[count, &x]", [count, &x] { return count.value() + x; });
    SHOW("[&] { s, x }", [&] { return s.size() + x; });
    SHOW("[&r = x]", [&r = x] { return r; });
    int& ref = x; SHOW("int& ref = x; [&] { ref }", [&] { return ref; });
    std::puts("-- dangles too, by value");
    SHOW("[p]                        can dangle", [p] { return *p; });
    SHOW("[r = std::ref(x)]          can dangle", [r = std::ref(x)] { return r.get(); });
    SHOW("[v = std::string_view(s)]  can dangle", [v = std::string_view(s)] { return v.size(); });
    Widget{}.run();
    SHOW("[inner = [&] { x }]        can dangle", [inner = [&] { return x; }] { return inner(); });
    std::puts("-- by value, should be accepted");
    byValue("int", 1); byValue("State<int>", count); byValue("two States: see below", count);
    SHOW("State<int>, State<int>, int", [count, other = count, x] { return count.value() + other.value() + x; });
    byValue("SharedState<int>", SharedState<int>(1));
    byValue("std::string", s); byValue("Ship", Ship{}); byValue("std::vector<Ship>", std::vector<Ship>{});
    byValue("std::shared_ptr<int>", std::shared_ptr<int>()); byValue("std::function<void()>", std::function<void()>([] {}));
    byValue("std::optional<int>", std::optional<int>()); byValue("std::variant<int, float>", std::variant<int, float>());
    byValue("std::tuple<int, int>", std::tuple<int, int>()); byValue("std::pair<int, int>", std::pair<int, int>());
    byValue("std::map<int, int>", std::map<int, int>()); byValue("std::chrono::seconds", std::chrono::seconds(1));
    byValue("Theme", Theme{}); byValue("Modifier", Modifier{});
    byValue("SectionThread<int>", std::optional<SectionThread<int>>());
    byValue("struct with public and private members", Mixed{}); byValue("struct with a base", Derived{});
    byValue("struct with a virtual function", Virtual{});
    SHOW("[u = std::make_unique<int>()]", [u = std::make_unique<int>(1)] { return *u; });
    std::puts("-- names"); Boost(); Gauge(1); Page::Title(); Tmpl(1.0); Auto(); [] { std::printf("name: %s\n", std::source_location::current().function_name()); }();
    []() -> Element { std::printf("name: %s\n", std::source_location::current().function_name()); return Element::none(); }();
    std::printf("global: '%s'\n", global.function_name());
}
