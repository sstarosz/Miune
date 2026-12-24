// Miune — what the keys of a Wayland keyboard mean, with xkbcommon.
//
// Internal; not installed, not part of the public API.
#pragma once

#include <xkbcommon/xkbcommon-compose.h>
#include <xkbcommon/xkbcommon.h>

#include <cstdint>
#include <memory>
#include <string>

#include "miune/core/key.hpp"

namespace miune {
inline namespace v1 {
namespace detail {

template <auto release> struct Releases {
    void operator()(auto* object) const { release(object); }
};

class Keyboard {
public:
    // The layout the compositor sends, as text; keeps the old one if it is broken.
    void setLayout(const char* keymap);
    void setModifiers(std::uint32_t depressed, std::uint32_t latched, std::uint32_t locked,
                      std::uint32_t group);

    Mods mods() const;
    // `code` is the kernel's key code, as wl_keyboard sends it.
    KeyEvent event(std::uint32_t code, bool repeat) const;
    // What the press types, UTF-8: also a letter with an accent typed before
    // it. Empty for a shortcut and for keys that type nothing.
    std::string type(std::uint32_t code);
    bool repeats(std::uint32_t code) const;

private:
    Key key(std::uint32_t code) const;
    char32_t plainChar(std::uint32_t code) const;
    bool altGr() const;

    std::unique_ptr<xkb_context, Releases<xkb_context_unref>> m_context{
        xkb_context_new(XKB_CONTEXT_NO_FLAGS)};
    std::unique_ptr<xkb_keymap, Releases<xkb_keymap_unref>> m_keymap;
    std::unique_ptr<xkb_state, Releases<xkb_state_unref>> m_state;
    // With Shift and Caps Lock only, for KeyEvent::ch.
    std::unique_ptr<xkb_state, Releases<xkb_state_unref>> m_plainState;
    std::unique_ptr<xkb_compose_state, Releases<xkb_compose_state_unref>> m_compose;
};

} // namespace detail
} // namespace v1
} // namespace miune
