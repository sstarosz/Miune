// Second translation unit of multi_tu_tests.cpp.
#include "miune/app.hpp"
#include "miune/miune.hpp"
#include "miune/testing/recording_canvas.hpp"

using namespace miune;

// The App header brings no system header with it, on any platform.
#if defined(min) || defined(_WINDOWS_)
#error "miune/app.hpp includes <windows.h>"
#endif

Element otherUnitSection(State<int> ticks) {
    startSectionCoroutine([ticks]() mutable -> SectionCoroutine {
        co_await delay(10);
        ticks = ticks + 1;
    });
    return Text("other");
}
