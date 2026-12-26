// Miune — randomized engine fuzzer (local stress tool).
//
// Drives a moderately complex app — theme toggling, conditional sections,
// keyed list reordering, LaunchedEffect coroutines, buttons/switches/mouse
// input — with a deterministic RNG, interleaving state writes, input events,
// and effect ticks exactly like the windowed host loop. Asserts engine
// invariants after every pass:
//
//   - no error is ever reported (the fuzzer's own UI must not throw;
//     anything reported is an engine bug)
//   - the active node count stays within a bounded envelope (no runaway
//     node growth)
//   - the group registry stays within a bounded envelope (groups are only
//     created for real structural churn — toggled conditional content — never
//     per pass)
//   - kept objects of always-present sections keep their identity
//     (recomposition reuses groups; it never recreates them)
//
// Deterministic by default (seed 12345). Run longer locally:
//
//   miune_fuzz_tests --iterations 200000 --seed 7
//   miune_fuzz_tests --sections 32 --iterations 50000
//
// Under ASan/UBSan it doubles as a memory-safety fuzzer (use-after-free,
// leaks, UB in the recomposition engine).

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "miune/core/choice.hpp"
#include "miune/core/composer.hpp"
#include "miune/core/effect.hpp"
#include "miune/core/element.hpp"
#include "miune/core/node.hpp"

using namespace miune;

namespace {

// ---------------------------------------------------------------------------
// Deterministic RNG (xorshift64*).
// ---------------------------------------------------------------------------
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}
    uint64_t next() {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 0x2545F4914F6CDD1Dull;
    }
    int range(int lo, int hi) {  // [lo, hi)
        if (hi <= lo) return lo;
        return static_cast<int>(next() % static_cast<uint64_t>(hi - lo)) + lo;
    }
    bool chance(int percent) { return range(0, 100) < percent; }
};

// ---------------------------------------------------------------------------
// Tree walkers (same shape as tests/dark_crash_tests.cpp).
// ---------------------------------------------------------------------------
template <typename F>
bool walkEntries(Group& g, F&& f) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            if (f(*e.node)) return true;
            if (e.node->contentGroup && walkEntries(*e.node->contentGroup, f))
                return true;
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            if (walkEntries(*e.group, f)) return true;
        }
    }
    return false;
}

template <typename F>
bool walkTree(Node& root, F&& f) {
    if (f(root)) return true;
    if (root.contentGroup) return walkEntries(*root.contentGroup, f);
    return false;
}

template <typename F>
void forEachNode(Node& root, F&& f) {
    walkTree(root, [&](Node& n) {
        f(n);
        return false;
    });
}

// All "sentinel=" texts in the tree (sorted): identity markers rendered from
// kept objects of the always-present card groups.
std::vector<std::string> collectSentinels(Node& root) {
    std::vector<std::string> out;
    const std::string prefix = "sentinel=";
    forEachNode(root, [&](Node& n) {
        if (n.kind == NodeKind::Text) {
            const auto& t = static_cast<const TextNode&>(n);
            if (t.text.size() > prefix.size() &&
                t.text.compare(0, prefix.size(), prefix) == 0) {
                out.push_back(t.text);
            }
        }
    });
    std::sort(out.begin(), out.end());
    return out;
}

// ---------------------------------------------------------------------------
// Fuzz UI — one always-present card per section (each its own recomposition
// group) with conditional content, a keyed item list, an effect, and several
// interactive nodes.
// ---------------------------------------------------------------------------
struct Item {
    int id;
    std::string label;
};

struct CardData {
    State<bool> extra;                     // conditional block on/off
    State<int> counter;                    // +1 button / item clicks
    State<bool> sw;                        // switch
    State<float> progress;                 // written by the effect
    State<float> volume;                   // written by the slider
    State<std::vector<Item>> items;        // order shuffled by the fuzzer
    State<std::string> text;               // typed into the TextField
    State<std::string> notes;              // typed into the TextArea
    State<int> choice;                     // shared by the choice widgets
};
using CardDataPtr = std::shared_ptr<CardData>;

