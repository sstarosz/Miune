#define main exampleMain // the test has its own
#include "../../examples/drawing/main.cpp"
#undef main
#include "click_through.hpp"

int main() {
    return miune_tests::clickThrough(elementRoot(DrawingApp), {720, 600}) == 0 ? 0 : 1;
}
