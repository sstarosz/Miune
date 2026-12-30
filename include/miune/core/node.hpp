// Miune — scene nodes: the widget instances that form the UI tree.
#pragma once

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/modifier.hpp"

namespace miune { inline namespace v1 {

class Composer;
struct Group;
class Node;
struct ListNode;

enum class NodeKind : uint8_t {
    Box, Column, Row, Text, Button, Spacer, Switch, Theme, TextField, TextArea,
    ScrollColumn, LazyColumn, Slider, ScrollRow, DrawArea, Dropdown,
    SegmentedButtons, RadioGroup, Image, TabRow, Table, Grid, Checkbox, SidePanel, MenuButton,
    Menu, MenuBar, Dialog, Split, Divider
};

// Where the Composer draws the focus ring of an element.
struct FocusRing {
    Rect rect{};
    float radius = 0.f;
};

// Base class for every widget instance.
class Node {
public:
    Node(NodeKind k, Modifier m) : kind(k), mod(std::move(m)), key(mod.key_) {}
    virtual ~Node() = default;

    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    // Identity for reconciliation: kind + optional key.
    bool sameIdentity(const Node& other) const {
        if (kind != other.kind) return false;
        if (key.empty() || other.key.empty()) return true;   // unkeyed: positional
        return key == other.key;
    }

    // Copy configuration from a freshly-emitted twin. Interaction state
    // (hovered/pressed), layout results, and content group refs are NOT copied
    // (they belong to the reused node's identity).
    virtual void applyConfig(const Node& src) {
        mod = src.mod;
        key = src.key;
    }

    // Compose-style two-pass layout.
    virtual Size measure(const Constraints& c, Composer& comp) = 0;
    virtual void place(int x, int y) = 0;   // sets the absolute bounds rect

    // Asked by a Row after measure() with no limit on the width: how narrow the
    // node can get when there is less room, by wrapping the text in it.
    virtual int narrowestWidth() const { return measuredSize.w; }
    // The same for a node around content that can be as narrow as `content`.
    int narrowestAround(int content) const {
        const bool fixed = mod.size_ && mod.size_->w >= 0;
        return fixed ? measuredSize.w
                     : std::min(measuredSize.w, content + mod.padLeft() + mod.padRight());
    }

    // How far draw() goes beyond the bounds, in DIPs, such as with a focus ring
    // around only a part of the widget. A line of 2 along the bounds needs no word
    // here: a window draws 1 DIP more than what changed.
    virtual int drawsOutside() const { return 0; }

    // Widget-specific content drawing (modifier backdrop/border handled by
    // Composer::drawNode).
    virtual void draw(Canvas& cv) = 0;

    // False: the node takes no press and no focus, and neither does what lies under it.
    virtual bool isEnabled() const { return true; }

    // ---- focus / keyboard (implemented by focusable widgets) -------------
    // The Composer routes keyboard input to the focused node; the default
    // implementations ignore it. comp is the routing Composer (for text
    // measurement). Return true from the handlers when the input was
    // consumed (a repaint is scheduled).
    virtual bool isFocusable() const { return false; }
    // False: a click leaves the focus where it is, and only Tab moves it here.
    virtual bool takesFocusOnClick() const { return true; }
    // The ring while focusVisible is set. A focusable widget draws its own.
    virtual std::optional<FocusRing> focusRing() const {
        if (isFocusable() || !mod.clickable_) return std::nullopt;
        return FocusRing{bounds, static_cast<float>(mod.cornerRadius_)};
    }
    // While true, Tab moves only through the elements inside this node, such
    // as a panel open over the rest of the window.
    virtual bool keepsFocus() const { return false; }
    // While true, the node is drawn above the rest of the window, and only it and
    // the elements inside it take input. The focus moves into it when it opens
    // and back when it closes. The one that opened last is on top.
    virtual bool isModal() const { return false; }
    // False for a node that lies over the window, wherever it is in the tree:
    // its container measures and places it, and leaves no gap or cell for it.
    virtual bool takesRoom() const { return true; }
    // True for widgets that type text (TextField, TextArea). While one is
    // focused, keys that type a character are not offered to onKey handlers.
    virtual bool takesText() const { return false; }
    // The mouse pointer the widget shows when its Modifier sets none.
    virtual Cursor ownCursor() const { return Cursor::Default; }
    virtual bool handleTextInput(std::string_view /*text*/) { return false; }
    virtual bool handleKeyDown(const KeyEvent& e, Composer& comp) {
        (void)e;
        (void)comp;
        return false;
    }
    // Called when the node gains (or re-gains) focus from a click at (x, y),
    // so a text widget can position its caret (multi-line ones use the y).
    virtual void onFocus(Composer& comp, int x, int y) {
        (void)comp;
        (void)x;
        (void)y;
    }
    // Called when the node loses focus to another one, or to none.
    virtual void onBlur(Composer& comp) { (void)comp; }
    // Called on mouse-move while the left button is held on a focused node
    // (drag): a text widget extends its selection to (x, y).
    virtual void onDrag(Composer& comp, int x, int y) {
        (void)comp;
        (void)x;
        (void)y;
    }

