// Miune — the recomposition engine.
//
// Modeled after Jetpack Compose:
//  - sections emit nodes into a slot table (here: groups)
//  - reading a MutableState inside a group records a dependency
//  - writing a MutableState marks exactly the reading groups dirty
//  - update() re-runs dirty groups ("recomposition"), reconciles the emitted
//    nodes against the previous ones (positional identity + optional keys),
//    then re-measures and re-places the tree.
//
// Threading: single-threaded UI loop. State writes defer recomposition to the
// next update() call. Only post() may be called on another thread.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/key.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/menu_item.hpp"
#include "miune/core/menu_node.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/pointer.hpp"
#include "miune/core/post_queue.hpp"
#include "miune/core/state.hpp"
#include "miune/core/text_lines.hpp"
#include "miune/core/theme.hpp"

namespace miune { inline namespace v1 {

class Composer;
class ComposeScope;

// Format an exception for error reporting. Never throws; returns a stable
// string even for non-std exceptions.
inline std::string describeException(std::exception_ptr ep) {
    if (!ep) return "unknown error";
    try {
        std::rethrow_exception(ep);
    } catch (const std::exception& e) {
        return e.what();
    } catch (...) {
        return "non-std exception";
    }
}

namespace detail {

[[noreturn]] inline void throwRanTwice(const std::source_location& where) {
    std::string place;
    if (where.line() != 0) {
        place = " (" + std::string(where.file_name()) + ":" + std::to_string(where.line()) + ")";
    }
    throw std::logic_error(
        "miune: the same watch(), keep() or the like" + place +
        " ran twice in one run of a section, so what it keeps could be mixed up. A function "
        "called twice needs a section for each call, Section(Gauge, speed). For a loop use "
        "ForEach(items, keyedBy(&Item::id), ItemRow).");
}

// Whether a function returns an Element, by its name as std::source_location gives it:
// "miune::v1::Element Ship(int)". Each compiler writes that in its own way. A name that
// does not tell, such as of a lambda or an auto function, counts as yes.
constexpr bool mayReturnElement(std::string_view function) {
    // CallInSection: Clang also asks with the name of watch() itself, for a call in a lambda.
    for (const std::string_view unknown :
         {"lambda", "operator()", "operator ()", "(anonymous class", "CallInSection"}) {
        if (function.contains(unknown)) {
            return true;
        }
    }
    const std::string_view result = function.substr(0, function.find('('));
    if (!result.contains(' ') || result.starts_with("auto ") || result.contains(" auto ")) {
        return !function.empty();   // without a function, it is a global
    }
    constexpr std::string_view element = "Element ";
    const std::size_t at = result.find(element);
    return at != std::string_view::npos &&
           (at == 0 || result[at - 1] == ' ' || result[at - 1] == ':');
}

// Not constexpr, so that a call of it does not compile where a CallInSection is made.
inline void this_works_only_in_a_function_that_returns_an_Element() {}

// The place of a watch() or the like in the code. It does not compile in a function that
// is no section, such as a helper that returns an int.
struct CallInSection {
    // Not explicit: it is made from the default argument of the call.
    consteval CallInSection(std::source_location place) : where(place) {
        if (!mayReturnElement(place.function_name())) {
            this_works_only_in_a_function_that_returns_an_Element();
        }
    }
    std::source_location where;
};

// The objects one group keeps, each on the heap so that a reference to one stays valid
// as more are added. An object belongs to the call that made it, its place in the code, so
// a call in an `if` takes nothing from the calls after it. The same call twice in one run
// is an error: nothing tells the two apart when one of them is left out.
class KeptObjects {
public:
    KeptObjects() = default;
    KeptObjects(const KeptObjects&) = delete;
    KeptObjects& operator=(const KeptObjects&) = delete;
    ~KeptObjects() { clear(); }

    void startRun() {
        for (const auto& kept : m_objects) {
            kept->reached = false;
        }
    }

    // The object of this call, made by make() the first time.
    template <typename T, typename F>
    T& at(F& make, const std::source_location& where) {
        for (const auto& any : m_objects) {
            if (!sameCall(any->where, where)) {
                continue;
            }
            if (auto* kept = dynamic_cast<Kept<T>*>(any.get())) {
                if (kept->reached) {
                    throwRanTwice(where);
                }
                kept->reached = true;
                return kept->object;
            }
        }
        auto made = std::make_unique<Kept<T>>(make);
        made->where = where;
        T& object = made->object;
        m_objects.push_back(std::move(made));
        return object;
    }

    // Destroys what this run did not reach, the last one made first, because an object may
    // use the ones made before it.
    void endRun() {
        for (std::size_t i = m_objects.size(); i-- > 0;) {
            if (!m_objects[i]->reached) {
                m_objects.erase(m_objects.begin() + static_cast<std::ptrdiff_t>(i));
            }
        }
    }

    void clear() {
        while (!m_objects.empty()) {
            m_objects.pop_back();
        }
    }

private:
    static bool sameCall(const std::source_location& a, const std::source_location& b) {
        return a.line() == b.line() && a.column() == b.column() &&
               std::string_view(a.file_name()) == b.file_name();
    }

    struct AnyKept {
        AnyKept() = default;
        AnyKept(const AnyKept&) = delete;
        AnyKept& operator=(const AnyKept&) = delete;
        virtual ~AnyKept() = default;
        std::source_location where;
        bool reached = true;
    };
    // Made in place, so T needs neither a copy nor a move.
    template <typename T>
    struct Kept final : AnyKept {
        template <typename F>
        explicit Kept(F& make) : object(make()) {}
        T object;
    };

    std::vector<std::unique_ptr<AnyKept>> m_objects;
};

[[noreturn]] inline void throwOutsideSection() {
    throw std::logic_error(
        "miune: watch(), keep() and the like keep something for a section, so they work only "
        "while its function runs, not in an action, a drawing function or a global. Call them at "
        "the top of the section and use the result there. State for the whole app goes in the "
        "top section, which passes it down.");
}

// Which function a section is. Two sections that take turns at one place in the
// tree must not get what the other one keeps.
struct SectionId {
    std::type_index type{typeid(void)};
    void (*function)() = nullptr;   // tells functions of the same type apart
    std::string key;                // of a row in a list, which may move

    template <typename F>
    static SectionId of(const F& fn) {
        SectionId id;
        id.type = typeid(F);
        if constexpr (std::is_pointer_v<F> && std::is_function_v<std::remove_pointer_t<F>>) {
            id.function = reinterpret_cast<void (*)()>(fn);
        }
        return id;
    }
    bool operator==(const SectionId&) const = default;
};

} // namespace detail

// The unit of recomposition: one section call site.
struct Group {
    int id = -1;
    detail::SectionId section;
    Group* parent = nullptr;
    bool active = false;            // still present in the tree
    bool dirty = true;
    uint64_t lastRecomposeGen = 0;  // set when this group ran in a pass
    std::function<void(ComposeScope&)> fn;

    std::vector<SlotEntry> children;   // committed entries
    std::vector<SlotEntry> fresh;      // entries produced by the current run
    // What the part keeps, in the order of its calls (watch(), keep(), ...).
    detail::KeptObjects kept;
    // States this group read during its last run. Mirrors
    // StateBase::readers_, so every pointer in here is alive.
    std::unordered_set<const StateBase*> deps;
    bool building = false;   // its function runs now
    // The theme in effect when this group last composed (a State copy, set
    // while inside a ThemeNode's subtree). State copies share storage with the
    // theme, so this never dangles — unlike a raw pointer into a ThemeNode,
    // which can be destroyed by reconciliation. Restored when the group
    // recomposes on its own, so currentTheme() keeps resolving for isolated
    // recompositions.
    bool hasTheme = false;
    State<Theme> themeState;

    // Reuse this slot for a new group: drop ALL state left by the previous
    // occupant (which was deactivated). The object keeps its address and id,
    // so any Group* still held — e.g. a dirty-list snapshot taken before this
    // pass — stays valid and is safely skipped by the active check, instead
    // of dangling into a replaced slot.
    void reset() {
        parent = nullptr;
        active = false;
        dirty = true;
        lastRecomposeGen = 0;
        fn = nullptr;
        section = {};
        children.clear();
        fresh.clear();
        kept.clear();
        deps.clear();
        hasTheme = false;
        themeState = State<Theme>();
    }
};

// What opened a menu: the keyboard highlights its first item.
enum class MenuOpenedBy { Pointer, Keyboard };

// ---------------------------------------------------------------------------
// Composer
// ---------------------------------------------------------------------------
class Composer {
public:
    using RootFn = std::function<void(ComposeScope&)>;

    struct Stats {
        int nodeCount = 0;   // nodes in the current (active) tree
        int groupCount = 0;  // total groups ever created (active + retired);
                             // grows only with structural churn, never per pass
    };

    explicit Composer(RootFn root);

    Composer(const Composer&) = delete;
    Composer& operator=(const Composer&) = delete;

    // ---- setup -----------------------------------------------------------
    void setRoot(RootFn fn) {
        rootFn_ = std::move(fn);
        compositionDone_ = false;
        recomposePending_ = true;
    }
    void setViewport(int w, int h) {
        viewportW_ = w;
        viewportH_ = h;
        layoutDone_ = false;
        markDamageAll();   // a resize repaints everything
    }
    // The size of the window, in DIPs.
    Size viewport() const { return {viewportW_, viewportH_}; }
    // What the host fills the window with before draw(): the background of the
    // theme around the whole app, and the light one when there is none.
    Color background() const { return background_; }
    void setMeasureCanvas(Canvas* cv) { measureCanvas_ = cv; }

    // ---- dirty-region invalidation ---------------------------------------
    // The union of everything that needs repainting since the last frame, in
    // viewport DIP coordinates. Input handlers and recomposition mark damage;
    // the host clips its redraw to it and falls back to a full repaint when
    // the damage is unknown or the canvas was recreated.
    void markDamage(const Rect& r) {
        if (damageFull_) return;
        if (r.w <= 0 || r.h <= 0) return;
        damage_ = damage_.merged(r);
    }
    // All that a node draws, with the outer half of a wide border. The host adds
    // that of a line up to 2 DIPs wide, such as a focus ring.
    void markDamage(const Node& n) { markDamage(drawnArea(n, n.bounds)); }
    void markDamageAll() {
        damageFull_ = true;
        damage_ = {};
    }
    // Consumed by the host after update() returned true. Returns false when
    // the damage is unknown (a full repaint is required) or nothing is dirty;
    // otherwise returns the damaged region and clears it for the next frame.
    bool takeDirtyRegion(Rect& out) {
        if (damageFull_) {
            damageFull_ = false;
            return false;
        }
        if (damage_.w > 0 && damage_.h > 0) {
            out = damage_;
            damage_ = {};
            return true;
        }
        damage_ = {};
        return false;
    }

    // ---- error handling ---------------------------------------------------
    // Production hardening: nothing inside the engine ever lets a user-code
    // exception escape. Coroutine bodies, section bodies, and click
    // handlers that throw are caught, reported through this handler, and the
    // engine keeps running (the failing piece is left dead / retried).
    // The default handler prints to stderr.
    using ErrorHandler = std::function<void(const std::string&)>;
    void setErrorHandler(ErrorHandler h) { errorHandler_ = std::move(h); }

    // Report a runtime error. Also used by the host loop / user code for
    // backend-level failures. Never throws.
    void reportError(const std::string& msg);

    // ---- frame -----------------------------------------------------------
    // Recomposition + layout if needed. Returns true when a repaint is due.
    bool update() {
        if (closed_) {
            return false;
        }
        closedMenu_.reset();
        const bool changed = needsRecompose() || !layoutDone_;
        if (changed && runPass()) {
            runPass();
        }
        const bool repaint = changed || repaintPending_;
        repaintPending_ = false;
        return repaint;
    }

    // Draws the current tree. Call only after update() returned true.
    void draw(Canvas& cv) {
        if (root_) drawEntry(cv, *root_);
        for (const OpenModal& modal : modals_) {
            if (modal.node) {
                drawNode(cv, *modal.node);
            }
        }
        if (popupNode_) popupNode_->drawPopup(cv);
        drawTooltip(cv);
    }

    bool needsRecompose() const { return !compositionDone_ || recomposePending_; }
    bool needsRepaint() const { return repaintPending_ || needsRecompose(); }

    // ---- input (logical DIP coordinates) --------------------------------
    // mods are the held modifier keys, passed on in PointerEvents. The
    // host must keep reporting moves outside of the window while a button is
    // held (mouse capture).
    void handleMouseMove(int x, int y, Mods mods = {});
    void handleMouseLeave();
    // timeMs: when the press happened, on any steady clock. Without it, no
    // two clicks count as a double click.
    void handleMouseDown(int x, int y, PointerButton button = PointerButton::Left,
                         Mods mods = {}, long long timeMs = -1);
    void handleMouseUp(int x, int y, PointerButton button = PointerButton::Left,
                       Mods mods = {});
    // The host lost the mouse while a button was held, so its release will not
    // be reported: end any press or drag without a click.
    void handleMouseCancel();
    // The longest time between the presses of a double click.
    void setDoubleClickTime(long long ms) { doubleClickMs_ = ms; }
    // Send the wheel delta (in notches, positive = up/left) to the topmost
    // element with pointerInput or scroll container under (x, y). One that has
    // no more to show leaves it to the container around it. Fractions are fine
    // when scrolling: precision touchpads and free-spinning wheels send a
    // fraction of a notch per event, and what is too small to move a whole DIP
    // is carried over.
    // horizontal routes to a container's onHScroll (horizontal wheel /
    // Shift+wheel); otherwise onScroll.
    // No-op when there is none under the point.
    void handleMouseWheel(int x, int y, float notches, bool horizontal = false,
                          Mods mods = {});
    // The mouse pointer to show (Modifier::cursor): the one of the topmost
    // element under the mouse or, while a button is held, of the element it
    // was pressed on. Default when the mouse is outside or nothing sets one.
    // A host asks again after input and after update().
    Cursor cursor();

