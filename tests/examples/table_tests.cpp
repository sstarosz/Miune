#define main exampleMain // the test has its own
#include "../../examples/table/main.cpp"
#undef main
#include "click_through.hpp"

int main() {
    return miune_tests::clickThrough(elementRoot(MainScreen), {620, 420}) == 0 ? 0 : 1;
}
