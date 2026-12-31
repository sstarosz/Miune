#define main exampleMain // the test has its own
#include "../../examples/demo/main.cpp"
#undef main
#include "click_through.hpp"

int main() {
    return miune_tests::clickThrough(elementRoot(MainScreen), {860, 1140}) == 0 ? 0 : 1;
}