// Incremented by every fresh kept object; the fuzzer asserts the values
// rendered by always-present cards never change (no group recreation).
int g_sentinelCounter = 0;

Element SectionCard(CardDataPtr s, int idx) {
    LaunchedEffect(idx, [s, idx]() mutable -> Effect {
        while (true) {
            co_await delay(37 + idx * 7);
            float p = s->progress + 0.05f;
            s->progress = (p > 1.f) ? 0.f : p;
        }
    });
    const int sentinel = storeResultOf([] { return ++g_sentinelCounter; }).value();
    return Column(
        Modifier{}.fillMaxWidth().key("card-" + std::to_string(idx))
                  .background(Colors::surface).cornerRadius(8).padding(10)
                  // Keys that change the card's own content.
                  .shortcut(Char{'x'}, [s] { s->extra = !s->extra; })
                  .shortcut(Char{'+'}, [s] { s->counter = s->counter + 1; }),
        Row(
            Modifier{}.fillMaxWidth(),
            Text("Card " + std::to_string(idx)),
            Spacer(Modifier{}.weight(1)),
            Text("c=" + std::to_string(s->counter)),
            Switch(s->sw, Modifier{}.clickable([s]() mutable { s->sw = !s->sw; }))
        ),
        Row(
            Button("+1", Modifier{}.clickable(
                             [s]() mutable { s->counter = s->counter + 1; })),
            Spacer(Modifier{}.size(8, 0)),
            Text("sentinel=" + std::to_string(sentinel))
        ),
        // Fixed-position container: the conditional block toggles INSIDE it,
        // so the card's child positions never shift — positional
        // reconciliation stays stable and toggling creates no new groups.
        Box(
            Modifier{}.key("extra-" + std::to_string(idx)).fillMaxWidth()
                      .background(Colors::success.withAlpha(30)).cornerRadius(6)
                      .padding(6)
                      .clickable([s]() mutable { s->counter = s->counter + 10; }),
            If(s->extra, [idx] { return Text("extra block of card " + std::to_string(idx)); })
        ),
        // Fixed-position container: keyed leaf items in a scrollable viewport,
        // order shuffled by the fuzzer (positional + key validation).
        ScrollColumn(
            Modifier{}.key("items-" + std::to_string(idx)).fillMaxWidth().height(48),
            ForEach(s->items.value(), [s](const Item& it) -> Element {
                return Text(
                    it.label, currentTheme().captionFont,
                    currentTheme().textSecondary,
                    Modifier{}.key("item-" + std::to_string(it.id)).clickable(
                        [s, it]() mutable {
                            s->counter = s->counter + it.id + 1;
                        }));
            })
        ),
        TextField(s->text, Modifier{}.fillMaxWidth()),
        TextArea(s->notes, Modifier{}.fillMaxWidth().height(48)),
        Slider(s->volume, Modifier{}.fillMaxWidth()),
        Row(SegmentedButtons(s->choice, {"a", "b", "c"}),
            // Its options change, and one goes away, while the list is open.
            Dropdown(s->choice, std::vector<std::string>(s->extra ? 20 : 2, "option")),
            Box(Modifier{}.key("pick-" + std::to_string(idx)),
                If(s->extra, [s] { return Dropdown(s->choice, {"x", "y", "z"}); }))),
        Box(
            Modifier{}.key("bar-" + std::to_string(idx)).fillMaxWidth().height(6)
                      .background(Colors::trackOff).cornerRadius(3),
            Box(Modifier{}.fillMaxWidth(s->progress).height(6)
                          .background(Colors::primary).cornerRadius(3))
        )
    );
}