    // ---- keyboard / focus ------------------------------------------------
    // Route text/keyboard input to the focused node (a TextField; see Key).
    // Consumed input schedules a repaint; unused keys are ignored.
    //
    // A key press goes, in order, to: an open popup (Escape closes it), the
    // focused widget, a focused clickable (Enter and Space click it), the
    // Modifier::onKey handlers, then Tab (moves focus) and Escape (drops
    // focus). ch is the character the key types without Ctrl and Alt (see
    // KeyEvent), 0 if none; repeat marks a held key. Returns true when the
    // key was used; a host may then drop the character message it makes.
    void handleText(std::string_view text);
    bool handleKeyDown(const KeyEvent& e);
    bool handleKeyDown(Key key, Mods mods = {}, char32_t ch = 0, bool repeat = false) {
        return handleKeyDown(KeyEvent{key, mods, ch, repeat});
    }
    void clearFocus();
    Node* focusedNode() const { return focusedNode_; }

    // ---- tooltips (Modifier::tooltip) -------------------------------------
    // How long the pointer rests on an element before its tooltip shows.
    static constexpr long long kTooltipDelayMs = 500;
    static constexpr int kTooltipMaxWidth = 320;   // DIPs; longer text wraps
    // The element whose tooltip shows, or nullptr.
    const Node* tooltipNode() const { return tipShown_ ? tipNode_ : nullptr; }
    // Where it shows (empty when none).
    Rect tooltipRect() const { return tipShown_ ? tipRect_ : Rect{}; }

    // ---- popup -----------------------------------------------------------
    // Show n's popup (Node::drawPopup) above everything else; there is only one
    // at a time. While it is open the rest of the window does not react to the
    // mouse: a press elsewhere only closes it. So do Escape and a change of
    // focus, and it goes away with its node.
    void openPopup(Node& n);
    void closePopup();
    // The node whose popup is open, or nullptr.
    Node* popupNode() const { return popupNode_; }
    // Shows a menu as the popup, at a point of the window or, without one, below
    // the owner. It closes when an item is picked, and with its owner. While it is
    // open it gets every key.
    void openMenu(Node& owner, std::vector<MenuItem> items, Theme theme,
                  std::optional<Point> at, MenuOpenedBy by);

    // Tab / Shift+Tab focus traversal: move focus to the next (or previous,
    // when reverse) focusable node in draw order — text widgets get the
    // caret at the end, clickable nodes get a focus ring — wrapping around.
    void focusNext(bool reverse = false);
    // After the next layout, focuses the first element inside n that takes
    // focus (n itself, or one of its children), as Tab would. For a node that
    // has just shown new content, such as a panel that opened.
    void focusAfterLayout(Node& n) { focusAfterLayout_ = &n; }

    // ---- state plumbing --------------------------------------------------
    void markGroupDirty(int groupId);
    void markRecomposePending() { recomposePending_ = true; }

    // Run fn outside of composition, with the states it reads recorded as if
    // the group's own body had read them: a later write recomposes the group.
    // currentTheme() resolves to the group's theme. Used by DrawArea, whose
    // onDraw runs while painting. Passes on what fn throws.
    template <typename F>
    void trackReads(int groupId, F&& fn);

    // Run fn in the middle of a section, but not as a part of it: what fn reads
    // does not recompose the section.
    template <typename F>
    void outsideSection(F&& fn) {
        struct Restore {
            Composer& self;
            std::vector<Group*> sections = std::exchange(self.groupStack_, {});
            ~Restore() { self.groupStack_ = std::move(sections); }
        } restore{*this};
        fn();
    }

    // Id of the group whose section body is currently executing.
    int activeGroupId() const {
        return groupStack_.empty() ? -1 : groupStack_.back()->id;
    }

    Size measureText(std::string_view text, const Font& font) {
        if (measureCanvas_) return measureCanvas_->measureText(text, font);
        return Size{static_cast<int>(text.size() * 7),
                    static_cast<int>(font.size * 1.4f)};
    }

    const Stats& stats() const { return stats_; }

    // The root scene node (after the first layout pass).
    Node* rootNode() const { return rootNode_; }
    // The group of the root section, from which all nodes are reached; null
    // before the first update().
    const Group* rootGroup() const { return root_; }

    // ---- section coroutines ------------------------------------------------
    // The coroutine layer (section_coroutine.hpp) registers resume/cancel thunks; the
    // host loop drives everything with runCoroutines() each timer tick / frame.
    ~Composer();
    long long nowMs() const { return nowMs_; }
    int addCoroutine(std::function<void()> resume, std::function<void()> cancel);
    void removeCoroutine(int id);
    void scheduleCoroutineDelay(int id, long long ms);
    void scheduleCoroutineFrame(int id);
    void runCoroutines(long long nowMs);
    void cancelAllCoroutines();

    // Takes everything off the screen, as when the window closes: coroutines stop,
    // and what each part keeps is destroyed, inner parts before the part around
    // them. After it, update() builds nothing. The destructor calls it too.
    void close();
    // When the host must call runCoroutines() next: the earliest pending delay()
    // deadline, or nowMs() when a coroutine waits for the next frame. -1 when no
    // coroutine is waiting, so an idle host needs no timer.
    long long nextCoroutineDeadlineMs() const;

    // ---- work from other threads ------------------------------------------
    // Have runPosted() call fn on the UI thread, in the order posted. Any
    // thread may call this, as long as the Composer exists.
    void post(std::function<void()> fn) { postQueue_->post(std::move(fn)); }
    // For the host: runs what was posted, and tells whether there was any. What
    // a function throws goes to the error handler.
    bool runPosted();
    // For the host: called when something was posted, on the posting thread. It
    // is not called again until a runPosted() has found nothing, so keep
    // calling that, at the host's own pace: a busy thread then cannot flood
    // the host with wake-ups. fn must not call back into the Composer.
    void setPostWake(std::function<void()> fn) { postQueue_->setWake(std::move(fn)); }
    // For CrossThreadState, which may outlive the Composer.
    const std::shared_ptr<detail::PostQueue>& postQueue() const { return postQueue_; }

    // ---- ComposeScope internals ------------------------------------------
    Group& currentGroup() { return *groupStack_.back(); }
    ComposeScope& scope();

    template <typename T, typename... Args>
    T& emit(Modifier m, Args&&... args);

    template <typename T, typename... Args>
    T& emitKeyed(std::string key, Modifier m, Args&&... args);

    Group* beginNestedGroup(std::function<void(ComposeScope&)> fn,
                            const detail::SectionId& section = {});

    void runGroupBody(Group& g);

    // The object of this call in the current group, made by make() the first
    // time. App code calls watch(), keep() and keepResultOf() instead.
    template <typename T, typename F>
    T& keep(F&& make, const std::source_location& where = {});

private:
    friend class ComposeScope;
    friend class StateBase;   // maintains Group::deps

    // What a node draws on with these bounds. The host adds 1 DIP around it, the
    // outer half of a line of 2.
    static Rect drawnArea(const Node& n, const Rect& bounds) {
        if (bounds.w <= 0 || bounds.h <= 0) {
            return {};
        }
        const float border = n.mod.border_ ? n.mod.border_->width : 0.f;
        int outside = std::max(static_cast<int>(std::ceil(border / 2.f)), n.drawsOutside());
        if (const auto ring = n.focusRing()) {
            const Rect& r = ring->rect;
            const Rect& b = n.bounds;
            outside = std::max({outside, 1 + b.x - r.x, 1 + b.y - r.y, 1 + r.right() - b.right(),
                                1 + r.bottom() - b.bottom()});
        }
        return bounds.outset(std::max(0, outside - 1));
    }

    // Recomposes if needed, and lays out. True when the layout asks for another
    // pass before the frame is drawn: a LazyColumn learns its height there, and
    // with it how many items it shows.
    bool runPass() {
        const bool recompose = needsRecompose();
        if (recompose) {
            recomposeAll();
        }
        const bool settled = !needsRecompose();   // not after a root that threw
        layout();
        if (root_) {
            collectMoveDamage(*root_, Rect{0, 0, viewportW_, viewportH_});
        }
        const bool again = settled && needsRecompose();
        if (recompose) {
            // After layout the bounds are final: mark the recomposed groups'
            // subtrees dirty (their content and/or layout changed).
            collectRecomposeDamage();
            refreshHoverIfNeeded();
        }
        return again;
    }

    RootFn rootFn_;
    std::vector<std::unique_ptr<Group>> groups_;   // registry; id == index
    // Deactivated group slots, reusable by createGroup: lazy-list item groups
    // leave composition as the visible window shifts, so without slot reuse
    // the registry would grow without bound (every scrolled-away item leaves
    // a retired group behind).
    std::vector<size_t> freeGroupSlots_;
    std::vector<Group*> groupStack_;
    std::vector<Group*> dirtyGroups_;
    std::unordered_set<int> dirtySet_;
    Group* root_ = nullptr;
    std::unique_ptr<ComposeScope> scope_;

    bool compositionDone_ = false;
    bool recomposePending_ = true;
    bool repaintPending_ = false;
    bool layoutDone_ = false;
    int viewportW_ = 800;
    int viewportH_ = 600;
    uint64_t generation_ = 0;

    // dirty-region state
    Rect damage_ = {};           // union of damaged areas this frame
    bool damageFull_ = false;    // damage unknown / covers the viewport
    std::vector<Group*> recomposedGroups_;   // groups run this pass (for the
                                             // post-layout damage collect)

    Canvas* measureCanvas_ = nullptr;
    Node* rootNode_ = nullptr;
    Color background_ = Colors::background;
    bool closed_ = false;

    // interaction state
    Node* hoverNode_ = nullptr;
    Node* pressedNode_ = nullptr;
    Node* focusAfterLayout_ = nullptr;
    // The item to focus once the next layout has it in the tree. When nothing in
    // it takes the focus, the one `step` further is next.
    struct ItemTarget {
        ListNode* list = nullptr;
        int item = 0;
        int step = 1;
    };
    ItemTarget itemAfterLayout_;
    bool keyWasLast_ = false;   // the last input was a key, not a mouse button
    Node* focusedNode_ = nullptr;   // receives keyboard input (a TextField)
    Node* popupNode_ = nullptr;     // its popup is open
    // The element with a tooltip under the pointer, since when (-1: the next
    // runCoroutines() starts the wait), and whether its tooltip shows, where.
    Node* tipNode_ = nullptr;
    long long tipSinceMs_ = -1;
    bool tipShown_ = false;
    bool tipBlocked_ = false;   // a press or key: none until another element
    Rect tipRect_{};
    int tipX_ = 0, tipY_ = 0;   // the pointer when it showed
    std::vector<std::string> tipLines_;
    std::vector<std::pair<Node*, Rect>> tooltipRegions_;
    // Elements with hoverBackground or onHover, and those the pointer is over.
    std::vector<std::pair<Node*, Rect>> overRegions_;
    std::vector<Node*> overNodes_;
    Rect popupRect_{};              // ... and is here
    std::unique_ptr<MenuNode> menu_;         // the popup, when it is a menu
    std::unique_ptr<MenuNode> closedMenu_;   // until update(): a call into it may have closed it
    Node* menuOwner_ = nullptr;
    // Elements with contextMenu. The hit regions from `inside` on are those of
    // the elements inside it or above it.
    struct ContextMenuRegion {
        Node* node;
        Rect rect;
        std::size_t inside;
    };
    std::vector<ContextMenuRegion> contextMenuRegions_;
    // The open nodes with isModal(), in the order they opened, and what had the
    // focus before each. A node that is destroyed is set to null here.
    struct OpenModal {
        Node* node;
        Node* focusBefore;
    };
    std::vector<OpenModal> modals_;
    Node* scrollbarNode_ = nullptr; // a scroll container being bar-dragged
    Node* pointerNode_ = nullptr;   // has the pointer since a Press on it
    int pointerButtons_ = 0;        // buttons it saw pressed (PointerButton bits)
    PointerButton pointerDragButton_ = PointerButton::None;
    int pointerX_ = 0;              // where its last Press or Drag was
    int pointerY_ = 0;
    static constexpr int kDragSlop = 4;   // DIPs a press moves to become a drag
    bool pointerDragging_ = false;
    Node* clickNode_ = nullptr;     // the last press, for counting clicks
    PointerButton clickButton_ = PointerButton::None;
    int clickX_ = 0;
    int clickY_ = 0;
    long long clickTimeMs_ = -1;
    int clickCount_ = 0;            // 0 when it did not end in a click
    long long doubleClickMs_ = 500;
    Node* pointerHover_ = nullptr;  // got a Move and no Leave yet
    bool mouseInside_ = false;
    bool mouseDown_ = false;   // left button currently held
    int lastMouseX_ = -1;
    int lastMouseY_ = -1;
    static constexpr float kWheelDipsPerNotch = 48.f;
    float wheelRemainder_ = 0.f;     // DIPs scrolled by less than a whole one
    bool wheelHorizontal_ = false;   // axis of wheelRemainder_
    std::vector<std::pair<Node*, Rect>> hitRegions_;
    // Scroll containers, each before those inside it. A scrollbar lies over
    // the container's content: over the first hitRegionsBelow of hitRegions_.
    struct ScrollbarRegion {
        Node* node;
        Rect visible;
        std::ptrdiff_t hitRegionsBelow;
    };
    std::vector<ScrollbarRegion> scrollbarRegions_;
    // Elements that are interactive or set a pointer, in draw order, with the
    // pointer they show (their own or the one of the element around them).
    struct CursorRegion {
        Node* node;
        Rect rect;
        Cursor cursor;
    };
    std::vector<CursorRegion> cursorRegions_;
    Node* heldCursorNode_ = nullptr;   // shows the pointer while a button is held
    Cursor heldCursor_ = Cursor::Default;

