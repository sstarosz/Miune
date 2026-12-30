// Miune — theming: colors and fonts, readable from any section.
//
// Widgets take each color and font they are not given from the theme that is
// active where they are built (currentTheme()). WithTheme(...) in element.hpp
// sets it:
//
//   static Element MyApp() {
//       auto dark = watch(false);
//       return WithTheme(dark ? Theme::Dark() : Theme::Light(), Section(MainScreen, dark));
//   }
//
// Around the whole app, as here, it also colors the window behind the content.
//
// The active theme is a State<Theme>, so a section that reads it, also through
// the defaults of a widget, is built again when it changes.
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

    Font bodyFont    = Font{"Segoe UI", 14};
    Font labelFont   = Font{"Segoe UI", 13, FontWeight::Medium};
    Font titleFont   = Font{"Segoe UI", 20, FontWeight::Bold};
    Font captionFont = Font{"Segoe UI", 11};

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
// The active theme during composition. Set by the Theme(...) section while
// a deferred child (re)composes; read by currentTheme(). Because it points to
// a State<Theme>, theme-dependent widget defaults register a dependency — a
// theme change recomposes exactly the groups that read themed defaults.
inline thread_local State<Theme>* tlsThemeState = nullptr;
} // namespace detail

// The theme in effect for this section (the light theme outside any
// Theme(...) block). Reading it during composition registers a dependency.
inline Theme currentTheme() {
    if (detail::tlsThemeState) return detail::tlsThemeState->value();
    return Theme::Light();
}

namespace detail {
// RAII: make a State<Theme> the active theme for the current scope. The
// State is captured by value (copies share the same storage), so it stays
// valid regardless of where the part keeps it.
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
