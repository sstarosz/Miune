// Miune: the header-only core must be usable from several translation units of
// one program. This test is mostly its own link step: a non-inline definition
// in any public header fails it with a duplicate symbol. Built together with
// multi_tu_other.cpp.

#include <cstdio>

#include "miune/miune.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;

Element otherUnitSection(State<int> ticks);   // multi_tu_other.cpp

int main() {
    // The effect is launched from code in the other file and driven from here,
    // so both files must also agree on the same TLS plumbing.
    auto ticks = mutableStateOf(0);
    Composer comp(elementRoot([ticks]() -> Element {
        return Column(Section(otherUnitSection, ticks), Text("main"));
    }));
    comp.update();
    comp.runEffects(10);
    const bool ok = ticks.value() == 1;
    std::printf("%s: effect launched from another translation unit (ticks=%d)\n",
                ok ? "ok" : "FAIL", ticks.value());
    return ok ? 0 : 1;
}