    ErrorHandler errorHandler_;

    std::shared_ptr<detail::PostQueue> postQueue_ = std::make_shared<detail::PostQueue>();

    Stats stats_;

    // scheduler of the section coroutines (section_coroutine.hpp)
    struct CoroutineEntry {
        std::function<void()> resume;  // resumes the coroutine
        std::function<void()> cancel;  // destroys the coroutine frame
        long long deadlineMs = -1;     // -1 → frame waiter
        bool cancelled = false;
    };
    std::vector<std::unique_ptr<CoroutineEntry>> coroutines_;
    std::vector<int> delayQueue_;
    std::vector<int> frameQueue_;
    long long nowMs_ = 0;

    void resumeCoroutine(int id);
    void deactivateGroup(Group& g);

    Group* createGroup(Group* parent, std::function<void(ComposeScope&)> fn);
    Group* matchChildGroup(Group& parent, size_t pos, std::function<void(ComposeScope&)> fn,
                           const detail::SectionId& section);
    void recomposeAll();
    void reconcileGroup(Group& g);
    void collectGroupDamage(Group& g);
    void collectRecomposeDamage();
    void collectMoveDamage(Group& g, const Rect& clip);
    void layout();
    void collectHitRegions(Node& n, const Rect& clip, Cursor inherited);
    void collectHitRegionsGroup(Group& g, const Rect& clip, Cursor inherited);
    Cursor cursorAt(int x, int y, Node*& owner);
    void layoutTopLevelGroup(Group& g, const Constraints& c);
    void findFirstNode(Group& g, Node*& out);
    int countNodesRoot(Group& g);
    void drawNode(Canvas& cv, Node& n);
    void drawEntry(Canvas& cv, Group& g);
    Node* hitTest(int x, int y);
    void refreshHoverIfNeeded();
    // Brings overNodes_ up to the pointer; `later` posts the onHover calls
    // instead of making them, for when the tree is being updated.
    void updatePointerOver(bool later);
    // Drop interaction references to a node that is about to be destroyed, so
    // a later handleMouseUp/refresh can never touch freed memory.
    void clearInteraction(Node* n);
    void focusNode(Node* n, int x, int y);
    void placePopup();
    const ContextMenuRegion* contextMenuAt(int x, int y) const;
    void openContextMenu(const ContextMenuRegion& region, int x, int y);
    // The menu of the focused element or the nearest one around it.
    bool openFocusedContextMenu();
    void updateModals();
    // The part of the tree that takes input: all of it, or the top modal node.
    Group& inputRoot() const {
        return modals_.empty() || !modals_.back().node ? *root_ : *modals_.back().node->contentGroup;
    }
    void updateTooltip(int x, int y);   // the pointer moved to (x, y)
    void hideTooltip();                 // and wait for the next element
    void showTooltip();
    void drawTooltip(Canvas& cv);
    void damageNode(const Node& n);   // the popup included
    // Moves the focus to n as Tab does, and scrolls to it.
    void focusByKey(Node& n);
    void scrollToShow(const Node& n);
    void focusItem(ItemTarget target);
    bool moveInList(const KeyEvent& e);
    // The nodes from below g down to target, inclusive; false when it is not there.
    static bool findPath(Group& g, const Node& target, std::vector<Node*>& path);
    static void drawFocusRing(Canvas& cv, const Node& n);
    void collectFocusable(Node& n, std::vector<Node*>& out);
    void collectFocusableGroup(Group& g, std::vector<Node*>& out);
    // Nodes with onKey handlers, in pre-order; path gets the nodes from the
    // root down to target (inclusive) when target is in the tree.
    void collectKeyNodes(Group& g, Node* target, std::vector<Node*>& all,
                         std::vector<Node*>& stack, std::vector<Node*>& path);
    bool runKeyHandlers(const KeyEvent& e);
    bool sendPointer(Node& n, PointerEvent e, int x, int y, Mods mods);
    void setPointerHover(Node* n, int x, int y, Mods mods);
    void countClick(Node* n, PointerButton button, int x, int y, long long timeMs);
    void collectWheelTargets(Group& g, int x, int y, std::vector<Node*>& out);
    Node* scrollbarAt(int x, int y);
    int countNodes(Node& n);
    int countNodesGroup(Group& g);
};

// ---------------------------------------------------------------------------
// ComposeScope — the handle passed to sections (LEGACY).
//
// This is the classic front-end's handle; the expression-tree DSL in
// <miune/core/element.hpp> is the recommended API for new code. ComposeScope
// is still the engine's composition context (the DSL builds on it), so it
// stays public — but user code should prefer Element-returning functions.
// ---------------------------------------------------------------------------
class ComposeScope {
public:
    // Emit a widget node of type T (constructor: T(Modifier, args...)).
    template <typename T, typename... Args>
    T& emit(Modifier m, Args&&... args) {
        auto node = std::make_unique<T>(std::move(m), std::forward<Args>(args)...);
        T* raw = node.get();
        comp_.currentGroup().fresh.push_back(SlotEntry::makeNode(std::move(node)));
        return *raw;
    }

    // Like emit() but with a stable key used for reconciliation.
    template <typename T, typename... Args>
    T& emitKeyed(std::string key, Modifier m, Args&&... args) {
        auto node = std::make_unique<T>(std::move(m), std::forward<Args>(args)...);
        node->key = std::move(key);
        T* raw = node.get();
        comp_.currentGroup().fresh.push_back(SlotEntry::makeNode(std::move(node)));
        return *raw;
    }

    // Adopt an already-constructed node into the current group, taking
    // ownership. Used by the expression-tree DSL (element.hpp) to commit
    // nodes built off-line into the slot table. Returns the raw pointer.
    Node* adopt(std::unique_ptr<Node> node) {
        Node* raw = node.get();
        comp_.currentGroup().fresh.push_back(SlotEntry::makeNode(std::move(node)));
        return raw;
    }

    // Keeps the place of a child that shows nothing now, so that the children
    // after it stay where they are, and keep what is theirs.
    void leaveEmpty() { comp_.currentGroup().fresh.push_back(SlotEntry::makeGroup(nullptr)); }

    // Define a recomposition boundary. State read inside f only recomposes
    // this group, not its parent. The lambda may take (ComposeScope&) or ().
    template <typename F>
    void section(F&& f, const detail::SectionId& section = {}) {
        Group* g = comp_.beginNestedGroup([f = std::forward<F>(f)](ComposeScope& s) mutable {
            if constexpr (std::is_invocable_v<F&, ComposeScope&>) f(s);
            else f();
        }, section);
        comp_.runGroupBody(*g);
    }

