// Miune — tests for ForEach: a row's state follows its key when the list changes.

#include <algorithm>
#include <cstdio>
#include <functional>
#include <ranges>
#include <string>
#include <vector>

#include "miune/core/element.hpp"
#include "miune/core/store.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;

namespace {

int g_passed = 0;
int g_failed = 0;
#define CHECK(cond)                                                                                \
    ((cond) ? (void)++g_passed                                                                     \
            : (void)(++g_failed, std::printf("FAILED: %s (%s:%d)\n", #cond, __FILE__, __LINE__)))

struct Ship {
    int id = 0;
    std::string name;
    int speed = 0;
};

using Ships = std::vector<Ship>;
using Texts = std::vector<std::string>;

// A click adds a note, which the row keeps.
Element ShipRow(Ship ship) {
    const auto notes = watch(0);
    return Button(ship.name + " " + std::to_string(notes.value()), [notes] { notes += 1; });
}

Ships threeShips() { return {{1, "Ferry"}, {2, "Tug"}, {3, "Pilot"}}; }

// The rows after one change of the list, when Tug has a note.
Texts rowsAfter(const std::function<void(Ships&)>& change) {
    const State<Ships> ships{threeShips()};
    test::Scene scene(elementRoot(
        [ships] { return Column(ForEach(ships.value(), keyedBy(&Ship::id), ShipRow)); }));
    scene.clickText("Tug 0");
    scene.frame();
    CHECK((scene.canvas.texts() == Texts{"Ferry 0", "Tug 1", "Pilot 0"}));
    ships.update(change);
    scene.frame();
    CHECK(scene.errors.empty());
    return scene.canvas.texts();
}

void test_state_follows_the_key() {
    CHECK((rowsAfter([](Ships& s) { s.erase(s.begin()); }) == Texts{"Tug 1", "Pilot 0"}));
    CHECK((rowsAfter([](Ships& s) { std::ranges::reverse(s); }) ==
           Texts{"Pilot 0", "Tug 1", "Ferry 0"}));
    CHECK((rowsAfter([](Ships& s) { std::ranges::rotate(s, s.begin() + 1); }) ==
           Texts{"Tug 1", "Pilot 0", "Ferry 0"}));
    CHECK((rowsAfter([](Ships& s) { s.insert(s.begin(), Ship{4, "New"}); }) ==
           Texts{"New 0", "Ferry 0", "Tug 1", "Pilot 0"}));
    // Removed and changed at the same time.
    CHECK((rowsAfter([](Ships& s) {
               s.erase(s.begin());
               for (Ship& ship : s) {
                   ship.name += "!";
               }
           }) == Texts{"Tug! 1", "Pilot! 0"}));
    // Another ship in the place of Tug has no notes.
    CHECK((rowsAfter([](Ships& s) { s[1] = {5, "Canoe"}; }) ==
           Texts{"Ferry 0", "Canoe 0", "Pilot 0"}));
}

// What a row keeps is destroyed with its item, and an item that returns starts again.
void test_removed_row_is_destroyed() {
    struct Life {
        explicit Life(std::vector<int>& ended, int id) : ended(ended), id(id) {}
        ~Life() { ended.push_back(id); }
        std::vector<int>& ended;
        int id;
    };
    std::vector<int> ended;
    const State<Ships> ships{threeShips()};
    test::Scene scene(elementRoot([ships, &ended] {
        return Column(ForEach(ships.value(), keyedBy(&Ship::id), [&ended](const Ship& ship) {
            store<Life>(ended, ship.id);
            return Text(ship.name);
        }));
    }));
    ships.update([](Ships& s) { s.erase(s.begin()); });
    scene.frame();
    CHECK((ended == std::vector<int>{1}));
    ships.set({});
    scene.frame();
    CHECK(ended.size() == 3);
    CHECK(scene.canvas.texts().empty());
    ships.set(threeShips());
    scene.frame();
    CHECK(scene.canvas.texts().size() == 3);
    CHECK(scene.errors.empty());
}

// A section after the list keeps its state when the list grows.
void test_what_comes_after_the_list_stays() {
    const State<Ships> ships{threeShips()};
    test::Scene scene(elementRoot([ships] {
        return Column(ForEach(ships.value(), keyedBy(&Ship::id), ShipRow),
                      Section(ShipRow, Ship{0, "Footer"}));
    }));
    scene.clickText("Footer 0");
    ships.update([](Ships& s) { s.push_back({4, "New"}); });
    scene.frame();
    CHECK(scene.canvas.findText("Footer 1") != nullptr);
}

// A row draws again on its own, after the function that made the list has returned.
void test_a_row_redraws_alone() {
    int lists = 0;
    const State<Ships> ships{threeShips()};
    test::Scene scene(elementRoot([&lists, ships] {
        ++lists;
        return Column(ForEach(ships.value(), keyedBy(&Ship::id), ShipRow));
    }));
    scene.clickText("Pilot 0");
    scene.frame();
    CHECK(scene.canvas.findText("Pilot 1") != nullptr);
    CHECK(lists == 1);
}

enum class Harbour { gdynia, hel };

void test_kinds_of_keys() {
    const std::vector<std::string> names{"a", "", "b"};
    const std::vector<Harbour> harbours{Harbour::gdynia, Harbour::hel};
    test::Scene scene(elementRoot([=] {
        return Column(
            ForEach(names, keyedBy(std::identity{}),
                    [](const std::string& name) { return Text("name " + name); }),
            ForEach(harbours, keyedBy(std::identity{}),
                    [](Harbour harbour) { return Text(harbour == Harbour::hel ? "Hel" : "Gdynia"); }),
            ForEach(threeShips() | std::views::filter([](const Ship& ship) { return ship.id > 2; }),
                    keyedBy([](const Ship& ship) { return ship.name; }), ShipRow));
    }));
    CHECK((scene.canvas.texts() ==
           Texts{"name a", "name ", "name b", "Gdynia", "Hel", "Pilot 0"}));
    CHECK(scene.errors.empty());
}

void test_two_equal_keys_are_an_error() {
    const State<Ships> ships{threeShips()};
    test::Scene scene(elementRoot(
        [ships] { return Column(ForEach(ships.value(), keyedBy(&Ship::id), ShipRow)); }));
    ships.update([](Ships& s) { s.push_back({2, "Twin"}); });
    scene.frame();
    CHECK(scene.errors.size() == 1);
    CHECK(!scene.errors.empty() &&
          scene.errors[0].find("two rows of a ForEach have the same key, 2") != std::string::npos);
    CHECK(scene.canvas.findText("Pilot 0") != nullptr);   // the last good screen stays
}

} // namespace

int main() {
    test_state_follows_the_key();
    test_removed_row_is_destroyed();
    test_what_comes_after_the_list_stays();
    test_a_row_redraws_alone();
    test_kinds_of_keys();
    test_two_equal_keys_are_an_error();
    std::printf("ForEach tests: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