Element MainScreen(State<bool> dark, std::vector<CardDataPtr> sections) {
    std::vector<Element> kids;
    kids.push_back(Row(
        Modifier{}.fillMaxWidth(),
        Text("Miune fuzz"),
        Spacer(Modifier{}.weight(1)),
        Switch(dark, Modifier{}.clickable([dark]() mutable { dark = !dark; }))));
    kids.push_back(Spacer(Modifier{}.size(0, 8)));
    for (size_t i = 0; i < sections.size(); ++i) {
        kids.push_back(Section(SectionCard, sections[i], static_cast<int>(i)));
        kids.push_back(Spacer(Modifier{}.size(0, 8)));
    }
    // A LAZY list at the root: only the visible window is composed, and
    // items recycle as the fuzzer's wheel events scroll it.
    kids.push_back(Box(
        Modifier{}.fillMaxWidth().height(140).background(Colors::surface)
                  .cornerRadius(8).border(Colors::border),
        LazyColumn(Modifier{}.fillMaxWidth().height(120), 60, 24,
                   [](int i) -> Element {
                       return Box(Modifier{}.fillMaxWidth().height(24)
                                             .padding(4, 2),
                                  Text("lazy " + std::to_string(i)));
                   })));
    // A horizontally scrollable strip of colored swatches.
    kids.push_back(Spacer(Modifier{}.size(0, 8)));
    kids.push_back(Box(
        Modifier{}.fillMaxWidth().height(44).background(Colors::surface)
                  .cornerRadius(8).border(Colors::border),
        ScrollRow(Modifier{}.fillMaxWidth().height(40),
                  For(30, [](int i) -> Element {
                      return Box(Modifier{}.size(36, 36).cornerRadius(6)
                                        .background(Color::fromHex(
                                            0xFF000000u |
                                            (uint32_t)((i * 41) % 0xFFFFFF))),
                                 Text(""));
                  }))));
    return Column(
        Modifier{}.fillMaxWidth().fillMaxHeight()
                  .background(currentTheme().background).padding(12),
        std::move(kids));
}

Element FuzzApp(State<bool> dark, std::vector<CardDataPtr> sections) {
    return WithTheme(dark ? Theme::Dark() : Theme::Light(),
                     Section(MainScreen, dark, sections));
}

