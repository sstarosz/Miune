// Miune — themes: the colors and fonts of a window.
//
// A widget without a color or a font of its own takes it from currentTheme().
// The theme belongs to the window. It starts with AppOptions::theme, and any
// section can switch it:
//
//   App({.title = "Demo", .theme = NightRed()}, MainScreen).run();
//
//   Dropdown(windowTheme(),
//            Option(Theme::System(), "As the system"),
//            Option(Theme::Light(), "Light"),
//            Option(NightRed(), "Night, red"))
//
// A theme of an app is a function that returns one:
//
//   Theme NightRed() {
//       Theme theme = Theme::Dark();
//       theme.background = Color::fromHex(0xFF120808);
//       theme.text = Color::fromHex(0xFFF0887C);
//       return theme;
//   }
#pragma once

#include <utility>

#include "miune/core/canvas.hpp"
#include "miune/core/color.hpp"
#include "miune/core/state.hpp"

namespace miune { inline namespace v1 {

class WindowTheme;

// The colors and fonts of a window. The defaults are the light ones.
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

    static Theme Light();
    static Theme Dark();
    // The first one while the system uses light colors, the second one while it uses dark ones.
    static WindowTheme System(Theme light = Light(), Theme dark = Dark());
};

// What a window is set to: one theme, or a pair that follows the system. A Theme
// converts to it.
class WindowTheme {
public:
    WindowTheme(const Theme& always) : m_light(always), m_dark(always) {}
    WindowTheme(Theme light, Theme dark) : m_light(std::move(light)), m_dark(std::move(dark)) {}

    const Theme& shown(bool systemIsDark) const { return systemIsDark ? m_dark : m_light; }

    bool operator==(const WindowTheme&) const = default;

private:
    Theme m_light;
    Theme m_dark;
};

inline WindowTheme Theme::System(Theme light, Theme dark) {
    return {std::move(light), std::move(dark)};
}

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

// The theme that the window shows now. A section that reads it runs again when it
// changes. Outside of a window, such as in main(), it is the light one.
Theme currentTheme(); // defined in composer.hpp

} // namespace v1
} // namespace miune