    // The pointer is at (x, y), over the node or its popup. Return true when
    // the node looks different now (a repaint is scheduled). May be called
    // again for the same point.
    virtual bool onHover(Composer& comp, int x, int y) {
        (void)comp;
        (void)x;
        (void)y;
        return false;
    }
    // The left button was pressed on the node (see onFocus) and has come up
    // again at (x, y), still over the node or its popup.
    virtual void onClick(Composer& comp, int x, int y) {
        (void)comp;
        (void)x;
        (void)y;
    }

    // What the window shows behind the content when this is the root node.
    // None: the light theme's background.
    virtual std::optional<Color> windowBackground() const { return std::nullopt; }

    // ---- popup ------------------------------------------------------------
    // What the node shows on top of everything else between
    // Composer::openPopup(*this) and closePopup(): the list of a dropdown.
    // It gets the same onFocus / onDrag / onHover / onClick / onScroll calls as
    // the node itself.
    //
    // Where it goes in a window of this size, called after every layout. An
    // empty rect closes it.
    virtual Rect popupBounds(Size window) {
        (void)window;
        return {};
    }
    virtual void drawPopup(Canvas& cv) { (void)cv; }

    // ---- for a node that opened a menu with Composer::openMenu --------------
    // The menu goes below this, or above it where there is no room.
    virtual Rect menuAnchor() const { return bounds; }
    // While its menu is open, the pointer moved over the node.
    virtual void onPointerBesideMenu(Composer& comp, int x, int y) {
        (void)comp;
        (void)x;
        (void)y;
    }
    // While its menu is open, the node was pressed. Return true to keep a menu
    // open; it closes otherwise.
    virtual bool onPressBesideMenu(Composer& comp, int x, int y) {
        (void)comp;
        (void)x;
        (void)y;
        return false;
    }
    // Left (-1) or Right (1) was pressed in its menu.
    virtual void onMenuSideKey(Composer& comp, int step) {
        (void)comp;
        (void)step;
    }
    virtual void onMenuClosed() {}

    // ---- scroll containers ------------------------------------------------
    // A scroll container pushes a viewport clip around its content group's
    // drawing; the Composer pops it afterwards. Return true if a clip was
    // pushed. The container's own draw() then draws overlays (scrollbar).
    // A container that shows only part of its children: where clicks on them
    // count, as clipContent() cuts what is drawn. None: everywhere.
    virtual std::optional<Rect> childClip() const { return std::nullopt; }
    virtual bool clipContent(Canvas& cv) {
        (void)cv;
        return false;
    }
    // This node as a list, whose items the arrow keys go through.
    virtual ListNode* asList() { return nullptr; }
    // Scrolls as little as needed to show r, a part of the content. Returns
    // where r is afterwards.
    virtual Rect scrollToShow(const Rect& r) { return r; }
    // Whether this node is a scroll container (for mouse-wheel routing).
    virtual bool isScrollContainer() const { return false; }
    // How long all that it scrolls is. Its scrollbar shows it.
    virtual int scrolledLength() const { return 0; }
    // Scroll by the given number of DIPs (positive = up). Return
    // true if the scroll offset actually moved (the Composer re-lays-out).
    virtual bool onScroll(int dips) {
        (void)dips;
        return false;
    }
    // Same for horizontal scrolling (positive = left).
    virtual bool onHScroll(int dips) {
        (void)dips;
        return false;
    }

