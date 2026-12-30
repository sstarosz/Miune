#define main exampleMain // the test has its own
#include "../../examples/menus/main.cpp"
#undef main
#include "click_through.hpp"

int main() {
    return miune_tests::clickThrough(elementRoot(MenusApp), {640, 400}) == 0 ? 0 : 1;
}
