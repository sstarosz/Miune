// Miune consumer smoke test — built against an INSTALLED Miune package to
// verify `find_package(Miune)` works for real downstream projects.
//
// It links Miune::app and composes the tree through App. App::run() is never
// called, so no window is created and the program exits immediately.

#include <miune/app.hpp>
#include <miune/core/element.hpp>
#include <miune/miune.hpp>
#include <miune/testing/recording_canvas.hpp>

#include <cstdio>
#include <cstring>

using namespace miune;

int main() {
    // The generated version header must be installed with the package.
    std::printf("Miune %s\n", MIUNE_VERSION_STRING);
    if (std::strlen(MIUNE_VERSION_STRING) == 0) return 1;
    // The testing helper is installed too.
    test::Scene scene(elementRoot([]() -> Element { return Text("headless"); }));
    if (!scene.canvas.findText("headless")) return 1;
    AppConfig cfg;
    cfg.title = "consumer smoke";
    cfg.width = 320;
    cfg.height = 240;
    cfg.root = elementRoot([]() -> Element {
        return Column(
            Modifier{}.fillMaxWidth().padding(16),
            Text("Hello from the installed Miune package"),
            Button("ok"));
    });
    App app(std::move(cfg));
    app.composer().update();                       // headless composition pass
    return app.composer().rootNode() != nullptr ? 0 : 1;
}
