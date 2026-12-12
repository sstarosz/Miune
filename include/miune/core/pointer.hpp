// Miune — pointer events: the mouse as seen by one element
// (Modifier::pointerInput).
#pragma once

#include <cstdint>

#include "miune/core/key.hpp"
#include "miune/core/layout.hpp"

namespace miune { inline namespace v1 {

enum class PointerButton : std::uint8_t { None = 0, Left = 1, Right = 2, Middle = 4 };

enum class PointerEventType : std::uint8_t {
    Press,     // a button went down on the element
    Release,   // ... and came up again, wherever the pointer is by then
    Click,     // follows the Release of a press that did not become a drag
    Drag,      // moved with a button held since a Press on the element
    Move,      // moved over the element with no button held
    Leave,     // no longer over the element (ends a series of Move events)
    Wheel,     // the wheel turned over the element
    Cancel,    // the press ended without a Release (the window lost the mouse)
};

// A Press captures the pointer: until every button is released, the element
// receives all pointer events, also those outside of its bounds.
//
// A press ends in either Drags or a Click, never both: it becomes a drag when
// the pointer has moved a few DIPs (the first Drag covers that distance) or
// another button joins.
struct PointerEvent {
    PointerEventType type = PointerEventType::Move;
    // Position in the coordinates DrawScope uses: DIPs from the element's
    // top-left corner, inside its padding. Outside of [0, width) x [0, height)
    // in the padding and while dragging past the edges.
    float x = 0.f;
    float y = 0.f;
    Size size{}; // of the element inside its padding, as DrawScope::size()
    // Drag: the distance from the previous Press or Drag.
    float dx = 0.f;
    float dy = 0.f;
    // Press, Release, Click: the button that changed. Drag: the one held (the
    // first one pressed when there are several).
    PointerButton button = PointerButton::None;
    int clicks = 0;   // Click: 1, 2 for a double click (after a 1), and so on
    Mods mods;      // held modifier keys
    // Wheel: notches turned, positive = up (left when horizontal). Touchpads
    // send fractions. Shift+wheel arrives as horizontal.
    float wheel = 0.f;
    bool horizontal = false;
};

} // namespace v1
} // namespace miune
