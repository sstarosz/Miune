// Miune — the shape of the mouse pointer (Modifier::cursor).
#pragma once

#include <cstdint>

namespace miune { inline namespace v1 {

// The mouse pointer over an element. The host draws it with the system's own
// pointers where there is one.
enum class Cursor : std::uint8_t {
    Default,             // not set: the one of the element around it, else Arrow
    Arrow,               // the normal pointer
    Hand,                // a pointing hand, as over a link
    Grab,                // an open hand: this can be dragged
    Grabbing,            // a closed hand: this is being dragged
    Crosshair,           // a cross, for picking a point
    Text,                // the I-beam of text fields
    Move,                // arrows in four directions
    ResizeHorizontal,    // arrows left and right
    ResizeVertical,      // arrows up and down
    ResizeDiagonal,      // arrows to the top left and bottom right
    ResizeAntiDiagonal,  // arrows to the top right and bottom left
    Wait,                // busy
    NotAllowed,          // a circle with a stroke through it
};

} // namespace v1
} // namespace miune
