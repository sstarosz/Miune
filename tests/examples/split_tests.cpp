#define main exampleMain // the test has its own
#include "../../examples/split/main.cpp"
#undef main
#include "click_through.hpp"

int main() {
    return miune_tests::clickThrough(elementRoot(MainScreen), {640, 400}) == 0 ? 0 : 1;
}
