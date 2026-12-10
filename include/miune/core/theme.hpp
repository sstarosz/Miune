// Miune — theming: color scheme + typography, readable from any composable.
//
// Widgets that don't receive an explicit color/font default from the theme
// that is active where they are built (currentTheme()). Establish a theme for
// a subtree with the WithTheme(...) composable (element.hpp):
//
//   static Element Screen() {
//       auto dark = rememberState(false);
//       return Column(
//           Modifier{}.fillMaxWidth().fillMaxHeight(),
//           Switch(dark, Modifier{}.clickable([dark]() mutable { dark = !dark; })),
//           WithTheme(dark ? Theme::Dark() : Theme::Light(),
//                     CounterCard, ProgressCard)  // sections pick up the theme
//       );
//   }
//
// Theme-dependent content must live in deferred sections (bare function names
// or Composable(...)) — they are (re)built while the theme is active, so their
// widget defaults resolve the right colors/fonts. Pre-built Elements are not
// re-themed (their defaults were already resolved in the enclosing scope).
//
// The active theme is a State<Theme>, so reading theme-dependent defaults
// inside a composable registers a dependency: changing the theme value
// recomposes exactly the groups that read themed defaults.
#pragma once

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/state.hpp"

namespace miune { inline namespace v1 {

// A color scheme + typography scale. The defaults are the classic Miune light
// palette, so an app that never sets a theme looks exactly like before.
struct Theme {
    Color background    = Colors::background;
    Color surface       = Colors::surface;
    Color primary       = Colors::primary;
    Color primaryDark   = Colors::primaryDark;
    Color primaryLight  = Colors::primaryLight;
    Color text          = Colors::text;
    Color textSecondary = Colors::textSecondary;
    Color border        = Colors::border;
    Color danger        = Colors::danger;
    Color success       = Colors::success;
    Color trackOff      = Colors::trackOff;
    Color onPrimary     = Colors::white;

    Font body    = Font{"Segoe UI", 14};
    Font label   = Font{"Segoe UI", 13, FontWeight::Medium};
    Font title   = Font{"Segoe UI", 20, FontWeight::Bold};
    Font caption = Font{"Segoe UI", 11};

    bool operator==(const Theme&) const = default;

    static Theme Light();   // the classic Miune palette
    static Theme Dark();    // a dark scheme
};

inline Theme Theme::Light() { return Theme{}; }

inline Theme Theme::Dark() {
    Theme t;
    t.background    = Color::fromHex(0xFF1B1B1F);
    t.surface       = Color::fromHex(0xFF252529);
    t.primary       = Color::fromHex(0xFF4CC2FF);
    t.primaryDark   = Color::fromHex(0xFF2E9CE0);
    t.primaryLight  = Color::fromHex(0xFF7FD4FF);
    t.text          = Color::fromHex(0xFFE6E6EB);
    t.textSecondary = Color::fromHex(0xFF9A9AA3);
    t.border        = Color::fromHex(0xFF3A3A40);
    t.danger        = Color::fromHex(0xFFFF6E60);
    t.success       = Color::fromHex(0xFF69DB7C);
    t.trackOff      = Color::fromHex(0xFF4A4A52);
    t.onPrimary     = Colors::black;
    return t;
}

namespace detail {
// The active theme during composition. Set by the Theme(...) composable while
// a deferred child (re)composes; read by currentTheme(). Because it points to
// a State<Theme>, theme-dependent widget defaults register a dependency — a
// theme change recomposes exactly the groups that read themed defaults.
inline thread_local State<Theme>* tlsThemeState = nullptr;
} // namespace detail

// The theme in effect for this composable (the light theme outside any
// Theme(...) block). Reading it during composition registers a dependency.
inline Theme currentTheme() {
    if (detail::tlsThemeState) return detail::tlsThemeState->get();
    return Theme::Light();
}

namespace detail {
// RAII: make a State<Theme> the active theme for the current scope. The
// State is captured by value (copies share the same storage), so it stays
// valid regardless of where the remembered slot lives.
struct ThemeGuard {
    State<Theme>* prev = nullptr;
    explicit ThemeGuard(State<Theme>& s) : prev(tlsThemeState) {
        tlsThemeState = &s;
    }
    ~ThemeGuard() { tlsThemeState = prev; }
    ThemeGuard(const ThemeGuard&) = delete;
    ThemeGuard& operator=(const ThemeGuard&) = delete;
};
} // namespace detail

} // namespace v1
} // namespace miune
