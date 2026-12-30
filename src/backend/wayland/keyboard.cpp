// Miune — what the keys of a Wayland keyboard mean, with xkbcommon.
#include "keyboard.hpp"

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <clocale>
#include <cstdlib>
#include <string_view>

namespace miune {
inline namespace v1 {
namespace detail {

namespace {

constexpr xkb_keycode_t xkbCode(std::uint32_t code) {
    return code + 8; // XKB counts from 8
}

struct NamedKey {
    xkb_keysym_t symbol;
    Key key;
};
// Key's values are Windows key codes; those without a name are given as such.
constexpr NamedKey kNamedKeys[] = {
    {XKB_KEY_BackSpace, Key::Backspace},
    {XKB_KEY_Tab, Key::Tab},
    {XKB_KEY_ISO_Left_Tab, Key::Tab},
    {XKB_KEY_Return, Key::Enter},
    {XKB_KEY_KP_Enter, Key::Enter},
    {XKB_KEY_Escape, Key::Escape},
    {XKB_KEY_space, Key::Space},
    {XKB_KEY_Page_Up, Key::PageUp},
    {XKB_KEY_KP_Page_Up, Key::PageUp},
    {XKB_KEY_Page_Down, Key::PageDown},
    {XKB_KEY_KP_Page_Down, Key::PageDown},
    {XKB_KEY_End, Key::End},
    {XKB_KEY_KP_End, Key::End},
    {XKB_KEY_Home, Key::Home},
    {XKB_KEY_KP_Home, Key::Home},
    {XKB_KEY_Left, Key::Left},
    {XKB_KEY_KP_Left, Key::Left},
    {XKB_KEY_Up, Key::Up},
    {XKB_KEY_KP_Up, Key::Up},
    {XKB_KEY_Right, Key::Right},
    {XKB_KEY_KP_Right, Key::Right},
    {XKB_KEY_Down, Key::Down},
    {XKB_KEY_KP_Down, Key::Down},
    {XKB_KEY_Insert, Key::Insert},
    {XKB_KEY_KP_Insert, Key::Insert},
    {XKB_KEY_Delete, Key::Delete},
    {XKB_KEY_KP_Delete, Key::Delete},
    {XKB_KEY_Menu, Key::ContextMenu},
    {XKB_KEY_Shift_L, static_cast<Key>(0x10)},
    {XKB_KEY_Shift_R, static_cast<Key>(0x10)},
    {XKB_KEY_Control_L, static_cast<Key>(0x11)},
    {XKB_KEY_Control_R, static_cast<Key>(0x11)},
    {XKB_KEY_Alt_L, static_cast<Key>(0x12)},
    {XKB_KEY_Alt_R, static_cast<Key>(0x12)},
    {XKB_KEY_ISO_Level3_Shift, static_cast<Key>(0x12)},
    {XKB_KEY_KP_Multiply, static_cast<Key>(0x6A)},
    {XKB_KEY_KP_Add, static_cast<Key>(0x6B)},
    {XKB_KEY_KP_Subtract, static_cast<Key>(0x6D)},
    {XKB_KEY_KP_Decimal, static_cast<Key>(0x6E)},
    {XKB_KEY_KP_Divide, static_cast<Key>(0x6F)},
    {XKB_KEY_semicolon, static_cast<Key>(0xBA)},
    {XKB_KEY_equal, static_cast<Key>(0xBB)},
    {XKB_KEY_plus, static_cast<Key>(0xBB)},
    {XKB_KEY_comma, static_cast<Key>(0xBC)},
    {XKB_KEY_minus, static_cast<Key>(0xBD)},
    {XKB_KEY_period, static_cast<Key>(0xBE)},
    {XKB_KEY_slash, static_cast<Key>(0xBF)},
    {XKB_KEY_grave, static_cast<Key>(0xC0)},
    {XKB_KEY_bracketleft, static_cast<Key>(0xDB)},
    {XKB_KEY_backslash, static_cast<Key>(0xDC)},
    {XKB_KEY_bracketright, static_cast<Key>(0xDD)},
    {XKB_KEY_apostrophe, static_cast<Key>(0xDE)},
};

constexpr Key letterKey(char lower) {
    return static_cast<Key>(lower - 'a' + 'A');
}

// The letter printed at this place on a US keyboard, for layouts whose own
// letters are not Latin: Ctrl+S works on a Cyrillic one too.
Key usLetter(std::uint32_t code) {
    struct Row {
        std::uint32_t first;
        std::string_view letters;
    };
    for (const Row& row :
         {Row{KEY_Q, "qwertyuiop"}, Row{KEY_A, "asdfghjkl"}, Row{KEY_Z, "zxcvbnm"}}) {
        if (code >= row.first && code - row.first < row.letters.size())
            return letterKey(row.letters[code - row.first]);
    }
    return Key::None;
}

bool printable(char32_t character) {
    return character >= 0x20 && character != 0x7F;
}

} // namespace

void Keyboard::setLayout(const char* keymap) {
    if (!m_context) return;
    decltype(m_keymap) next{xkb_keymap_new_from_string(
        m_context.get(), keymap, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS)};
    if (!next) return;
    m_keymap = std::move(next);
    m_state.reset(xkb_state_new(m_keymap.get()));
    m_plainState.reset(xkb_state_new(m_keymap.get()));
    if (m_compose) return;
    // The accents to combine depend on the user's language. (Not setlocale():
    // that would change the whole program.)
    const char* locale = "C";
    for (const char* name : {"LC_ALL", "LC_CTYPE", "LANG"}) {
        const char* value = std::getenv(name);
        if (value && *value) {
            locale = value;
            break;
        }
    }
    const std::unique_ptr<xkb_compose_table, Releases<xkb_compose_table_unref>> table{
        xkb_compose_table_new_from_locale(m_context.get(), locale, XKB_COMPOSE_COMPILE_NO_FLAGS)};
    if (table) m_compose.reset(xkb_compose_state_new(table.get(), XKB_COMPOSE_STATE_NO_FLAGS));
}

void Keyboard::setModifiers(std::uint32_t depressed, std::uint32_t latched, std::uint32_t locked,
                            std::uint32_t group) {
    if (!m_state || !m_plainState) return;
    xkb_state_update_mask(m_state.get(), depressed, latched, locked, 0, 0, group);
    const auto bit = [this](const char* name) {
        const xkb_mod_index_t index = xkb_keymap_mod_get_index(m_keymap.get(), name);
        return index == XKB_MOD_INVALID ? 0u : 1u << index;
    };
    const std::uint32_t kept = bit(XKB_MOD_NAME_SHIFT) | bit(XKB_MOD_NAME_CAPS);
    xkb_state_update_mask(m_plainState.get(), depressed & kept, latched & kept, locked & kept, 0, 0,
                          group);
}

bool Keyboard::altGr() const {
    return m_state &&
           xkb_state_mod_name_is_active(m_state.get(), "Mod5", XKB_STATE_MODS_EFFECTIVE) > 0;
}

Mods Keyboard::mods() const {
    Mods held;
    if (!m_state) return held;
    const auto active = [this](const char* name) {
        return xkb_state_mod_name_is_active(m_state.get(), name, XKB_STATE_MODS_EFFECTIVE) > 0;
    };
    if (active(XKB_MOD_NAME_SHIFT)) held |= Mods::Shift;
    if (active(XKB_MOD_NAME_CTRL)) held |= Mods::Ctrl;
    if (active(XKB_MOD_NAME_ALT)) held |= Mods::Alt;
    // As on Windows, so an app tells AltGr from a shortcut the same way.
    if (altGr()) held |= Mods::Ctrl | Mods::Alt;
    return held;
}

Key Keyboard::key(std::uint32_t code) const {
    // The digit row is digits on every layout, whatever it types.
    if (code >= KEY_1 && code <= KEY_9) return static_cast<Key>('1' + (code - KEY_1));
    if (code == KEY_0) return Key::D0;

    const xkb_keysym_t* symbols = nullptr;
    const xkb_layout_index_t layout = xkb_state_key_get_layout(m_state.get(), xkbCode(code));
    const int count =
        xkb_keymap_key_get_syms_by_level(m_keymap.get(), xkbCode(code), layout, 0, &symbols);
    const xkb_keysym_t base = count > 0 ? symbols[0] : XKB_KEY_NoSymbol;
    // What a keypad key does depends on Num Lock.
    const xkb_keysym_t now = xkb_state_key_get_one_sym(m_state.get(), xkbCode(code));
    if (now >= XKB_KEY_KP_0 && now <= XKB_KEY_KP_9)
        return static_cast<Key>(0x60 + (now - XKB_KEY_KP_0));
    const bool keypad = now >= XKB_KEY_KP_Space && now <= XKB_KEY_KP_Equal;
    const xkb_keysym_t symbol = keypad ? now : base;
    if (symbol >= XKB_KEY_F1 && symbol <= XKB_KEY_F24)
        return static_cast<Key>(static_cast<int>(Key::F1) + static_cast<int>(symbol - XKB_KEY_F1));
    if (symbol >= XKB_KEY_a && symbol <= XKB_KEY_z) return letterKey(static_cast<char>(symbol));
    const auto* named = std::ranges::find(kNamedKeys, symbol, &NamedKey::symbol);
    if (named != std::end(kNamedKeys)) return named->key;
    return xkb_keysym_to_utf32(symbol) > 0x7F ? usLetter(code) : Key::None;
}

char32_t Keyboard::plainChar(std::uint32_t code) const {
    const char32_t character = xkb_state_key_get_utf32(m_plainState.get(), xkbCode(code));
    return printable(character) ? character : 0;
}

KeyEvent Keyboard::event(std::uint32_t code, bool repeat) const {
    if (!m_state) return {.repeat = repeat};
    return {.key = key(code), .mods = mods(), .ch = plainChar(code), .repeat = repeat};
}

std::string Keyboard::type(std::uint32_t code) {
    if (!m_state) return {};
    if (!altGr() && !(mods() & (Mods::Ctrl | Mods::Alt)).empty()) return {};
    const xkb_keysym_t symbol = xkb_state_key_get_one_sym(m_state.get(), xkbCode(code));
    char text[64] = {};
    if (m_compose && xkb_compose_state_feed(m_compose.get(), symbol) == XKB_COMPOSE_FEED_ACCEPTED) {
        switch (xkb_compose_state_get_status(m_compose.get())) {
            case XKB_COMPOSE_COMPOSING: return {};
            case XKB_COMPOSE_CANCELLED: xkb_compose_state_reset(m_compose.get()); return {};
            case XKB_COMPOSE_COMPOSED:
                xkb_compose_state_get_utf8(m_compose.get(), text, sizeof(text));
                xkb_compose_state_reset(m_compose.get());
                return text;
            case XKB_COMPOSE_NOTHING: break;
        }
    }
    xkb_state_key_get_utf8(m_state.get(), xkbCode(code), text, sizeof(text));
    return printable(static_cast<unsigned char>(text[0])) ? text : "";
}

bool Keyboard::repeats(std::uint32_t code) const {
    return m_keymap && xkb_keymap_key_repeats(m_keymap.get(), xkbCode(code)) != 0;
}

} // namespace detail
} // namespace v1
} // namespace miune