    // Attach a content lambda to a layout node (used by Column/Row/Box).
    // The content group is owned by the node (matched across recompositions
    // through the committed owner node at the same slot position) and is NOT
    // pushed as a separate entry into the parent's slot table.
    template <typename F>
    void scopedContent(Node& owner, F&& f) {
        auto contentFn = [f = std::forward<F>(f)](ComposeScope& s) mutable {
            if constexpr (std::is_invocable_v<F&, ComposeScope&>) f(s);
            else f();
        };
        Group& cur = comp_.currentGroup();
        const size_t nodePos = cur.fresh.size() - 1;  // owner was just emitted
        Group* g = nullptr;
        if (owner.key.empty()) {
            // Unkeyed owner: positional reuse of the committed node at the
            // same slot (stable containers like Column/Row/Box).
            if (nodePos < cur.children.size()) {
                SlotEntry& oe = cur.children[nodePos];
                if (oe.kind == SlotEntry::Kind::Node && oe.node &&
                    oe.node->kind == owner.kind) {
                    g = oe.node->contentGroup;  // reuse across recompositions
                }
            }
        } else {
            // Keyed owner (lazy list items): reuse the committed node with the
            // SAME key. A positional match is wrong here — the visible window
            // shifts, so the committed node at this position may be a
            // DIFFERENT item, and handing its live group to this fresh twin
            // would make the reconcile deactivate a LIVE group.
            for (auto& oe : cur.children) {
                if (oe.kind == SlotEntry::Kind::Node && oe.node &&
                    oe.node->key == owner.key && oe.node->kind == owner.kind) {
                    g = oe.node->contentGroup;
                    break;
                }
            }
        }
        if (!g) g = comp_.createGroup(&cur, contentFn);
        g->fn = contentFn;
        g->active = true;
        g->parent = &cur;
        owner.contentGroup = g;
        comp_.runGroupBody(*g);
    }

private:
    friend class Composer;
    explicit ComposeScope(Composer& c) : comp_(c) {}
    Composer& comp_;
};

// ---------------------------------------------------------------------------
// State glue (state.hpp deferred definitions)
// ---------------------------------------------------------------------------

inline Composer* currentActiveComposer() { return detail::tlsCurrentComposer; }

inline int currentComposerGroupId() {
    Composer* c = currentActiveComposer();
    return c ? c->activeGroupId() : -1;
}

inline void StateBase::recordRead(int groupId) const {
    Composer* c = detail::tlsCurrentComposer;
    if (!c || groupId < 0) return;
    readBy_.store(std::this_thread::get_id(), std::memory_order_relaxed);
    if (readers_[c].insert(groupId).second) {
        c->groups_[static_cast<size_t>(groupId)]->deps.insert(this);
    }
}

inline StateBase::~StateBase() {
    for (auto& [composer, ids] : readers_) {
        for (int id : ids) {
            composer->groups_[static_cast<size_t>(id)]->deps.erase(this);
        }
    }
}

inline void StateBase::forgetReader(Composer* composer, int groupId) const {
    auto it = readers_.find(composer);
    if (it != readers_.end()) {
        it->second.erase(groupId);
        if (it->second.empty()) readers_.erase(it);
        if (readers_.empty()) readBy_.store({}, std::memory_order_relaxed);
    }
}

inline void StateBase::checkWriter() const {
    const std::thread::id reader = readBy_.load(std::memory_order_relaxed);
    if (reader != std::thread::id{} && reader != std::this_thread::get_id()) {
        throw std::logic_error(
            "miune: another thread wrote a State that the screen shows. Use "
            "watchAcrossThreads() or a CrossThreadState for a value that other threads write.");
    }
}

inline void StateBase::notifyChanged() const {
    for (auto& [composer, ids] : readers_) {
        for (int id : ids) composer->markGroupDirty(id);
        composer->markRecomposePending();
    }
}

template <typename T>
inline int MutableState<T>::currentGroupId() const {
    return miune::currentComposerGroupId();
}

// ---------------------------------------------------------------------------
// Composer implementation
// ---------------------------------------------------------------------------

inline ComposeScope& Composer::scope() {
    if (!scope_) scope_.reset(new ComposeScope(*this));
    return *scope_;
}

inline Group* Composer::createGroup(Group* parent, std::function<void(ComposeScope&)> fn) {
    Group* raw = nullptr;
    if (!freeGroupSlots_.empty()) {
        // In-place reuse of a deactivated group's slot: the object keeps its
        // address and id, so stale Group* (dirty-list snapshots, parent
        // entries) never dangle — the active flag + lastRecomposeGen guards
        // keep them from being mis-run.
        const size_t slot = freeGroupSlots_.back();
        freeGroupSlots_.pop_back();
        Group* g = groups_[slot].get();
        g->reset();
        g->id = static_cast<int>(slot);
        g->parent = parent;
        g->active = true;
        g->dirty = true;
        g->fn = std::move(fn);
        raw = g;
    } else {
        auto g = std::make_unique<Group>();
        g->id = static_cast<int>(groups_.size());
        g->parent = parent;
        g->active = true;
        g->dirty = true;
        g->fn = std::move(fn);
        raw = g.get();
        groups_.push_back(std::move(g));
    }
    return raw;
}

inline Group* Composer::matchChildGroup(Group& parent, size_t pos,
                                        std::function<void(ComposeScope&)> fn,
                                        const detail::SectionId& section) {
    const auto isTheSame = [&](size_t i) {
        return i < parent.children.size() &&
               parent.children[i].kind == SlotEntry::Kind::Group && parent.children[i].group &&
               parent.children[i].group->section == section;
    };
    Group* same = isTheSame(pos) ? parent.children[pos].group : nullptr;
    if (!section.key.empty()) {
        // Outwards from where it would be, as a row seldom moves far.
        for (size_t by = 1; !same && by <= std::max(pos, parent.children.size()); ++by) {
            if (isTheSame(pos + by)) {
                same = parent.children[pos + by].group;
            } else if (by <= pos && isTheSame(pos - by)) {
                same = parent.children[pos - by].group;
            }
        }
    }
    if (same) {
        same->fn = std::move(fn);
        same->active = true;
        same->parent = &parent;
        return same;
    }
    Group* g = createGroup(&parent, std::move(fn));
    g->section = section;
    return g;
}

inline Group* Composer::beginNestedGroup(std::function<void(ComposeScope&)> fn,
                                         const detail::SectionId& section) {
    Group& cur = *groupStack_.back();
    const size_t pos = cur.fresh.size();
    Group* g = matchChildGroup(cur, pos, std::move(fn), section);
    cur.fresh.push_back(SlotEntry::makeGroup(g));
    return g;
}

template <typename T, typename... Args>
inline T& Composer::emit(Modifier m, Args&&... args) {
    auto node = std::make_unique<T>(std::move(m), std::forward<Args>(args)...);
    T* raw = node.get();
    currentGroup().fresh.push_back(SlotEntry::makeNode(std::move(node)));
    return *raw;
}

template <typename T, typename... Args>
inline T& Composer::emitKeyed(std::string key, Modifier m, Args&&... args) {
    auto node = std::make_unique<T>(std::move(m), std::forward<Args>(args)...);
    node->key = std::move(key);
    T* raw = node.get();
    currentGroup().fresh.push_back(SlotEntry::makeNode(std::move(node)));
    return *raw;
}

template <typename T, typename F>
inline T& Composer::keep(F&& make, const std::source_location& where) {
    if (groupStack_.empty() || !groupStack_.back()->building) {
        detail::throwOutsideSection();
    }
    return groupStack_.back()->kept.at<T>(make, where);
}

namespace detail {
// The object that watch(), keep() and the like keep for the section that runs now.
template <typename T, typename F>
T& keepInSection(F&& make, const std::source_location& where = {}) {
    if (tlsCurrentComposer == nullptr) {
        throwOutsideSection();
    }
    return tlsCurrentComposer->template keep<T>(std::forward<F>(make), where);
}
} // namespace detail

template <typename F>
inline void Composer::trackReads(int groupId, F&& fn) {
    if (groupId < 0 || groupId >= static_cast<int>(groups_.size()) ||
        !groups_[static_cast<size_t>(groupId)]->active) {
        fn();   // not built by a section: nothing to recompose
        return;
    }
    Group& g = *groups_[static_cast<size_t>(groupId)];
    struct Restore {
        Composer& self;
        Composer* composer = detail::tlsCurrentComposer;
        State<Theme>* theme = detail::tlsThemeState;
        ~Restore() {
            self.groupStack_.pop_back();
            detail::tlsCurrentComposer = composer;
            detail::tlsThemeState = theme;
        }
    };
    groupStack_.push_back(&g);
    Restore restore{*this};
    detail::tlsCurrentComposer = this;
    detail::tlsThemeState = g.hasTheme ? &g.themeState : nullptr;
    fn();
}

// Executes a group body: clears stale deps, runs the fn, reconciles entries.
inline void Composer::runGroupBody(Group& g) {
    g.lastRecomposeGen = generation_;
    for (auto* st : g.deps) st->forgetReader(this, g.id);
    g.deps.clear();
    g.fresh.clear();
    g.kept.startRun();
    g.building = true;

    // Theme context: a group inside a ThemeNode's subtree records the theme
    // that was active when it composed. If the group later recomposes on its
    // own (via recomposeAll, outside the ThemeNode's materialization), restore
    // that theme so currentTheme() keeps resolving to the right scheme. The
    // group holds a State COPY (shares storage with the theme) — safe even if
    // the ThemeNode that established it is replaced by reconciliation.
    State<Theme>* prevTheme = detail::tlsThemeState;
    if (prevTheme) {
        g.themeState = *prevTheme;   // copy — shares storage, never dangles
        g.hasTheme = true;
    } else if (g.hasTheme) {
        detail::tlsThemeState = &g.themeState;
    }

    // Save the previous TLS composer: a nested group (a section) can be run in the middle of an enclosing
    // composition. Unconditionally resetting to nullptr here would leave the
    // enclosing group's LATER state reads untracked, so they'd never trigger
    // recomposition.
    Composer* prevTls = detail::tlsCurrentComposer;
    groupStack_.push_back(&g);
    detail::tlsCurrentComposer = this;
    try {
        if (g.fn) g.fn(scope());
    } catch (...) {
        g.building = false;
        groupStack_.pop_back();
        detail::tlsCurrentComposer = prevTls;
        detail::tlsThemeState = prevTheme;
        throw;
    }
    g.building = false;
    groupStack_.pop_back();
    detail::tlsCurrentComposer = prevTls;
    detail::tlsThemeState = prevTheme;

    reconcileGroup(g);
    g.kept.endRun();   // after the sections inside that left, which may use it
    g.dirty = false;
}

// Reconciliation of fresh entries against committed children, with KEYED
// matching: a fresh node carrying a non-empty key is first matched to the
// committed node with the same key anywhere in the list. This is what lets
// lazy lists recycle item nodes as the visible window shifts — items that
// stay visible keep their node (and interaction state) even as they move
// position. Unkeyed entries keep the original positional behavior.
inline void Composer::reconcileGroup(Group& g) {
    std::vector<SlotEntry> merged;
    merged.reserve(std::max(g.children.size(), g.fresh.size()));

    // key -> index of the committed node with that key.
    std::unordered_map<std::string, size_t> keyed;
    std::vector<bool> used(g.children.size(), false);
    for (size_t i = 0; i < g.children.size(); ++i) {
        const SlotEntry& e = g.children[i];
        if (e.kind == SlotEntry::Kind::Node && e.node && !e.node->key.empty() &&
            !keyed.count(e.node->key)) {
            keyed.emplace(e.node->key, i);
        }
    }

    // Committed nodes carried into merged (reused); everything else is
    // leaving the window and must have its content group deactivated below —
    // the loop only catches TRAILING committed entries, so leading ones
    // (e.g. lazy items scrolled away) need the explicit pass afterwards.
    std::unordered_set<Node*> carried;

    const size_t n = std::max(g.children.size(), g.fresh.size());
    for (size_t i = 0; i < n; ++i) {
        SlotEntry* oe = (i < g.children.size()) ? &g.children[i] : nullptr;
        SlotEntry* ne = (i < g.fresh.size()) ? &g.fresh[i] : nullptr;
        if (ne && ne->kind == SlotEntry::Kind::Node) {
            SlotEntry* match = nullptr;
            if (!ne->node->key.empty()) {
                // Keyed: match the committed node with the same key.
                auto it = keyed.find(ne->node->key);
                if (it != keyed.end() && !used[it->second]) {
                    SlotEntry& ce = g.children[it->second];
                    if (ce.kind == SlotEntry::Kind::Node && ce.node &&
                        ce.node->sameIdentity(*ne->node)) {
                        match = &ce;
                        used[it->second] = true;
                    }
                }
            }
            if (!match && oe && oe->kind == SlotEntry::Kind::Node && oe->node &&
                !used[i] && oe->node->sameIdentity(*ne->node)) {
                match = oe;   // positional fallback (unkeyed / stable position)
                used[i] = true;
            }
            if (match) {
                // Reuse the committed node object (keeps interaction state),
                // copying the freshly-emitted configuration into it.
                if (ne->node->key.empty()) {
                    // Unkeyed positional match: the container's content group
                    // is handed over from the committed node to the reused one.
                    if (match->node->contentGroup &&
                        match->node->contentGroup != ne->node->contentGroup) {
                        deactivateGroup(*match->node->contentGroup);
                    }
                    match->node->contentGroup = ne->node->contentGroup;
                }
                // KEYED match (lazy list items): the committed node KEEPS its
                // own content group. The twin's group (resolved by the keyed
                // search) is either the same group or a stale one from a
                // recycled slot that another node may own — reassigning it
                // here would let this node point at a group that gets reset
                // (or freed) under it, leaving the item with nothing to paint.
                markDamage(*match->node); // as it was drawn, with the old border
                match->node->applyConfig(*ne->node);
                carried.insert(match->node.get());
                merged.push_back(std::move(*match));
                ne->node.reset();  // discard the twin
            } else {
                // Replaced: the fresh node (new key or no match) takes this
                // slot. Do NOT deactivate the committed oe's content group
                // here — with position-independent KEYED matching, oe at this
                // position may be a STAYING item matched elsewhere (it is in
                // `carried`); freeing its group while it stays would leave it
                // pointing at a reset slot and painting nothing. The end-of-
                // reconcile pass deactivates exactly the non-carried groups.
                merged.push_back(std::move(*ne));
            }
        } else if (ne && ne->kind == SlotEntry::Kind::Group) {
            merged.push_back(std::move(*ne));
        }
    }
    // Deactivate child groups that are no longer present.
    std::unordered_set<Group*> present;
    for (auto& e : merged) {
        if (e.kind == SlotEntry::Kind::Group && e.group) present.insert(e.group);
    }
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Group && e.group && !present.count(e.group)) {
            deactivateGroup(*e.group);
        }
    }
    // Any committed node NOT carried into merged is about to be destroyed.
    // Deactivate its content group first (lazy items scrolled away) and drop
    // stale interaction references (they already moved or were dropped above),
    // so a later handleMouseUp/refresh can never touch freed memory — e.g. a
    // button removed by conditional content while pressed.
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            if (!carried.count(e.node.get()) && e.node->contentGroup) {
                deactivateGroup(*e.node->contentGroup);
            }
            clearInteraction(e.node.get());
        }
    }
    g.children = std::move(merged);
    g.fresh.clear();
}

// Recursively marks a group and its subtree as no longer in the tree, then
// releases the group's committed entries and what it keeps.
inline void Composer::deactivateGroup(Group& g) {
    if (!g.active) return;
    g.active = false;
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node && e.node->contentGroup)
            deactivateGroup(*e.node->contentGroup);
        else if (e.kind == SlotEntry::Kind::Group && e.group)
            deactivateGroup(*e.group);
    }
    // Release committed entries: a deactivated group is unreachable from the
    // active tree, so its nodes would otherwise be retained until the Composer
    // dies — a slow leak for conditional content toggled on/off repeatedly.
    // Drop interaction references first (the nodes below are about to be
    // destroyed), then what the group keeps and stale dependency records.
    // Leave-composition semantics: re-entering the group rebuilds fresh state,
    // exactly like Compose.
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            clearInteraction(e.node.get());
        }
    }
    g.children.clear();
    for (auto* st : g.deps) st->forgetReader(this, g.id);
    g.deps.clear();
    g.kept.clear();
    // The slot is reusable: lazy-list item groups leave composition as the
    // window shifts; without recycling them the registry grows unboundedly.
    freeGroupSlots_.push_back(static_cast<size_t>(g.id));
}

// The constructor and destructor live here, where ComposeScope is complete:
// both destroy scope_, and in C++23 std::unique_ptr is constexpr and needs that.
inline Composer::Composer(RootFn root) : rootFn_(std::move(root)) {}

inline Composer::~Composer() {
    if (detail::tlsCurrentComposer == this) detail::tlsCurrentComposer = nullptr;
    close();
    // States can outlive this Composer (globals, handles held by the app):
    // unsubscribe, so a later write does not notify a destroyed Composer.
    for (auto& g : groups_) {
        for (const StateBase* st : g->deps) st->forgetReader(this, g->id);
        g->deps.clear();
    }
    // Last: from here on other threads may destroy what a CrossThreadState showed.
    postQueue_->close();
}

inline void Composer::close() {
    if (closed_) {
        return;
    }
    closed_ = true;
    cancelAllCoroutines();
    // From the root down: each group lets go of its children before what it
    // keeps itself, so an inner part never outlives an object it uses.
    if (root_) {
        deactivateGroup(*root_);
    }
    root_ = nullptr;
    rootNode_ = nullptr;
    hitRegions_.clear();
    scrollbarRegions_.clear();
}

inline bool Composer::runPosted() {
    const auto posted = postQueue_->take();
    for (const auto& fn : posted) {
        try {
            if (fn) fn();
        } catch (...) {
            reportError("posted function threw: " + describeException(std::current_exception()));
        }
    }
    return !posted.empty();
}

inline int Composer::addCoroutine(std::function<void()> resume, std::function<void()> cancel) {
    const int id = static_cast<int>(coroutines_.size());
    auto e = std::make_unique<CoroutineEntry>();
    e->resume = std::move(resume);
    e->cancel = std::move(cancel);
    coroutines_.push_back(std::move(e));
    return id;
}

inline void Composer::removeCoroutine(int id) {
    if (id < 0 || id >= static_cast<int>(coroutines_.size()) || !coroutines_[id]) return;
    CoroutineEntry& e = *coroutines_[id];
    if (e.cancelled) return;
    e.cancelled = true;
    if (e.cancel) e.cancel();
    delayQueue_.erase(std::remove(delayQueue_.begin(), delayQueue_.end(), id),
                      delayQueue_.end());
    frameQueue_.erase(std::remove(frameQueue_.begin(), frameQueue_.end(), id),
                      frameQueue_.end());
    coroutines_[id].reset();
}

inline void Composer::scheduleCoroutineDelay(int id, long long ms) {
    if (id < 0 || id >= static_cast<int>(coroutines_.size()) || !coroutines_[id]) return;
    CoroutineEntry& e = *coroutines_[id];
    if (e.cancelled) return;
    e.deadlineMs = nowMs_ + ms;
    delayQueue_.push_back(id);
}

inline void Composer::scheduleCoroutineFrame(int id) {
    if (id < 0 || id >= static_cast<int>(coroutines_.size()) || !coroutines_[id]) return;
    if (coroutines_[id]->cancelled) return;
    frameQueue_.push_back(id);
}

inline void Composer::resumeCoroutine(int id) {
    if (id < 0 || id >= static_cast<int>(coroutines_.size()) || !coroutines_[id]) return;
    CoroutineEntry& e = *coroutines_[id];
    if (e.cancelled) return;
    delayQueue_.erase(std::remove(delayQueue_.begin(), delayQueue_.end(), id),
                      delayQueue_.end());
    frameQueue_.erase(std::remove(frameQueue_.begin(), frameQueue_.end(), id),
                      frameQueue_.end());
    if (e.resume) e.resume();
}

