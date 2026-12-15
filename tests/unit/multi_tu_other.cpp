// Second translation unit of multi_tu_tests.cpp.
#include "miune/miune.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;

Element otherUnitSection(State<int> ticks) {
    LaunchedEffect([ticks]() mutable -> Effect {
        co_await delay(10);
        ticks = ticks + 1;
    });
    return Text("other");
}
