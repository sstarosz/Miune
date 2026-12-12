// Miune — keyboard keys and key events (Modifier::onKey, Modifier::shortcut).
#pragma once

namespace miune { inline namespace v1 {

// Keyboard key codes passed to Composer::handleKeyDown. The values match the
// Win32 VK_* codes for these keys (which coincide with the ASCII codes for
// the printable ones), so a host loop can pass wParam straight through.
// Keys not listed here use their VK_* value: letters 'A'..'Z' and digits
// '0'..'9' are their ASCII codes.
namespace Key {
enum : int {
    Backspace = 0x08,
    Tab = 0x09,
    Enter = 0x0D,
    Escape = 0x1B,
    Space = 0x20,
    PageUp = 0x21,
    PageDown = 0x22,
    End = 0x23,
    Home = 0x24,
    Left = 0x25,
    Up = 0x26,
    Right = 0x27,
    Down = 0x28,
    Insert = 0x2D,
    Delete = 0x2E,
    A = 0x41,   // Ctrl+A = select all (the key code, not the letter)
    F1 = 0x70,  // F1..F12 are F1 + 0..11
    F2 = 0x71,
    F3 = 0x72,
    F4 = 0x73,
    F5 = 0x74,
    F6 = 0x75,
    F7 = 0x76,
    F8 = 0x77,
    F9 = 0x78,
    F10 = 0x79,
    F11 = 0x7A,
    F12 = 0x7B,
};

// Modifier-key bitmask passed as the second argument of
// Composer::handleKeyDown (and Node::handleKeyDown). Windows reports AltGr
// as Ctrl+Alt — handlers must not treat Ctrl shortcuts as pressed when
// ModAlt is also set.
enum Mods : int {
    ModShift = 1,
    ModCtrl = 2,
    ModAlt = 4,
};
} // namespace Key

// One key press, as Modifier::onKey sees it.
//
// key is the key code (Key::*, or the VK_* value). mods is a Key::Mods
// bitmask. ch is the character the key types with the current layout and
// Shift, but without Ctrl or Alt: '+' for Shift+= on a US layout, 's' for
// Ctrl+S, 0 for keys that type nothing (arrows, F1, Enter). repeat is true
// when the key is held and the system repeats it.
struct KeyEvent {
    int key = 0;
    int mods = 0;
    char32_t ch = 0;
    bool repeat = false;

    bool shift() const { return (mods & Key::ModShift) != 0; }
    bool ctrl() const { return (mods & Key::ModCtrl) != 0; }
    bool alt() const { return (mods & Key::ModAlt) != 0; }
};

namespace detail {
inline char32_t lowerAscii(char32_t c) {
    return (c >= U'A' && c <= U'Z') ? c + (U'a' - U'A') : c;
}
inline bool isAsciiLetter(char32_t c) {
    const char32_t l = lowerAscii(c);
    return l >= U'a' && l <= U'z';
}

// Does a key event match a character shortcut? Letters match either case
// and Shift must be as asked. Other characters ignore Shift, since Shift is
// often how they are typed ('+' is Shift+= on a US layout). Ctrl and Alt
// must always be as asked.
inline bool matchesChar(const KeyEvent& e, char32_t want, int mods) {
    if (e.ch == 0 || want == 0) return false;
    if (isAsciiLetter(want)) {
        return lowerAscii(e.ch) == lowerAscii(want) && e.mods == mods;
    }
    const int ignore = Key::ModShift;
    return e.ch == want && (e.mods & ~ignore) == (mods & ~ignore);
}
} // namespace detail

} // namespace v1
} // namespace miune