inline void Composer::runCoroutines(long long nowMs) {
    nowMs_ = nowMs;
    if (tipNode_ && !tipShown_ && !tipBlocked_) {
        if (tipSinceMs_ < 0) tipSinceMs_ = nowMs;
        else if (nowMs - tipSinceMs_ >= kTooltipDelayMs) showTooltip();
    }
    // Frame waiters resume first (one per frame).
    std::vector<int> frames;
    frames.swap(frameQueue_);
    for (int id : frames) resumeCoroutine(id);
    // Due delays — repeat so a resumed coroutine that schedules another due
    // coroutine runs in the same tick, but bound the work per call.
    int budget = 4096;
    bool progressed = true;
    while (progressed && budget > 0) {
        progressed = false;
        for (size_t i = 0; i < delayQueue_.size() && budget > 0;) {
            const int id = delayQueue_[i];
            CoroutineEntry* e = (id >= 0 && id < static_cast<int>(coroutines_.size()))
                                 ? coroutines_[static_cast<size_t>(id)].get()
                                 : nullptr;
            if (e && !e->cancelled && e->deadlineMs <= nowMs_) {
                delayQueue_.erase(delayQueue_.begin() + static_cast<ptrdiff_t>(i));
                resumeCoroutine(id);
                progressed = true;
                --budget;
            } else {
                ++i;
            }
        }
    }
}

inline long long Composer::nextCoroutineDeadlineMs() const {
    if (!frameQueue_.empty()) return nowMs_;
    long long next = -1;
    if (tipNode_ && !tipShown_ && !tipBlocked_) {
        if (tipSinceMs_ < 0) return nowMs_;   // to learn the time the wait starts
        next = tipSinceMs_ + kTooltipDelayMs;
    }
    for (int id : delayQueue_) {
        const auto& e = coroutines_[static_cast<size_t>(id)];
        if (!e || e->cancelled) continue;
        if (next < 0 || e->deadlineMs < next) next = e->deadlineMs;
    }
    return next;
}

inline void Composer::cancelAllCoroutines() {
    for (size_t i = 0; i < coroutines_.size(); ++i) removeCoroutine(static_cast<int>(i));
}

inline void Composer::reportError(const std::string& msg) {
    if (errorHandler_) {
        try {
            errorHandler_(msg);
            return;
        } catch (...) {
            // A throwing user handler must not take down the UI loop either;
            // fall through to the stderr fallback.
        }
    }
    std::fprintf(stderr, "Miune error: %s\n", msg.c_str());
}

inline void Composer::clearInteraction(Node* n) {
    if (pressedNode_ == n) pressedNode_ = nullptr;
    if (hoverNode_ == n) hoverNode_ = nullptr;
    std::erase(overNodes_, n);
    if (focusedNode_ == n) focusedNode_ = nullptr;
    if (focusAfterLayout_ == n) focusAfterLayout_ = nullptr;
    if (menuOwner_ == n) {
        menuOwner_ = nullptr; // it may be half destroyed: closePopup must not call it
        closePopup();
    }
    if (itemAfterLayout_.list == n) itemAfterLayout_ = {};
    if (popupNode_ == n) closePopup();
    for (OpenModal& modal : modals_) {
        if (modal.node == n) modal.node = nullptr;
        if (modal.focusBefore == n) modal.focusBefore = nullptr;
    }
    if (tipNode_ == n) {
        hideTooltip();
        tipNode_ = nullptr;
    }
    if (pointerHover_ == n) pointerHover_ = nullptr;
    if (clickNode_ == n) clickNode_ = nullptr;
    if (heldCursorNode_ == n) heldCursorNode_ = nullptr;
    if (pointerNode_ == n) {
        pointerNode_ = nullptr;
        pointerButtons_ = 0;
    }
    if (scrollbarNode_ == n) {
        scrollbarNode_->scrollbarDragEnd();
        scrollbarNode_ = nullptr;
    }
}

inline void Composer::damageNode(const Node& n) {
    markDamage(n);
    if (popupNode_ == &n) markDamage(popupRect_);
    repaintPending_ = true;
}

inline void Composer::openPopup(Node& n) {
    closePopup();
    popupNode_ = &n;
    placePopup();
    repaintPending_ = true;
}

// Also called while the popup's node is being destroyed: must not touch it.
inline void Composer::closePopup() {
    if (!popupNode_) return;
    popupNode_ = nullptr;
    markDamage(popupRect_);
    popupRect_ = {};
    repaintPending_ = true;
    if (Node* owner = std::exchange(menuOwner_, nullptr)) {
        owner->onMenuClosed();
        markDamage(*owner);
    }
    if (menu_) {
        closedMenu_ = std::move(menu_);
        clearInteraction(closedMenu_.get());
    }
}

// ---- menus -------------------------------------------------------------------

inline void Composer::openMenu(Node& owner, std::vector<MenuItem> items, Theme theme,
                               std::optional<Point> at, MenuOpenedBy by) {
    closePopup();
    hideTooltip();
    if (items.empty()) {
        return;
    }
    menu_ = std::make_unique<MenuNode>(std::move(items), std::move(theme), owner, at);
    menu_->measureItems(*this);
    if (by == MenuOpenedBy::Keyboard) {
        menu_->highlightFirst();
    }
    menuOwner_ = &owner;
    markDamage(owner);
    popupNode_ = menu_.get();
    placePopup();
    repaintPending_ = true;
}

inline const Composer::ContextMenuRegion* Composer::contextMenuAt(int x, int y) const {
    for (auto it = contextMenuRegions_.rbegin(); it != contextMenuRegions_.rend(); ++it) {
        if (it->rect.contains(x, y)) {
            return &*it;
        }
    }
    return nullptr;
}

inline void Composer::openContextMenu(const ContextMenuRegion& region, int x, int y) {
    const Modifier::ContextMenuSpec& menu = *region.node->mod.contextMenu_;
    openMenu(*region.node, menu.items, menu.theme,
             Point{static_cast<float>(x), static_cast<float>(y)}, MenuOpenedBy::Pointer);
}

inline bool Composer::openFocusedContextMenu() {
    if (!root_ || !focusedNode_) {
        return false;
    }
    std::vector<Node*> all, stack, path;
    collectKeyNodes(inputRoot(), focusedNode_, all, stack, path);
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
        if ((*it)->mod.contextMenu_) {
            const Modifier::ContextMenuSpec& menu = *(*it)->mod.contextMenu_;
            openMenu(*focusedNode_, menu.items, menu.theme, std::nullopt, MenuOpenedBy::Keyboard);
            return true;
        }
    }
    return false;
}

// menu_node.hpp deferred definitions
inline void MenuNode::measureItems(Composer& comp) {
    m_textHeight = comp.measureText("Ag", font()).h;
    int labels = 0;
    int shortcuts = 0;
    for (const MenuItem& item : m_items) {
        labels = std::max(labels, comp.measureText(item.label, font()).w);
        const std::string keys = item.options.shortcut.text();
        if (!keys.empty()) {
            shortcuts = std::max(shortcuts, comp.measureText(keys, font()).w + kShortcutGap);
        }
        if (item.checked) {
            m_labelX = kTextX + kCheckWidth;
        }
    }
    m_width = std::max(120, 2 * kPad + m_labelX + labels + shortcuts + kTextX);
}

inline void MenuNode::pick(int index, Composer& comp) {
    if (index < 0) {
        return;
    }
    const std::function<void()> action = itemOf(index).action;
    comp.closePopup();
    if (!action) {
        return;
    }
    try {
        action();
    } catch (...) {
        comp.reportError("menu action threw: " + describeException(std::current_exception()));
    }
}

inline void MenuNode::onClick(Composer& comp, int x, int y) {
    const int index = itemAt(x, y);
    if (index == m_pressed) {
        pick(index, comp);
    }
}

inline bool MenuNode::handleKeyDown(const KeyEvent& e, Composer& comp) {
    switch (e.key) {
        case Key::Enter:
        case Key::Space:
            if (!e.repeat) {
                pick(m_current, comp);
            }
            return true;
        case Key::Down: m_current = nextItem(m_current, 1); break;
        case Key::Up: m_current = nextItem(m_current, -1); break;
        case Key::Left: m_owner.onMenuSideKey(comp, -1); return true;
        case Key::Right: m_owner.onMenuSideKey(comp, 1); return true;
        case Key::Home: m_current = nextItem(-1, 1); break;
        case Key::End: m_current = nextItem(-1, -1); break;
        default: return !e.alt();   // Alt+F4 stays the window's
    }
    reveal(m_current);
    return true;
}

// ---- modal nodes -------------------------------------------------------------

inline void Composer::updateModals() {
    std::vector<Node*> open;
    const auto collect = [&open](const auto& self, Group& group) -> void {
        for (SlotEntry& entry : group.children) {
            if (Node* node = entryNode(entry)) {
                if (node->isModal() && node->contentGroup) {
                    open.push_back(node);
                }
                if (node->contentGroup) {
                    self(self, *node->contentGroup);
                }
            } else if (entry.group) {
                self(self, *entry.group);
            }
        }
    };
    collect(collect, *root_);
    // Closed ones, the last opened first: the focus goes back to where it was
    // before the first of them.
    Node* focusBack = nullptr;
    for (std::size_t index = modals_.size(); index-- > 0;) {
        const OpenModal modal = modals_[index];
        if (std::ranges::find(open, modal.node) != open.end()) {
            continue;
        }
        if (modal.focusBefore) {
            focusBack = modal.focusBefore;
        }
        modals_.erase(modals_.begin() + static_cast<std::ptrdiff_t>(index));
    }
    if (focusBack && !focusedNode_ && !focusAfterLayout_) {
        focusAfterLayout_ = focusBack;
    }
    for (Node* node : open) {
        if (std::ranges::find(modals_, node, &OpenModal::node) != modals_.end()) {
            continue;
        }
        modals_.push_back({node, focusedNode_ ? focusedNode_ : focusBack});
        hideTooltip();
        tipNode_ = nullptr;
        clearFocus();   // closes a popup too
        focusAfterLayout_ = node;
    }
}

// ---- tooltips ----------------------------------------------------------------

inline void Composer::updateTooltip(int x, int y) {
    Node* n = nullptr;
    if (!popupNode_) {
        for (auto it = tooltipRegions_.rbegin(); it != tooltipRegions_.rend() && !n; ++it)
            if (it->second.contains(x, y)) n = it->first;
    }
    if (n == tipNode_) return;
    hideTooltip();
    tipNode_ = n;
    tipBlocked_ = false;
}

inline void Composer::hideTooltip() {
    if (tipShown_) {
        markDamage(tipRect_);
        repaintPending_ = true;
    }
    tipShown_ = false;
    tipSinceMs_ = -1;
    tipLines_.clear();
}

inline void Composer::showTooltip() {
    if (!tipNode_ || !tipNode_->mod.tooltip_) return;
    const Modifier::TooltipSpec& tip = *tipNode_->mod.tooltip_;
    const Font& font = tip.theme.captionFont;
    constexpr int kPadX = 8, kPadY = 5;
    const int maxW = kTooltipMaxWidth - 2 * kPadX;
    tipLines_ = detail::breakLines(tip.text, maxW, std::nullopt, [&](std::string_view line) {
        return measureText(line, font).w;
    });
    int w = 0;
    const int lineH = measureText("Ag", font).h;
    for (const std::string& l : tipLines_) w = std::max(w, measureText(l, font).w);
    w = std::min(w, maxW) + 2 * kPadX;
    const int h = lineH * static_cast<int>(tipLines_.size()) + 2 * kPadY;
    tipX_ = lastMouseX_;
    tipY_ = lastMouseY_;
    // Below the pointer, or above it where there is no room; inside the window.
    int x = std::clamp(tipX_, 0, std::max(0, viewportW_ - w));
    int y = tipY_ + 20;
    if (y + h > viewportH_ && tipY_ - 8 - h >= 0) y = tipY_ - 8 - h;
    y = std::clamp(y, 0, std::max(0, viewportH_ - h));
    tipRect_ = {x, y, w, h};
    tipShown_ = true;
    markDamage(tipRect_);
    repaintPending_ = true;
}

inline void Composer::drawTooltip(Canvas& cv) {
    if (!tipShown_ || !tipNode_ || !tipNode_->mod.tooltip_) return;
    const Theme& theme = tipNode_->mod.tooltip_->theme;
    const Font& font = theme.captionFont;
    cv.fillRoundedRect(tipRect_, 4.f, theme.text.withAlpha(235));
    const int lineH = cv.measureText("Ag", font).h;
    int y = tipRect_.y + 5;
    cv.pushClip(tipRect_);
    for (const std::string& l : tipLines_) {
        cv.drawText(l, font, theme.surface, tipRect_.x + 8, y);
        y += lineH;
    }
    cv.popClip();
}

inline void Composer::placePopup() {
    if (!popupNode_) return;
    markDamage(popupRect_);
    popupRect_ = popupNode_->popupBounds({viewportW_, viewportH_});
    if (popupRect_.w <= 0 || popupRect_.h <= 0) closePopup();
    else markDamage(popupRect_);
}

inline void Composer::focusNode(Node* n, int x, int y) {
    if (popupNode_ != n) closePopup();
    itemAfterLayout_ = {};
    n->focusVisible = keyWasLast_;
    if (focusedNode_ == n) {
        n->onFocus(*this, x, y);   // re-click: re-place the caret
        damageNode(*n);
        return;
    }
    if (focusedNode_) {
        damageNode(*focusedNode_);
        focusedNode_->focused = false;
        focusedNode_->focusVisible = false;
        focusedNode_->onBlur(*this);
    }
    focusedNode_ = n;
    n->focused = true;
    std::vector<Node*> path;
    if (root_) findPath(*root_, *n, path);
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        ListNode* list = path[i]->asList();
        if (!list) continue;
        const int item = list->itemOf(*path[i + 1]);
        if (item >= 0) list->focusedItem = item;
    }
    n->onFocus(*this, x, y);
    damageNode(*n);
}

