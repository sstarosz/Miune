// Miune — keyboard keys and key events (Modifier::onKey, Modifier::shortcut).
#pragma once

#include <cstdint>
#include <string>

namespace miune { inline namespace v1 {

// A key on the keyboard. The values are the Win32 virtual-key codes, so a
// host can cast wParam: static_cast<Key>(wp). Keys not named here are still
// keys, e.g. static_cast<Key>(0xBB) (VK_OEM_PLUS). Letters and digits are the
// key, not the character it types: Key::S with Mods::Ctrl is Ctrl+S on any
// layout. To match what a key types ('+', '?'), use Char.
enum class Key : int {
    None = 0,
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
    D0 = '0',
    D1 = '1',
    D2 = '2',
    D3 = '3',
    D4 = '4',
    D5 = '5',
    D6 = '6',
    D7 = '7',
    D8 = '8',
    D9 = '9',
    A = 'A',
    B = 'B',
    C = 'C',
    D = 'D',
    E = 'E',
    F = 'F',
    G = 'G',
    H = 'H',
    I = 'I',
    J = 'J',
    K = 'K',
    L = 'L',
    M = 'M',
    N = 'N',
    O = 'O',
    P = 'P',
    Q = 'Q',
    R = 'R',
    S = 'S',
    T = 'T',
    U = 'U',
    V = 'V',
    W = 'W',
    X = 'X',
    Y = 'Y',
    Z = 'Z',
    ContextMenu = 0x5D,   // the key with a menu on it, right of the space bar
    F1 = 0x70,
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

// The held modifier keys: Mods::Shift, Mods::Ctrl, Mods::Alt, combined
// with |. Windows reports AltGr as Ctrl+Alt, so a Ctrl shortcut must not
// fire when Alt is held too.
//
//   if (e.mods == (Mods::Ctrl | Mods::Shift)) ...
//   if (e.mods.has(Mods::Shift)) ...
struct Mods {
    static const Mods None, Shift, Ctrl, Alt;

    constexpr Mods() = default;
    // True when every key in m is held.
    constexpr bool has(Mods m) const { return (bits & m.bits) == m.bits; }
    constexpr bool empty() const { return bits == 0; }
    constexpr Mods operator|(Mods m) const { return Mods(bits | m.bits); }
    constexpr Mods operator&(Mods m) const { return Mods(bits & m.bits); }
    constexpr Mods without(Mods m) const { return Mods(bits & ~m.bits); }
    constexpr Mods& operator|=(Mods m) { bits = static_cast<std::uint8_t>(bits | m.bits); return *this; }
    constexpr bool operator==(const Mods&) const = default;

private:
    constexpr explicit Mods(int b) : bits(static_cast<std::uint8_t>(b)) {}
    std::uint8_t bits = 0;
};
inline constexpr Mods Mods::None{};
inline constexpr Mods Mods::Shift{1};
inline constexpr Mods Mods::Ctrl{2};
inline constexpr Mods Mods::Alt{4};

// A character a key types, for Modifier::shortcut: Char{'+'} is the key
// that types '+' with the current layout (Shift+= on a US keyboard, and the
// + on the keypad).
struct Char {
    constexpr explicit Char(char32_t c) : ch(c) {}
    constexpr explicit Char(char c) : ch(static_cast<unsigned char>(c)) {}
    char32_t ch;
};

// One key press, as Modifier::onKey sees it.
//
// ch is the character the key types with the current layout and Shift, but
// without Ctrl or Alt: '+' for Shift+= on a US layout, 's' for Ctrl+S, 0 for
// keys that type nothing (arrows, F1, Enter). repeat is true when the key is
// held and the system repeats it.
struct KeyEvent {
    Key key = Key::None;
    Mods mods;
    char32_t ch = 0;
    bool repeat = false;

    bool shift() const { return mods.has(Mods::Shift); }
    bool ctrl() const { return mods.has(Mods::Ctrl); }
    bool alt() const { return mods.has(Mods::Alt); }
};

// A key with the modifiers held for it, written as it reads: Mods::Ctrl + Key::S,
// (Mods::Ctrl | Mods::Shift) + Key::S, or a Key alone. Key::None: no shortcut.
struct Shortcut {
    Key key = Key::None;
    Mods mods;

    constexpr Shortcut() = default;
    constexpr Shortcut(Key k) : key(k) {}
    constexpr Shortcut(Mods m, Key k) : key(k), mods(m) {}
    constexpr bool operator==(const Shortcut&) const = default;

    constexpr bool matches(const KeyEvent& e) const {
        return key != Key::None && e.key == key && e.mods == mods;
    }
    // As a menu shows it, "Ctrl+Shift+S"; empty for no shortcut.
    std::string text() const;
};
constexpr Shortcut operator+(Mods mods, Key key) { return {mods, key}; }

namespace detail {
// What is printed on a key, in English; empty for one that is not named in Key.
inline std::string keyName(Key key) {
    const int code = static_cast<int>(key);
    if ((key >= Key::A && key <= Key::Z) || (key >= Key::D0 && key <= Key::D9)) {
        return std::string(1, static_cast<char>(code));
    }
    if (key >= Key::F1 && key <= Key::F12) {
        return "F" + std::to_string(code - static_cast<int>(Key::F1) + 1);
    }
    switch (key) {
        case Key::Backspace: return "Backspace";
        case Key::Tab: return "Tab";
        case Key::Enter: return "Enter";
        case Key::Escape: return "Esc";
        case Key::Space: return "Space";
        case Key::PageUp: return "Page Up";
        case Key::PageDown: return "Page Down";
        case Key::End: return "End";
        case Key::Home: return "Home";
        case Key::Left: return "Left";
        case Key::Up: return "Up";
        case Key::Right: return "Right";
        case Key::Down: return "Down";
        case Key::Insert: return "Insert";
        case Key::Delete: return "Delete";
        case Key::ContextMenu: return "Menu";
        default: return {};
    }
}
} // namespace detail

inline std::string Shortcut::text() const {
    const std::string name = detail::keyName(key);
    if (name.empty()) {
        return {};
    }
    return std::string(mods.has(Mods::Ctrl) ? "Ctrl+" : "") + (mods.has(Mods::Alt) ? "Alt+" : "") +
           (mods.has(Mods::Shift) ? "Shift+" : "") + name;
}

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
inline bool matchesChar(const KeyEvent& e, Char want, Mods mods) {
    if (e.ch == 0 || want.ch == 0) return false;
    if (isAsciiLetter(want.ch)) {
        return lowerAscii(e.ch) == lowerAscii(want.ch) && e.mods == mods;
    }
    return e.ch == want.ch && e.mods.without(Mods::Shift) == mods.without(Mods::Shift);
}
} // namespace detail

} // namespace v1
} // namespace miune
