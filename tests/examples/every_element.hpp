// Miune — an app with every element in it, one inside the other, for the test that uses it at
// random. It has no purpose of its own.
#pragma once

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

#include "miune/miune.hpp"

namespace every_element {

using namespace miune;
using namespace std::chrono_literals;

enum class Page { choices, table, plot, note };

struct Row {
    int id = 0;
    std::string name;
    double value = 0.0;
    bool operator==(const Row&) const = default;
};

inline Element Fields(State<int> count) {
    const auto name = watch<std::string>("zażółć gęślą");
    const auto notes = watch<std::string>("one two three four\n\nfive six ąęśćń seven");
    const auto speed = watch(3.5);
    const auto limit = watch(4.0);
    const auto volume = watch(0.3f);
    const auto locked = watch(false);
    const auto filled = animateTo(volume.value(), 200ms);
    return Column({.spacing = 6},
                  Modifier{}.fillMaxWidth(),
                  TextField(name, Modifier{}.fillMaxWidth().tooltip("The name")),
                  TextArea(notes, Modifier{}.fillMaxWidth().height(80)),
                  miune::Row({.spacing = 4},
                             NumberField(speed, {.unit = "kn"}),
                             NumberField(limit, {.min = 0, .max = 9})),
                  Slider(volume, {.enabled = !locked}),
                  Box(Modifier{}.fillMaxWidth(filled.value()).height(6).background(Colors::primary)),
                  Slider(volume, {.min = 1, .max = -1, .step = 0.3}),
                  miune::Row({.spacing = 4},
                             Checkbox(locked, "Locked"),
                             Switch(locked),
                             Button("Reset",
                                    [name, notes, count] {
                                        name = std::string("ą");
                                        notes = std::string();
                                        count = count.value() + 1;
                                    },
                                    {.enabled = !locked})));
}

inline Element Choices() {
    const auto page = watch(Page::choices);
    const auto index = watch(1);
    return Column({.spacing = 6},
                  Dropdown(page,
                           Option(Page::choices, "Choices"),
                           Option(Page::table, "A table with a long name"),
                           Option(Page::plot, "Plot")),
                  SegmentedButtons(page,
                                   Option(Page::choices, "Choices"),
                                   Option(Page::table, "Table")),
                  RadioGroup(index, {"one", "two", "three"}),
                  Dropdown(index, {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12"}),
                  MenuButton("Menu",
                             {MenuItem("First", [index] { index = 0; }),
                              MenuDivider(),
                              MenuItem("Third", [index] { index = 2; },
                                       {.shortcut = Mods::Ctrl + Key::U})}));
}

inline Element Rows(State<int> count) {
    const auto chosen = watch(-1);
    std::vector<Row> rows;
    for (int i = 0; i < count.value() % 60; ++i) {
        rows.push_back({i, "row " + std::to_string(i * 7 % 13), i * 1.5});
    }
    return Table(chosen,
                 rows,
                 keyedBy(&Row::id),
                 TableColumn("Name", &Row::name),
                 TableColumn("Value", &Row::value, {.decimals = 1}));
}

inline Element Plot() {
    return LinePlot({PlotSeries{.label = "Speed", .points = {{0, 1}, {1, 3}, {2, 2}}}},
                    Modifier{}.fillMaxWidth().fillMaxHeight());
}

inline Element Note() {
    const auto note = watch<std::string>("first\nsecond\nthird, which is longer than the others");
    return TextArea(note, Modifier{}.fillMaxWidth().fillMaxHeight());
}

inline Element Item(const Row& row) {
    const auto open = watch(false);
    return Column(Modifier{}.clickable([open] { open = !open; }),
                  Text(row.name),
                  If(open, [open] {
                      return miune::Row(Checkbox(open, "Open"),
                                        Button("Close", [open] { open = false; }));
                  }));
}

inline Element Lists(State<int> count) {
    const auto items = watch(std::vector<Row>{{1, "a"}, {2, "b"}, {3, "c"}});
    const auto search = watch<std::string>("q");
    const auto add = [items] {
        std::vector<Row> next = items.value();
        int id = 1;
        for (const Row& row : next) {
            id = std::max(id, row.id + 1);
        }
        next.insert(next.begin() + static_cast<std::ptrdiff_t>(next.size() / 2),
                    {id, "item " + std::to_string(id)});
        items = next;
    };
    const auto drop = [items] {
        std::vector<Row> next = items.value();
        if (!next.empty()) {
            next.erase(next.begin() + static_cast<std::ptrdiff_t>(next.size() / 3));
        }
        items = next;
    };
    const auto turn = [items] {
        std::vector<Row> next = items.value();
        std::ranges::reverse(next);
        items = next;
    };
    return Column({.spacing = 4},
                  miune::Row(Button("Add", add),
                             Button("Drop", drop),
                             Button("Turn around", turn),
                             Button("More", [count] { count = count.value() + 7; })),
                  ForEach(items.value(), keyedBy(&Row::id), Item),
                  LazyColumn(count.value() % 200, 22, Modifier{}.fillMaxWidth().height(90),
                             [count](int i) {
                                 return miune::Row(Modifier{}.height(22).clickable(
                                                       [count] { count = count.value() + 1; }),
                                                   Text(std::to_string(i)));
                             }),
                  ScrollRow(Modifier{}.fillMaxWidth(),
                            Button("A button with a long name"),
                            Button("Another one, longer than the first"),
                            TextField(search)));
}

inline Element Question() {
    const auto reason = watch<std::string>("none");
    return Column(Text("Really?"), TextField(reason));
}

inline Element App() {
    const auto count = watch(5);
    const auto panel = watch(false);
    const auto asking = watch(false);
    const auto theme = windowTheme();
    const auto page = watch(Page::choices);
    const auto leftWidth = watch(200);
    const auto listsHeight = watch(150);
    const auto left = [count] {
        return ScrollColumn(Modifier{}.fillMaxWidth().fillMaxHeight().contextMenu(
                                {MenuItem("More", [count] { count = count.value() + 1; })}),
                            Section(Fields, count),
                            Section(Lists, count));
    };
    const auto pages = [page, count] {
        return Tabs(page,
                    Tab(Page::choices, "Choices", Choices),
                    Tab(Page::table, "Table", [count] { return Section(Rows, count); }),
                    Tab(Page::plot, "Plot", Plot),
                    Tab(Page::note, "Note", Note));
    };
    const auto lists = [count] { return Section(Lists, count); };
    const auto right = [pages, lists, listsHeight] {
        return SplitColumn(Pane(pages), Pane(listsHeight, lists));
    };
    return Column(
        Modifier{}.fillMaxWidth().fillMaxHeight(),
        MenuBar(Menu("File",
                     {MenuItem("Ask", [asking] { asking = true; },
                               {.shortcut = Mods::Ctrl + Key::O}),
                      MenuItem("Dark",
                               [theme] {
                                   theme = theme.value() == Theme::Dark() ? Theme::Light()
                                                                          : Theme::Dark();
                               })}),
                Menu("View", {MenuItem("Panel", panel),
                              MenuItem("Nothing", [] {}, {.enabled = false})})),
        miune::Row(Modifier{}.fillMaxWidth().weight(1),
                   SplitRow(Modifier{}.weight(1).fillMaxHeight(),
                            Pane(leftWidth, {.min = 60}, left),
                            Pane({.min = 80}, right)),
                   SidePanel(panel, {.title = "Settings", .mode = SidePanelMode::Overlay},
                             [count] { return Section(Fields, count); })),
        Dialog(asking,
               {.title = "Sure?"},
               Section(Question),
               DialogButton("No"),
               DialogButton("Yes", [count] { count = count.value() + 3; })));
}

} // namespace every_element