inline void Composer::clearFocus() {
    closePopup();
    itemAfterLayout_ = {};
    if (!focusedNode_) return;
    focusedNode_->focused = false;
    focusedNode_->focusVisible = false;
    focusedNode_->onBlur(*this);
    damageNode(*focusedNode_);
    focusedNode_ = nullptr;
}

inline void Composer::handleText(std::string_view text) {
    if (menu_) return;
    if (focusedNode_ && focusedNode_->handleTextInput(text)) {
        markDamage(*focusedNode_);
        repaintPending_ = true;
    }
}

inline bool Composer::handleKeyDown(const KeyEvent& e) {
    const Key key = e.key;
    keyWasLast_ = true;
    if (tipNode_) {
        hideTooltip();
        tipBlocked_ = true;
    }
    if (key == Key::Escape && popupNode_) {
        closePopup();
        return true;
    }
    if (menu_) {
        markDamage(popupRect_);
        repaintPending_ = true;
        return menu_->handleKeyDown(e, *this);
    }
    // Editing keys go to the focused widget first (e.g. Enter inserts a
    // newline in a TextArea). Tab and Escape are the Composer's own.
    if (focusedNode_ && key != Key::Tab && key != Key::Escape &&
        focusedNode_->handleKeyDown(e, *this)) {
        focusedNode_->focusVisible = true;
        damageNode(*focusedNode_);
        return true;
    }
    // Enter / Space activate a focused clickable (button, switch) — the
    // keyboard-activation half of Tab traversal.
    if ((key == Key::Enter || key == Key::Space) && focusedNode_ &&
        focusedNode_->isEnabled() && focusedNode_->mod.clickable_ &&
        focusedNode_->mod.clickable_->onClick) {
        if (e.repeat) return true;   // held: one click, as with the mouse
        focusedNode_->focusVisible = true;
        try {
            focusedNode_->mod.clickable_->onClick();
        } catch (...) {
            reportError("click handler threw: " +
                        describeException(std::current_exception()));
        }
        if (focusedNode_) damageNode(*focusedNode_);
        repaintPending_ = true;
        return true;
    }
    // A key that types into a focused text field is its, not a shortcut's.
    // AltGr (Ctrl+Alt) types too.
    const Mods ctrlAlt = e.mods & (Mods::Ctrl | Mods::Alt);
    if (focusedNode_ && focusedNode_->takesText() && e.ch >= 0x20 && e.ch != 0x7F &&
        (ctrlAlt.empty() || ctrlAlt == (Mods::Ctrl | Mods::Alt))) {
        return false;
    }
    if (runKeyHandlers(e)) return true;
    if ((key == Key::ContextMenu || (key == Key::F10 && e.mods == Mods::Shift)) &&
        openFocusedContextMenu()) {
        return true;
    }
    if (moveInList(e)) return true;
    if (key == Key::Tab) {
        focusNext(e.shift());
        return true;
    }
    if (key == Key::Escape && focusedNode_) {
        clearFocus();   // first Escape drops focus; the host may close on the
        return true;    // second one (when nothing is focused)
    }
    return false;
}

inline void Composer::collectKeyNodes(Group& g, Node* target, std::vector<Node*>& all,
                                      std::vector<Node*>& stack,
                                      std::vector<Node*>& path) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            Node* n = e.node.get();
            if (!n->mod.onKey_.empty()) all.push_back(n);
            stack.push_back(n);
            if (n == target) path = stack;
            if (n->contentGroup) collectKeyNodes(*n->contentGroup, target, all, stack, path);
            stack.pop_back();
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            collectKeyNodes(*e.group, target, all, stack, path);
        }
    }
}

inline bool Composer::runKeyHandlers(const KeyEvent& e) {
    if (!root_) return false;
    std::vector<Node*> all, stack, path;
    collectKeyNodes(inputRoot(), focusedNode_, all, stack, path);
    // The focused element and its ancestors first (innermost first), then
    // every other element, last in the tree first (later, nearer the top).
    std::vector<Node*> order;
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
        if (!(*it)->mod.onKey_.empty() || (*it)->mod.contextMenu_) order.push_back(*it);
    }
    const std::size_t aroundFocus = order.size();
    for (auto it = all.rbegin(); it != all.rend(); ++it) {
        if (std::find(path.begin(), path.end(), *it) == path.end()) order.push_back(*it);
    }
    for (std::size_t index = 0; index < order.size(); ++index) {
        Node* n = order[index];
        // State writes in a handler wait for update(), so the tree and
        // these handlers stay as they are while the loop runs.
        for (const auto& h : n->mod.onKey_) {
            bool used = false;
            try {
                used = h(e);
            } catch (...) {
                reportError("key handler threw: " +
                            describeException(std::current_exception()));
                used = true;
            }
            if (used) {
                repaintPending_ = true;
                return true;
            }
        }
        if (index < aroundFocus && n->mod.contextMenu_) {
            bool used = false;
            try {
                used = detail::runMenuShortcut(n->mod.contextMenu_->items, e);
            } catch (...) {
                reportError("menu action threw: " + describeException(std::current_exception()));
                used = true;
            }
            if (used) {
                repaintPending_ = true;
                return true;
            }
        }
    }
    return false;
}

inline void Composer::collectFocusable(Node& n, std::vector<Node*>& out) {
    if (n.isEnabled() && (n.isFocusable() || n.mod.clickable_)) out.push_back(&n);
    if (ListNode* list = n.asList()) {   // one item: the arrow keys reach the others
        const std::size_t before = out.size();
        const int current = list->focusedItem;
        const int from = list->itemNode(current) ? current : list->firstVisibleItem();
        for (int item = from; out.size() == before; ++item) {
            Node* node = list->itemNode(item);
            if (!node) break;
            collectFocusable(*node, out);
        }
    } else if (n.contentGroup) {
        collectFocusableGroup(*n.contentGroup, out);
    }
}

inline void Composer::focusByKey(Node& n) {
    // A text widget gets the caret at the end (clamped by a far-away point).
    focusNode(&n, 1 << 30, 1 << 30);
    scrollToShow(n);
}

inline bool Composer::findPath(Group& g, const Node& target, std::vector<Node*>& path) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            path.push_back(e.node.get());
            if (e.node.get() == &target) return true;
            if (e.node->contentGroup && findPath(*e.node->contentGroup, target, path)) return true;
            path.pop_back();
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            if (findPath(*e.group, target, path)) return true;
        }
    }
    return false;
}

inline void Composer::scrollToShow(const Node& n) {
    std::vector<Node*> path;
    if (!root_ || !findPath(*root_, n, path)) return;
    path.pop_back();
    Rect at = n.bounds;
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
        const Rect moved = (*it)->scrollToShow(at);
        if (moved == at) continue;
        at = moved;
        damageNode(**it);
        layoutDone_ = false;
    }
}

inline void Composer::focusItem(ItemTarget target) {
    ListNode& list = *target.list;
    for (; target.item >= 0 && target.item < list.itemCount(); target.item += target.step) {
        Node* node = list.itemNode(target.item);
        if (!node) {
            list.scrollToItem(target.item);
            itemAfterLayout_ = target;
            layoutDone_ = false;
            damageNode(list);
            return;
        }
        std::vector<Node*> order;
        collectFocusable(*node, order);
        if (order.empty()) continue;
        focusNode(order.front(), 1 << 30, 1 << 30);
        scrollToShow(*node);
        return;
    }
}

// The arrows, Home, End and the page keys, with the focus in a list.
inline bool Composer::moveInList(const KeyEvent& e) {
    std::vector<Node*> path;
    if (!focusedNode_ || !root_ || !e.mods.empty()) return false;
    if (!findPath(*root_, *focusedNode_, path)) return false;
    ListNode* list = nullptr;
    for (std::size_t i = path.size() - 1; i > 0 && !list; --i) list = path[i - 1]->asList();
    if (!list) return false;
    const int last = list->itemCount() - 1;
    const int from = itemAfterLayout_.list == list ? itemAfterLayout_.item : list->focusedItem;
    int to = from;
    switch (e.key) {
        case Key::Up:       to = from - 1; break;
        case Key::Down:     to = from + 1; break;
        case Key::PageUp:   to = from - list->itemsPerPage(); break;
        case Key::PageDown: to = from + list->itemsPerPage(); break;
        case Key::Home:     to = 0; break;
        case Key::End:      to = last; break;
        default:            return false;
    }
    to = std::clamp(to, 0, std::max(0, last));
    const bool back = e.key == Key::Up || e.key == Key::PageUp || e.key == Key::End;
    if (to != from) focusItem({list, to, back ? -1 : 1});
    focusedNode_->focusVisible = true;
    damageNode(*focusedNode_);
    return true;
}

inline void Composer::collectFocusableGroup(Group& g, std::vector<Node*>& out) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            collectFocusable(*e.node, out);
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            collectFocusableGroup(*e.group, out);
        }
    }
}

inline void Composer::focusNext(bool reverse) {
    std::vector<Node*> order;
    if (root_) collectFocusableGroup(inputRoot(), order);
    // While a node keeps the focus (the last such in the tree), Tab stays inside it.
    Node* keeper = nullptr;
    const auto findKeeper = [&keeper](const auto& self, Group& g) -> void {
        for (auto& e : g.children) {
            if (e.kind == SlotEntry::Kind::Node && e.node) {
                if (e.node->keepsFocus()) keeper = e.node.get();
                if (e.node->contentGroup) self(self, *e.node->contentGroup);
            } else if (e.kind == SlotEntry::Kind::Group && e.group) {
                self(self, *e.group);
            }
        }
    };
    if (root_) findKeeper(findKeeper, inputRoot());
    if (keeper) {
        order.clear();
        collectFocusable(*keeper, order);
    }
    if (order.empty()) return;
    int idx = -1;
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] == focusedNode_) {
            idx = static_cast<int>(i);
            break;
        }
    }
    const size_t n = order.size();
    const size_t next =
        reverse ? (idx < 0 ? n - 1 : (static_cast<size_t>(idx) + n - 1) % n)
                : (idx < 0 ? 0 : (static_cast<size_t>(idx) + 1) % n);
    keyWasLast_ = true;
    focusByKey(*order[next]);
}

inline void Composer::recomposeAll() {
    ++generation_;
    if (!compositionDone_) {
        if (!root_) {
            root_ = createGroup(nullptr, rootFn_);
            root_->section = detail::SectionId::of(rootFn_);
        }
        try {
            runGroupBody(*root_);
            compositionDone_ = true;
            recomposePending_ = false;
        } catch (...) {
            // Error boundary: a throwing root must not escape update() and
            // kill the host loop. Report it and retry on the next pass.
            reportError("root composition threw: " +
                        describeException(std::current_exception()));
            root_->dirty = true;
        }
        return;
    }
    auto work = std::move(dirtyGroups_);
    dirtyGroups_.clear();
    dirtySet_.clear();
    recomposedGroups_.clear();
    // Parents before children: a parent may remove a dirty child, which must
    // then not run again (its condition no longer holds). The order the
    // groups were marked in is no help, it comes from hash-set iteration.
    auto depth = [](const Group* g) {
        int d = 0;
        while ((g = g->parent) != nullptr) ++d;
        return d;
    };
    std::vector<std::pair<int, Group*>> ordered;
    ordered.reserve(work.size());
    for (Group* g : work) {
        if (g && g->active) ordered.emplace_back(depth(g), g);
    }
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [d, g] : ordered) {
        if (!g->active) continue;                         // removed by a parent
        if (g->lastRecomposeGen == generation_) continue;  // ran via a parent
        // BEFORE the body runs: mark what was on screen (the current bounds
        // of this group's subtree) dirty, so nodes REMOVED by this pass
        // still get their old area repainted (no ghosting).
        collectGroupDamage(*g);
        recomposedGroups_.push_back(g);
        try {
            runGroupBody(*g);
        } catch (...) {
            // Same boundary for recomposition: report, keep the last
            // committed tree, and re-mark the group dirty so the next pass
            // retries it. The stale tree stays on screen instead of the app
            // crashing.
            reportError("group " + std::to_string(g->id) +
                        " composition threw: " +
                        describeException(std::current_exception()));
            g->dirty = true;
            if (dirtySet_.insert(g->id).second) dirtyGroups_.push_back(g);
        }
    }
    recomposePending_ = false;
}

// Unions the bounds of every node under `g` into the damage region. Used
// both before a group runs (what is on screen now) and after layout (what
// changed), so removed, moved, and redrawn content is all covered.
inline void Composer::collectGroupDamage(Group& g) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            markDamage(*e.node);
            if (e.node->contentGroup) collectGroupDamage(*e.node->contentGroup);
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            collectGroupDamage(*e.group);
        }
    }
}

inline void Composer::collectRecomposeDamage() {
    for (Group* g : recomposedGroups_) {
        if (g) collectGroupDamage(*g);
    }
    recomposedGroups_.clear();
}

// Marks where the elements that this layout moved or resized were, and where they
// are now. The section of such an element often did not run: its neighbour grew.
// `clip` is the part of the window that shows the group.
inline void Composer::collectMoveDamage(Group& g, const Rect& clip) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Group && e.group) {
            collectMoveDamage(*e.group, clip);
        }
        if (e.kind != SlotEntry::Kind::Node || !e.node) {
            continue;
        }
        Node& n = *e.node;
        const Rect shown = n.isModal() ? Rect{0, 0, viewportW_, viewportH_} : clip;
        if (n.bounds != n.lastBounds) {
            markDamage(drawnArea(n, n.lastBounds).intersected(shown));
            markDamage(drawnArea(n, n.bounds).intersected(shown));
            n.lastBounds = n.bounds;
        }
        if (n.scrolledLength() != n.lastScrolledLength) {   // the scrollbar
            markDamage(n.bounds.intersected(shown));
            n.lastScrolledLength = n.scrolledLength();
        }
        if (n.contentGroup) {
            Rect inner = n.isScrollContainer() ? n.innerBounds().intersected(shown) : shown;
            if (const auto own = n.childClip()) {
                inner = own->intersected(shown);
            }
            collectMoveDamage(*n.contentGroup, inner);
        }
    }
}