    // ---- scrollbar interaction ------------------------------------------
    // Called when the left button goes down: return true when (x, y) is on
    // this scroll container's scrollbar (a drag begins; the grab offset from
    // the thumb's start is recorded internally). Scrollbars are drawn INSIDE
    // the container and overlap its content, so the Composer checks them
    // before hit-testing content.
    virtual bool scrollbarHit(int x, int y) {
        (void)x;
        (void)y;
        return false;
    }
    // Continue a scrollbar drag at (x, y). Return true if the scroll moved.
    virtual bool scrollbarDrag(int x, int y) {
        (void)x;
        (void)y;
        return false;
    }
    // The drag ended (button released, or the node was destroyed mid-drag).
    virtual void scrollbarDragEnd() {}

    // The bounds inside the padding.
    Rect innerBounds() const {
        return {bounds.x + mod.padLeft(), bounds.y + mod.padTop(),
                std::max(0, bounds.w - mod.padLeft() - mod.padRight()),
                std::max(0, bounds.h - mod.padTop() - mod.padBottom())};
    }

    NodeKind kind = NodeKind::Box;
    Modifier mod;
    std::string key;

    // For layout nodes: the group whose entries are this node's children.
    Group* contentGroup = nullptr;

    Rect bounds{};          // absolute position after layout (DIPs)
    Rect lastBounds{};      // bounds and scrolledLength() after the layout before
    int lastScrolledLength = 0;
    Size measuredSize{};    // size produced by measure() this pass

    // Interaction state (persists across recomposition via node reuse).
    bool hovered = false;
    bool pointerOver = false;   // the pointer is over it or a child (Modifier::onHover)
    bool pressed = false;
    bool focused = false;   // the Composer's focused node
    // Focused, and by the keyboard: a click on a button leaves no ring on it.
    bool focusVisible = false;
};

// A list of items: one Tab stop, in which the arrow keys go from item to item.
// Only some items may be in the tree.
struct ListNode : Node {
    using Node::Node;

    int focusedItem = -1;   // the last one that had the focus

    ListNode* asList() override { return this; }

    virtual int itemCount() const = 0;
    virtual int itemsPerPage() const = 0;
    virtual int firstVisibleItem() const = 0;     // that is not cut off
    virtual Node* itemNode(int item) const = 0;   // nullptr: not in the tree
    virtual int itemOf(const Node& node) const = 0;   // -1: not an item of the list
    virtual void scrollToItem(int item) = 0;      // it is in the tree after the next layout
};

// A slot entry inside a group's child list: either a node or a nested group.
// Nodes are owned by the entry (unique_ptr); groups are owned by the Composer
// registry and referenced by raw pointer.
//
// Defined after Node: in C++23 std::unique_ptr is constexpr, and the members
// here need the complete type.
struct SlotEntry {
    enum class Kind : uint8_t { Node, Group } kind = Kind::Node;
    std::unique_ptr<Node> node;  // valid when kind == Node
    Group* group = nullptr;      // valid when kind == Group

    SlotEntry() = default;
    SlotEntry(SlotEntry&&) = default;
    SlotEntry& operator=(SlotEntry&&) = default;
    SlotEntry(const SlotEntry&) = delete;
    SlotEntry& operator=(const SlotEntry&) = delete;

    static SlotEntry makeNode(std::unique_ptr<Node> n) {
        SlotEntry e;
        e.kind = Kind::Node;
        e.node = std::move(n);
        return e;
    }
    static SlotEntry makeGroup(Group* g) {
        SlotEntry e;
        e.kind = Kind::Group;
        e.group = g;
        return e;
    }
};

inline Node* entryNode(SlotEntry& e) {
    return e.kind == SlotEntry::Kind::Node ? e.node.get() : nullptr;
}
inline const Node* entryNode(const SlotEntry& e) {
    return e.kind == SlotEntry::Kind::Node ? e.node.get() : nullptr;
}

} // namespace v1
} // namespace miune