// ---------------------------------------------------------------------------
// The fuzzer driver.
// ---------------------------------------------------------------------------
int runFuzz(uint64_t seed, int iterations, int sectionCount) {
    g_sentinelCounter = 0;
    Rng rng(seed);

    std::vector<CardDataPtr> sections;
    for (int i = 0; i < sectionCount; ++i) {
        auto s = std::make_shared<CardData>();
        std::vector<Item> items;
        for (int j = 0; j < 3; ++j) {
            items.push_back(Item{j, "i" + std::to_string(i) + "-" + std::to_string(j)});
        }
        s->items = std::move(items);
        sections.push_back(s);
    }
    State<bool> dark = mutableStateOf(false);

    std::vector<std::string> errors;
    Composer comp(elementRoot([dark, sections]() -> Element {
        return FuzzApp(dark, sections);
    }));
    comp.setErrorHandler([&errors](const std::string& m) { errors.push_back(m); });
    comp.setViewport(900, 700);
    comp.update();

    // Baselines after the first (warm-up) pass: with the fixed-position card
    // structure, NO fuzz action creates a group afterwards (conditional
    // blocks and lists toggle inside their containers, not between them), so
    // any growth beyond a small slack is a per-pass group leak.
    const int nodeBase = comp.stats().nodeCount;
    const int groupBase = comp.stats().groupCount;
    const int nodeCap = nodeBase * 3 + 200;      // leaks explode far past this
    const int groupSlack = sectionCount * 2 + 50;
    std::vector<std::string> sentinelBase = collectSentinels(*comp.rootNode());

    long long clock = 0;
    int clicks = 0;
    int holds = 0;

    for (int iter = 0; iter < iterations; ++iter) {
        const int act = rng.range(0, 100);
        if (act < 18 && !sections.empty()) {
            // Flip a random section's conditional block.
            CardDataPtr s = sections[rng.range(0, sectionCount)];
            s->extra = !s->extra;
        } else if (act < 36 && !sections.empty()) {
            // Shuffle a random section's keyed item list.
            CardDataPtr s = sections[rng.range(0, sectionCount)];
            std::vector<Item> items = s->items.value();
            if (items.size() >= 2) {
                const int a = rng.range(0, static_cast<int>(items.size()));
                const int b = rng.range(0, static_cast<int>(items.size()));
                std::swap(items[a], items[b]);
                s->items = std::move(items);
            }
        } else if (act < 50 && comp.rootNode()) {
            // Click a random interactive node (clickable or focusable).
            std::vector<Node*> targets;
            forEachNode(*comp.rootNode(), [&](Node& n) {
                if (n.mod.clickable_ || n.isFocusable()) targets.push_back(&n);
            });
            if (!targets.empty()) {
                Node* t = targets[rng.range(0, static_cast<int>(targets.size()))];
                const int cx = t->bounds.x + t->bounds.w / 2;
                const int cy = t->bounds.y + t->bounds.h / 2;
                comp.handleMouseDown(cx, cy);
                comp.handleMouseUp(cx, cy);
                ++clicks;
            }
        } else if (act < 64 && comp.rootNode()) {
            // Press a node, let a recomposition happen WHILE held (possibly
            // destroying the pressed node via a conditional toggle), then
            // release — the pressed-node-lifetime hazard.
            std::vector<Node*> targets;
            forEachNode(*comp.rootNode(), [&](Node& n) {
                if (n.mod.clickable_ || n.isFocusable()) targets.push_back(&n);
            });
            if (!targets.empty()) {
                Node* t = targets[rng.range(0, static_cast<int>(targets.size()))];
                const int cx = t->bounds.x + t->bounds.w / 2;
                const int cy = t->bounds.y + t->bounds.h / 2;
                comp.handleMouseDown(cx, cy);
                if (!sections.empty() && rng.chance(70)) {
                    CardDataPtr s = sections[rng.range(0, sectionCount)];
                    s->extra = !s->extra;   // may destroy the pressed node
                }
                comp.update();
                comp.handleMouseUp(cx, cy);
                ++holds;
            }
        } else if (act < 72) {
            // Random hover churn (hit-testing, hover state).
            const int x = rng.range(0, 900), y = rng.range(0, 700);
            comp.handleMouseMove(x, y);
            // With a list open: somewhere into it, or beside it.
            if (Node* p = comp.popupNode()) {
                const int px = p->bounds.x + rng.range(-5, 60);
                const int py = p->bounds.y + rng.range(-100, 130);
                comp.handleMouseDown(px, py);
                if (rng.chance(50)) comp.handleMouseMove(px, y);
                if (rng.chance(50)) comp.update();
                comp.handleMouseUp(px, py);
            }
        } else if (act < 82) {
            dark = !dark;   // theme flip — recomposes themed sections
        } else if (act < 92 && comp.rootNode()) {
            // Tab focus traversal + keyboard activation churn.
            comp.handleKeyDown(Key::Tab,
                               rng.chance(30) ? Mods::Shift : Mods::None);
            if (rng.chance(40))
                comp.handleKeyDown(rng.chance(50) ? Key::Enter : Key::Space);
            // Shortcut keys, and ones that only a focused widget may take.
            if (rng.chance(40)) {
                const char keys[] = "x+q";
                const char c = keys[rng.range(0, 3)];
                comp.handleKeyDown(static_cast<Key>(c == '+' ? 0x6B : c - 'a' + 'A'),
                                   rng.chance(20) ? Mods::Ctrl : Mods::None,
                                   static_cast<char32_t>(c), rng.chance(10));
            }
            if (rng.chance(10)) comp.handleKeyDown(Key::Escape);
            comp.update();
        } else if (act < 94 && comp.rootNode()) {
            // Mouse-wheel churn over the scroll containers.
            comp.handleMouseWheel(rng.range(0, 900), rng.range(0, 700),
                                  rng.chance(50) ? 1.f : -1.f);
            comp.update();
        } else if (act < 97 && comp.rootNode()) {
            // Horizontal-wheel churn (ScrollRow).
            comp.handleMouseWheel(rng.range(0, 900), rng.range(0, 700),
                                  rng.chance(50) ? 1.f : -1.f, true);
            comp.update();
        } else if (act < 100 && comp.rootNode()) {
            // Click a text widget (field or area) and type into it.
            std::vector<Node*> fields;
            forEachNode(*comp.rootNode(), [&](Node& n) {
                if (n.kind == NodeKind::TextField || n.kind == NodeKind::TextArea)
                    fields.push_back(&n);
            });
            if (!fields.empty()) {
                Node* f = fields[rng.range(0, static_cast<int>(fields.size()))];
                comp.handleMouseDown(f->bounds.x + f->bounds.w / 2,
                                     f->bounds.y + f->bounds.h / 2);
                const char chars[] = "abcXYZ 123!?\n";
                const int n = rng.range(1, 4);
                for (int k = 0; k < n; ++k) {
                    const char ch = chars[rng.range(0, (int)(sizeof chars - 1))];
                    if (ch == '\n') {
                        comp.handleKeyDown(Key::Enter);
                    } else {
                        comp.handleText(std::string_view(&ch, 1));
                    }
                }
                if (rng.chance(50))
                    comp.handleKeyDown(rng.chance(50) ? Key::Backspace
                                                      : Key::Left);
                if (rng.chance(30)) comp.handleKeyDown(Key::Up);
                comp.update();
            }
        }
        // (else: nothing — an idle pass)

        // One host "frame": advance the virtual clock, tick effects, compose.
        clock += rng.range(1, 120);
        comp.runEffects(clock);
        comp.update();

        // ---- invariants ----
        if (!errors.empty()) {
            std::printf("FUZZ FAIL (iter %d): unexpected error reported: %s\n",
                        iter, errors[0].c_str());
            return 1;
        }
        if (comp.stats().nodeCount > nodeCap) {
            std::printf("FUZZ FAIL (iter %d): node count %d > cap %d "
                        "(base %d) — runaway node growth/leak\n",
                        iter, comp.stats().nodeCount, nodeCap, nodeBase);
            return 1;
        }
        if (comp.stats().groupCount > groupBase + groupSlack) {
            std::printf("FUZZ FAIL (iter %d): group count %d exceeds base %d "
                        "+ slack %d — groups created per pass\n",
                        iter, comp.stats().groupCount, groupBase, groupSlack);
            return 1;
        }
        if ((iter & 63) == 0 && comp.rootNode()) {
            const std::vector<std::string> now = collectSentinels(*comp.rootNode());
            if (now != sentinelBase) {
                std::printf("FUZZ FAIL (iter %d): kept object identity "
                            "changed — groups recreated instead of reused\n",
                            iter);
                return 1;
            }
        }
    }

    // Final sanity: the tree still materializes and renders.
    comp.update();
    if (!comp.rootNode()) {
        std::printf("FUZZ FAIL: tree lost at the end of the run\n");
        return 1;
    }
    std::printf("fuzz ok: seed=%llu iterations=%d sections=%d "
                "(clicks=%d holds=%d nodes=%d groups=%d errors=%zu)\n",
                static_cast<unsigned long long>(seed), iterations, sectionCount,
                clicks, holds, comp.stats().nodeCount, comp.stats().groupCount,
                errors.size());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    uint64_t seed = 12345;
    int iterations = 3000;   // ctest default; ASan runs ~50x slower — use
                             // --iterations for real stress runs
    int sections = 8;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            seed = std::strtoull(argv[++i], nullptr, 10);
        } else if (std::strcmp(argv[i], "--iterations") == 0 && i + 1 < argc) {
            iterations = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--sections") == 0 && i + 1 < argc) {
            sections = std::atoi(argv[++i]);
        } else {
            std::printf("usage: miune_fuzz_tests [--seed N] [--iterations N] "
                        "[--sections N]\n");
            return 2;
        }
    }
    return runFuzz(seed, iterations, sections);
}
