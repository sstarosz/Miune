// Miune — a table of the app's own objects.
//
// A list of rivers: a click on a header sorts, a click on a row or the arrow
// keys select one, and the rows scroll below the header. The columns refer to
// the fields of River; nothing is turned into text by hand.

#include <algorithm>
#include <cstring>
#include <format>
#include <optional>
#include <string>
#include <vector>

#include "miune/app.hpp"
#include "miune/backend/offscreen.hpp"
#include "miune/miune.hpp"

using namespace miune;

enum class Continent { Africa, America, Asia, Europe };

static std::string continentName(Continent continent) {
    switch (continent) {
    case Continent::Africa: return "Africa";
    case Continent::America: return "America";
    case Continent::Asia: return "Asia";
    case Continent::Europe: return "Europe";
    }
    return {};
}

struct River {
    int id;
    std::string name;
    Continent continent;
    int kilometers;
    double flow; // at the mouth, in thousands of cubic meters a second
};

// Rounded values.
static const std::vector<River> kRivers = {
    {1, "Nile", Continent::Africa, 6650, 2.8},
    {2, "Amazon", Continent::America, 6400, 209.0},
    {3, "Yangtze", Continent::Asia, 6300, 30.2},
    {4, "Mississippi", Continent::America, 6275, 16.8},
    {5, "Yenisei", Continent::Asia, 5539, 19.6},
    {6, "Yellow River", Continent::Asia, 5464, 2.1},
    {7, "Congo", Continent::Africa, 4700, 41.2},
    {8, "Mekong", Continent::Asia, 4350, 16.0},
    {9, "Niger", Continent::Africa, 4200, 5.6},
    {10, "Volga", Continent::Europe, 3530, 8.1},
    {11, "Danube", Continent::Europe, 2850, 6.5},
    {12, "Rhine", Continent::Europe, 1230, 2.9},
    {13, "Vistula", Continent::Europe, 1047, 1.1},
};

static CellStyle continentStyle(Continent continent) {
    if (continent != Continent::Europe) {
        return {};
    }
    const Theme& theme = currentTheme();
    return {.color = theme.primary,
            .background = theme.primary.withAlpha(24),
            .border = theme.primary.withAlpha(120)};
}

static CellStyle flowStyle(double flow) {
    if (flow < 40) {
        return {};
    }
    return {.background = Color{255, 193, 7, 80}, .area = CellArea::WholeCell};
}

static RowStyle riverStyle(const River& river) {
    if (river.kilometers < 6500) {
        return {};
    }
    return {.background = currentTheme().success.withAlpha(40)};
}

static Element MainScreen() {
    const auto chosen = watch(std::optional<int>{});
    const auto river = std::ranges::find(kRivers, chosen.value(), &River::id);
    const Theme& theme = currentTheme();
    return Column(
        Modifier{}.fillMaxWidth().fillMaxHeight().background(theme.background).padding(24),
        Text("Rivers", {.font = theme.titleFont}),
        Spacer(Modifier{}.height(12)),
        Table(chosen,
              kRivers,
              keyedBy(&River::id),
              {.evenRows = theme.text.withAlpha(10)},
              styledBy(riverStyle),
              Modifier{}.fillMaxWidth().weight(1).background(theme.surface).border(theme.border),
              TableColumn("Name", &River::name),
              TableColumn("Continent", &River::continent, continentName, styledBy(continentStyle)),
              TableColumn("Length (km)", &River::kilometers),
              TableColumn("Flow (1000 m³/s)", &River::flow, {.decimals = 1}, styledBy(flowStyle))),
        Spacer(Modifier{}.height(12)),
        Text(river == kRivers.end() ? "No river selected"
                                    : std::format("{}, {} km", river->name, river->kilometers),
             {.color = theme.textSecondary}));
}

// --direct2d draws with Direct2D instead of Vulkan; --screenshot FILE draws
// the window into a PNG file, with no window.
int main(int argc, char** argv) {
    const bool direct2d = argc > 1 && std::strcmp(argv[1], "--direct2d") == 0;
    if (argc > 2 && std::strcmp(argv[1], "--screenshot") == 0) {
        return saveScreenshot(elementRoot(MainScreen), 620, 420, argv[2]) ? 0 : 1;
    }
    return App(Modifier{}
                   .title("Miune table")
                   .size(620, 420)
                   .backend(direct2d ? Backend::D2D : Backend::Vulkan),
               MainScreen)
        .run();
}
