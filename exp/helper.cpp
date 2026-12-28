#include "miune/core/element.hpp"
using namespace miune;
#if WHICH==1
int Boost() { return watch(0); }
#elif WHICH==2
static const auto page = watch(3);
#elif WHICH==3
namespace { State<int> Helper() { return watch(0); } }
auto z = Helper();
#endif
Element Ok() { const auto a = watch(1); return Column(Section([] { const auto b = watch(2); return Text("b"); }), Text(std::to_string(a.value()))); }
template <class T> Element Gauge(T v) { const auto a = watch(v); return Text("a"); }
int main() { auto e = Section(Gauge<int>, 1); auto f = Button("x", Modifier{}.clickable([] { watch(0); })); }