inline void Composer::markGroupDirty(int groupId) {
    if (groupId < 0 || groupId >= static_cast<int>(groups_.size())) return;
    Group* g = groups_[static_cast<size_t>(groupId)].get();
    if (!g || !g->active) return;
    if (!g->dirty && dirtySet_.insert(groupId).second) {
        g->dirty = true;
        dirtyGroups_.push_back(g);
    }
}

inline void Composer::layout() {
    rootNode_ = nullptr;
    if (root_) {
        Constraints c{0, viewportW_, 0, viewportH_};
        layoutTopLevelGroup(*root_, c);
        findFirstNode(*root_, rootNode_);
        const auto own = rootNode_ ? rootNode_->windowBackground() : std::nullopt;
        const Color behind = own.value_or(Colors::background).withAlpha(255);
        if (behind != std::exchange(background_, behind)) markDamageAll();
        updateModals();
        hitRegions_.clear();
        scrollbarRegions_.clear();
        cursorRegions_.clear();
        tooltipRegions_.clear();
        overRegions_.clear();
        contextMenuRegions_.clear();
        collectHitRegionsGroup(inputRoot(), Rect{0, 0, viewportW_, viewportH_}, Cursor::Default);
        // The pressed element may show another pointer now (Grab to Grabbing).
        for (const CursorRegion& r : cursorRegions_)
            if (r.node == heldCursorNode_) heldCursor_ = r.cursor;
        placePopup();
        stats_.nodeCount = countNodesRoot(*root_);
        stats_.groupCount = static_cast<int>(groups_.size());
    }
    layoutDone_ = true;
    if (Node* within = std::exchange(focusAfterLayout_, nullptr)) {
        std::vector<Node*> order;
        collectFocusable(*within, order);
        if (!order.empty()) focusByKey(*order.front());
    }
    if (const ItemTarget target = std::exchange(itemAfterLayout_, {}); target.list) {
        if (target.list->itemNode(target.item)) focusItem(target);
    }
    if (!layoutDone_) layout();   // what was scrolled to is placed there
}

// Lays out every top-level entry (nodes and nested groups) with full
// viewport constraints, placing each at the origin (Box-like semantics).
inline void Composer::layoutTopLevelGroup(Group& g, const Constraints& c) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            Size sz = e.node->measure(c, *this);
            e.node->measuredSize = sz;
            e.node->place(0, 0);
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            layoutTopLevelGroup(*e.group, c);
        }
    }
}

inline void Composer::findFirstNode(Group& g, Node*& out) {
    if (out) return;
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            out = e.node.get();
            return;
        }
        if (e.kind == SlotEntry::Kind::Group && e.group) {
            findFirstNode(*e.group, out);
            if (out) return;
        }
    }
}

inline int Composer::countNodesRoot(Group& g) {
    int total = 0;
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            total += countNodes(*e.node);
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            total += countNodesRoot(*e.group);
        }
    }
    return total;
}

// clip: the part of the window the node can be seen in. Content scrolled out
// of its viewport must not take the clicks of what is drawn there instead.
inline void Composer::collectHitRegions(Node& n, const Rect& clip, Cursor inherited) {
    const bool interactive = n.mod.clickable_ || n.mod.pointerInput_ || n.isFocusable() ||
                             !n.isEnabled();
    Cursor own = n.mod.cursor_;
    if (own == Cursor::Default) own = n.ownCursor();
    if (!n.isEnabled()) own = inherited = Cursor::Default;
    const Cursor cursor = own != Cursor::Default ? own : inherited;
    if (interactive || own != Cursor::Default) {
        const Rect visible = n.bounds.intersected(clip);
        if (visible.w > 0 && visible.h > 0) {
            if (interactive) hitRegions_.emplace_back(&n, visible);
            cursorRegions_.push_back({&n, visible, cursor});
        }
    }
    if (n.mod.tooltip_) {
        const Rect visible = n.bounds.intersected(clip);
        if (visible.w > 0 && visible.h > 0) tooltipRegions_.emplace_back(&n, visible);
    }
    if (n.mod.contextMenu_) {
        const Rect visible = n.bounds.intersected(clip);
        if (visible.w > 0 && visible.h > 0) {
            contextMenuRegions_.push_back({&n, visible, hitRegions_.size()});
        }
    }
    if (n.mod.hoverBackground_ || n.mod.onHover_) {
        const Rect visible = n.bounds.intersected(clip);
        if (visible.w > 0 && visible.h > 0) overRegions_.emplace_back(&n, visible);
    }
    const std::size_t scrollbar = scrollbarRegions_.size();
    if (n.isScrollContainer()) {
        scrollbarRegions_.push_back({&n, n.bounds.intersected(clip), 0});
    }
    if (n.contentGroup) {
        Rect inner = n.isScrollContainer() ? n.innerBounds().intersected(clip) : clip;
        if (const auto own = n.childClip()) inner = own->intersected(inner);
        collectHitRegionsGroup(*n.contentGroup, inner, cursor);
    }
    if (n.isScrollContainer()) {
        scrollbarRegions_[scrollbar].hitRegionsBelow = std::ssize(hitRegions_);
    }
}

inline void Composer::collectHitRegionsGroup(Group& g, const Rect& clip, Cursor inherited) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            collectHitRegions(*e.node, clip, inherited);
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            collectHitRegionsGroup(*e.group, clip, inherited);
        }
    }
}

// The pointer at (x, y), and the element it belongs to (nullptr for none).
inline Cursor Composer::cursorAt(int x, int y, Node*& owner) {
    owner = nullptr;
    if (popupNode_) {
        if (!popupRect_.contains(x, y) && !popupNode_->bounds.contains(x, y))
            return Cursor::Default;
        owner = popupNode_;
        for (const CursorRegion& r : cursorRegions_)
            if (r.node == popupNode_) return r.cursor;
        return Cursor::Default;
    }
    if (scrollbarAt(x, y)) {
        return Cursor::Arrow;
    }
    for (auto it = cursorRegions_.rbegin(); it != cursorRegions_.rend(); ++it) {
        if (it->rect.contains(x, y)) {
            owner = it->node;
            return it->cursor;
        }
    }
    return Cursor::Default;
}

inline Cursor Composer::cursor() {
    if (pointerNode_ || mouseDown_) return heldCursor_;
    if (!mouseInside_) return Cursor::Default;
    Node* owner = nullptr;
    return cursorAt(lastMouseX_, lastMouseY_, owner);
}

inline void Composer::drawNode(Canvas& cv, Node& n) {
    if (n.bounds.w <= 0 || n.bounds.h <= 0) {   // no room: only what sticks out of it
        if (n.contentGroup) {
            const bool clipped = n.clipContent(cv);
            drawEntry(cv, *n.contentGroup);
            if (clipped) cv.popClip();
        }
        return;
    }
    // Modifier backdrop
    if (n.mod.background_) {
        const float r = static_cast<float>(n.mod.cornerRadius_);
        if (r > 0.f) cv.fillRoundedRect(n.bounds, r, n.mod.background_->color);
        else cv.fillRect(n.bounds, n.mod.background_->color);
    }
    if (n.pointerOver && n.mod.hoverBackground_) {
        const float r = static_cast<float>(n.mod.cornerRadius_);
        if (r > 0.f) cv.fillRoundedRect(n.bounds, r, *n.mod.hoverBackground_);
        else cv.fillRect(n.bounds, *n.mod.hoverBackground_);
    }
    // Content
    if (n.contentGroup) {
        // Scroll containers clip their content to the viewport.
        const bool clipped = n.clipContent(cv);
        drawEntry(cv, *n.contentGroup);
        if (clipped) cv.popClip();
        n.draw(cv);   // overlay UI (e.g. the scrollbar) on top of content
    } else {
        n.draw(cv);
    }
    // Modifier border
    if (n.mod.border_) {
        const float r = static_cast<float>(n.mod.cornerRadius_);
        cv.strokeRoundedRect(n.bounds, r, n.mod.border_->width, n.mod.border_->color);
    }
    if (n.focusVisible) drawFocusRing(cv, n);
}

inline void Composer::drawFocusRing(Canvas& cv, const Node& n) {
    constexpr int kWidth = 2;
    const std::optional<FocusRing> ring = n.focusRing();
    if (!ring || !n.mod.clickable_ || !n.isEnabled()) return;
    const Rect& r = ring->rect;
    cv.strokeRoundedRect(r, ring->radius, static_cast<float>(kWidth), n.mod.clickable_->focusRing);
    const Rect inside{r.x + kWidth, r.y + kWidth, r.w - 2 * kWidth, r.h - 2 * kWidth};
    if (inside.w <= 0 || inside.h <= 0) return;
    cv.strokeRoundedRect(inside,
                         std::max(0.f, ring->radius - static_cast<float>(kWidth)),
                         1.f,
                         n.mod.clickable_->focusRingGap);
}

inline void Composer::drawEntry(Canvas& cv, Group& g) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            if (!e.node->isModal()) drawNode(cv, *e.node);   // draw() puts those on top
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            drawEntry(cv, *e.group);
        }
    }
}

inline Node* Composer::hitTest(int x, int y) {
    if (popupNode_) {
        return popupRect_.contains(x, y) || popupNode_->bounds.contains(x, y) ? popupNode_
                                                                             : nullptr;
    }
    for (auto it = hitRegions_.rbegin(); it != hitRegions_.rend(); ++it) {
        if (it->second.contains(x, y)) return it->first;
    }
    return nullptr;
}

inline void Composer::refreshHoverIfNeeded() {
    // Keep the pressed node across recompositions: a drag is a hold on the
    // original node, and an animation timer may recompose while the button
    // is held down. Only clear the press once the button is released.
    if (!mouseDown_) {
        if (pressedNode_) {
            markDamage(*pressedNode_);
            pressedNode_->pressed = false;
        }
        pressedNode_ = nullptr;
        if (scrollbarNode_) {
            markDamage(*scrollbarNode_);
            scrollbarNode_->scrollbarDragEnd();
            scrollbarNode_ = nullptr;
        }
    }
    updatePointerOver(true);
    Node* prevHover = hoverNode_;
    hoverNode_ = nullptr;
    if (mouseInside_ && lastMouseX_ >= 0 && lastMouseY_ >= 0) {
        if (Node* n = hitTest(lastMouseX_, lastMouseY_)) {
            n->hovered = true;
            hoverNode_ = n;
            if (n->onHover(*this, lastMouseX_, lastMouseY_)) damageNode(*n);
        }
    }
    // Damage the hover change (old and new areas) so hover styles repaint.
    if (prevHover != hoverNode_) {
        if (prevHover) {
            prevHover->hovered = false;
            markDamage(*prevHover);
        }
        if (hoverNode_) markDamage(*hoverNode_);
    }
}

inline void Composer::updatePointerOver(bool later) {
    std::vector<Node*> now;
    if (mouseInside_ && !popupNode_)
        for (const auto& [node, rect] : overRegions_)
            if (rect.contains(lastMouseX_, lastMouseY_)) now.push_back(node);
    std::vector<std::function<void()>> calls;
    const auto tell = [&](Node& n, bool over) {
        n.pointerOver = over;
        markDamage(n);
        repaintPending_ = true;
        if (n.mod.onHover_) calls.push_back([f = n.mod.onHover_, over] { f(over); });
    };
    for (Node* n : overNodes_)
        if (std::ranges::find(now, n) == now.end()) tell(*n, false);
    for (Node* n : now)
        if (std::ranges::find(overNodes_, n) == overNodes_.end()) tell(*n, true);
    overNodes_ = std::move(now);
    for (auto& call : calls) {
        if (later) post(std::move(call));
        else call();
    }
}

// Calls the node's pointerInput handler. Returns false when it declined the
// event (or there is no handler).
inline bool Composer::sendPointer(Node& n, PointerEvent e, int x, int y, Mods mods) {
    if (!n.mod.pointerInput_ || !n.mod.pointerInput_->onEvent) return false;
    const Rect area = n.innerBounds();
    e.x = static_cast<float>(x - area.x);
    e.y = static_cast<float>(y - area.y);
    e.size = {area.w, area.h};
    e.mods = mods;
    try {
        return n.mod.pointerInput_->onEvent(e);
    } catch (...) {
        reportError("pointer handler threw: " +
                    describeException(std::current_exception()));
        return true;
    }
}

// Moves the hover of pointerInput elements to n (nullptr: to none).
inline void Composer::setPointerHover(Node* n, int x, int y, Mods mods) {
    if (pointerHover_ == n) return;
    Node* old = pointerHover_;
    pointerHover_ = n;
    if (old) sendPointer(*old, {.type = PointerEventType::Leave}, x, y, mods);
}

// Counts a press that follows a click at the same place soon enough up.
inline void Composer::countClick(Node* n, PointerButton button, int x, int y,
                                 long long timeMs) {
    const long long elapsed = timeMs - clickTimeMs_;
    const bool again = clickNode_ == n && clickButton_ == button && timeMs >= 0 &&
                       clickTimeMs_ >= 0 && elapsed >= 0 && elapsed <= doubleClickMs_ &&
                       std::abs(x - clickX_) < kDragSlop &&
                       std::abs(y - clickY_) < kDragSlop;
    clickCount_ = again ? clickCount_ + 1 : 1;
    clickNode_ = n;
    clickButton_ = button;
    clickX_ = x;
    clickY_ = y;
    clickTimeMs_ = timeMs;
}

