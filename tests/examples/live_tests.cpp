#define main exampleMain // the test has its own
#include "../../examples/live/main.cpp"
#undef main
#include "click_through.hpp"

int main() {
    const CrossThreadState<Signal> signal;
    const CrossThreadState<bool> paused(false);
    return miune_tests::clickThrough(elementRoot(MainScreen, signal, paused), {760, 520}) == 0 ? 0 : 1;
}