inline void Composer::handleMouseMove(int x, int y, Mods mods) {
    lastMouseX_ = x;
    lastMouseY_ = y;
    mouseInside_ = true;
    // The element pressed last gets the moves until the button is released.
    if (pointerNode_) {
        if (x == pointerX_ && y == pointerY_) return;
        if (!pointerDragging_) {
            if (std::abs(x - pointerX_) < kDragSlop && std::abs(y - pointerY_) < kDragSlop)
                return;   // still a click
            pointerDragging_ = true;
            clickCount_ = 0;
        }
        PointerEvent e{.type = PointerEventType::Drag, .button = pointerDragButton_};
        e.dx = static_cast<float>(x - pointerX_);
        e.dy = static_cast<float>(y - pointerY_);
        pointerX_ = x;
        pointerY_ = y;
        sendPointer(*pointerNode_, e, x, y, mods);
        return;
    }
    // A scrollbar drag owns the pointer (capture is held from the press).
    if (mouseDown_ && scrollbarNode_) {
        if (scrollbarNode_->scrollbarDrag(x, y)) {
            markDamage(*scrollbarNode_);
            layoutDone_ = false;
            repaintPending_ = true;
        }
        return;
    }
    if (menu_ && menuOwner_ && !mouseDown_ && !popupRect_.contains(x, y) &&
        menuOwner_->bounds.contains(x, y)) {
        menuOwner_->onPointerBesideMenu(*this, x, y);
    }
    updatePointerOver(false);
    Node* n = hitTest(x, y);
    if (n != hoverNode_) {
        if (hoverNode_) {
            markDamage(*hoverNode_);
            hoverNode_->hovered = false;
        }
        hoverNode_ = n;
        if (hoverNode_) {
            hoverNode_->hovered = true;
            markDamage(*hoverNode_);
        }
        repaintPending_ = true;
    }
    // A press on another node keeps the pointer to itself.
    if (n && (!mouseDown_ || pressedNode_ == n) && n->onHover(*this, x, y)) damageNode(*n);
    // Drag-to-select: while the left button is held on the focused node,
    // extend its selection to the pointer (the widget clamps outside its
    // bounds). Mouse capture is held from the press, so moves keep arriving.
    if (mouseDown_ && focusedNode_ && pressedNode_ == focusedNode_) {
        focusedNode_->onDrag(*this, x, y);
        damageNode(*focusedNode_);
    }
    if (!mouseDown_) {   // a press elsewhere keeps the pointer to itself
        updateTooltip(x, y);
        setPointerHover(n && n->mod.pointerInput_ ? n : nullptr, x, y, mods);
        if (pointerHover_)
            sendPointer(*pointerHover_, {.type = PointerEventType::Move}, x, y, mods);
    }
}

inline void Composer::handleMouseLeave() {
    mouseInside_ = false;
    updatePointerOver(false);
    hideTooltip();
    tipNode_ = nullptr;
    if (hoverNode_) {
        hoverNode_->hovered = false;
        markDamage(*hoverNode_);
        hoverNode_ = nullptr;
        repaintPending_ = true;
    }
    if (!pointerNode_) setPointerHover(nullptr, lastMouseX_, lastMouseY_, Mods::None);
}

inline void Composer::handleMouseDown(int x, int y, PointerButton button, Mods mods,
                                      long long timeMs) {
    const bool left = button == PointerButton::Left;
    const PointerEvent press{.type = PointerEventType::Press, .button = button};
    keyWasLast_ = false;
    hideTooltip();
    tipBlocked_ = true;   // none until the pointer goes to another element
    if (!pointerNode_ && !mouseDown_) heldCursor_ = cursorAt(x, y, heldCursorNode_);
    if (left) mouseDown_ = true;
    if (pointerNode_) {   // one more button on the element that has the pointer
        pointerButtons_ |= static_cast<int>(button);
        pointerDragging_ = true;
        clickCount_ = 0;
        sendPointer(*pointerNode_, press, x, y, mods);
        return;
    }
    if (!left && (pressedNode_ || scrollbarNode_)) return;   // busy with the left one
    if (popupNode_) {
        if (!popupRect_.contains(x, y)) {
            if (left && menu_ && menuOwner_ && menuOwner_->bounds.contains(x, y) &&
                menuOwner_->onPressBesideMenu(*this, x, y)) {
                return;
            }
            closePopup();
            if (const auto* region = button == PointerButton::Right ? contextMenuAt(x, y) : nullptr)
                openContextMenu(*region, x, y);
        } else if (left) {
            pressedNode_ = popupNode_;
            pressedNode_->pressed = true;
            if (menu_) menu_->onFocus(*this, x, y);   // the focus stays where it is
            else focusNode(pressedNode_, x, y);
        }
        return;
    }
    // Scrollbars are drawn INSIDE the container and overlap its content, so
    // a press on one must grab the scrollbar before any content node.
    if (left) {
        if (Node* bar = scrollbarAt(x, y)) {
            scrollbarNode_ = bar;
            if (focusedNode_) clearFocus();
            markDamage(*bar);
            repaintPending_ = true;
            return;
        }
    }
    const ContextMenuRegion* contextMenu =
        button == PointerButton::Right ? contextMenuAt(x, y) : nullptr;
    // The topmost widget, unless a pointerInput above it takes the press.
    Node* n = nullptr;
    const auto end = hitRegions_.rend() -
                     static_cast<std::ptrdiff_t>(contextMenu ? contextMenu->inside : 0);
    for (auto it = hitRegions_.rbegin(); it != end && !(n && !contextMenu); ++it) {
        if (!it->second.contains(x, y)) continue;
        Node* hit = it->first;
        if (!hit->isEnabled()) break;   // it keeps the press from what lies under it
        if (sendPointer(*hit, press, x, y, mods)) {
            if (focusedNode_) clearFocus();
            pointerNode_ = hit;
            setPointerHover(hit, x, y, mods);
            pointerButtons_ = static_cast<int>(button);
            pointerDragButton_ = button;
            pointerX_ = x;
            pointerY_ = y;
            pointerDragging_ = false;
            countClick(hit, button, x, y, timeMs);
            return;
        }
        if (hit->isFocusable() || hit->mod.clickable_) n = hit;
    }
    if (contextMenu) {
        openContextMenu(*contextMenu, x, y);
        return;
    }
    if (!left) return;   // widgets only use the left button
    if (n) {
        // A click on a focusable/clickable widget moves focus (text widgets
        // also place their caret).
        if (n->takesFocusOnClick()) {
            focusNode(n, x, y);
        }
        pressedNode_ = n;
        n->pressed = true;
        markDamage(*n);
        return;
    }
    if (focusedNode_) clearFocus();   // clicking anywhere else drops focus
}

inline void Composer::handleMouseUp(int x, int y, PointerButton button, Mods mods) {
    const bool left = button == PointerButton::Left;
    if (left) mouseDown_ = false;
    if (pointerNode_) {
        const int bit = static_cast<int>(button);
        if (!(pointerButtons_ & bit)) return;
        Node* n = pointerNode_;
        pointerButtons_ &= ~bit;
        if (pointerButtons_ == 0) {
            pointerNode_ = nullptr;
        } else if (pointerDragButton_ == button) {
            // Others are still held: the drag goes on with one of them.
            for (PointerButton b : {PointerButton::Left, PointerButton::Right,
                                    PointerButton::Middle}) {
                if (pointerButtons_ & static_cast<int>(b)) {
                    pointerDragButton_ = b;
                    break;
                }
            }
        }
        sendPointer(*n, {.type = PointerEventType::Release, .button = button}, x, y,
                    mods);
        if (!pointerDragging_) {
            sendPointer(*n, {.type = PointerEventType::Click, .button = button,
                             .clicks = clickCount_}, x, y, mods);
        }
        // Released past the edges: no further move may come to tell it.
        if (!pointerNode_ && hitTest(x, y) != n) setPointerHover(nullptr, x, y, mods);
        return;
    }
    if (!left) return;
    if (scrollbarNode_) {
        scrollbarNode_->scrollbarDragEnd();
        markDamage(*scrollbarNode_);
        scrollbarNode_ = nullptr;
        repaintPending_ = true;
    }
    if (pressedNode_) {
        Node* n = pressedNode_;
        pressedNode_ = nullptr;
        n->pressed = false;
        damageNode(*n);
        if (!n->isEnabled()) return;   // disabled while the button was held
        if (n->bounds.contains(x, y) || (popupNode_ == n && popupRect_.contains(x, y))) {
            n->onClick(*this, x, y);
            damageNode(*n);
        }
        if (n->mod.clickable_ && n->mod.clickable_->onClick &&
            n->bounds.contains(x, y)) {
            try {
                n->mod.clickable_->onClick();
            } catch (...) {
                reportError("click handler threw: " +
                            describeException(std::current_exception()));
            }
        }
        repaintPending_ = true;
    }
}

inline void Composer::handleMouseCancel() {
    mouseDown_ = false;
    if (pointerNode_) {
        Node* n = pointerNode_;
        pointerNode_ = nullptr;
        pointerButtons_ = 0;
        clickCount_ = 0;
        sendPointer(*n, {.type = PointerEventType::Cancel}, pointerX_, pointerY_, Mods::None);
        setPointerHover(nullptr, pointerX_, pointerY_, Mods::None);
    }
    if (scrollbarNode_) {
        scrollbarNode_->scrollbarDragEnd();
        markDamage(*scrollbarNode_);
        scrollbarNode_ = nullptr;
        repaintPending_ = true;
    }
    if (pressedNode_) {
        pressedNode_->pressed = false;
        markDamage(*pressedNode_);
        pressedNode_ = nullptr;
        repaintPending_ = true;
    }
}

// Everything under (x, y) that uses the wheel, in draw order.
inline void Composer::collectWheelTargets(Group& g, int x, int y,
                                          std::vector<Node*>& out) {
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            Node& n = *e.node;
            const bool scrolls = n.isScrollContainer();
            if ((scrolls || n.mod.pointerInput_) && n.bounds.contains(x, y))
                out.push_back(&n);
            // Nothing scrolled out of its viewport can be under the pointer.
            if (n.contentGroup && (!scrolls || n.innerBounds().contains(x, y)))
                collectWheelTargets(*n.contentGroup, x, y, out);
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            collectWheelTargets(*e.group, x, y, out);
        }
    }
}

// The deepest scroll container whose scrollbar is under (x, y), if nothing that
// takes the pointer lies over it. Note that scrollbarHit records the grab
// offset, so the state of the container it returns is that of this probe.
inline Node* Composer::scrollbarAt(int x, int y) {
    for (const ScrollbarRegion& region : std::views::reverse(scrollbarRegions_)) {
        if (!region.visible.contains(x, y) || !region.node->scrollbarHit(x, y)) {
            continue;
        }
        const auto over = std::views::drop(hitRegions_, region.hitRegionsBelow);
        const bool covered = std::ranges::any_of(
            over, [&](const auto& hit) { return hit.second.contains(x, y); });
        return covered ? nullptr : region.node;
    }
    return nullptr;
}

inline void Composer::handleMouseWheel(int x, int y, float notches,
                                       bool horizontal, Mods mods) {
    if (!root_ || notches == 0.f) return;
    if (tipNode_) {   // the content moves under the pointer
        hideTooltip();
        tipNode_ = nullptr;
    }
    const PointerEvent wheel{.type = PointerEventType::Wheel, .wheel = notches,
                             .horizontal = horizontal};
    if (pointerNode_) {   // e.g. zooming while panning, also past the edges
        sendPointer(*pointerNode_, wheel, x, y, mods);
        return;
    }
    std::vector<Node*> targets;
    if (!popupNode_) collectWheelTargets(inputRoot(), x, y, targets);
    else if (!horizontal && popupRect_.contains(x, y)) targets.push_back(popupNode_);
    if (horizontal != wheelHorizontal_ || notches * wheelRemainder_ < 0.f) {
        wheelRemainder_ = 0.f;   // new axis or direction: nothing to carry over
    }
    wheelHorizontal_ = horizontal;
    wheelRemainder_ += notches * kWheelDipsPerNotch;
    const int dips = static_cast<int>(wheelRemainder_);
    wheelRemainder_ -= static_cast<float>(dips);
    // The topmost one that scrolls, and when that is at its end, the ones around it. Not
    // those that it only lies over.
    std::vector<Node*> around;
    for (Node* target : std::views::reverse(targets)) {
        if (!around.empty() && !std::ranges::contains(around, target)) continue;
        if (!popupNode_ && sendPointer(*target, wheel, x, y, mods)) {
            wheelRemainder_ = 0.f;
            return;
        }
        if (dips == 0 || !(popupNode_ || target->isScrollContainer())) continue;
        if (horizontal ? target->onHScroll(dips) : target->onScroll(dips)) {
            damageNode(*target);      // the whole viewport changed
            layoutDone_ = false;      // re-place children at the new offsets
            repaintPending_ = true;
            return;
        }
        if (around.empty() && !popupNode_) findPath(*root_, *target, around);
    }
}

inline int Composer::countNodes(Node& n) {
    int total = 1;
    if (n.contentGroup) total += countNodesGroup(*n.contentGroup);
    return total;
}

inline int Composer::countNodesGroup(Group& g) {
    int total = 0;
    for (auto& e : g.children) {
        if (e.kind == SlotEntry::Kind::Node && e.node) {
            total += countNodes(*e.node);
        } else if (e.kind == SlotEntry::Kind::Group && e.group) {
            total += countNodesGroup(*e.group);
        }
    }
    return total;
}

} // namespace v1
} // namespace miune