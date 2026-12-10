// Miune — core color types and palette.
#pragma once

#include <cstdint>

namespace miune { inline namespace v1 {

// RGBA color (straight alpha).
struct Color {
    uint8_t r = 0, g = 0, b = 0, a = 255;

    constexpr Color() = default;
    constexpr Color(uint8_t r_, uint8_t g_, uint8_t b_, uint8_t a_ = 255)
        : r(r_), g(g_), b(b_), a(a_) {}

    bool operator==(const Color&) const = default;

    // fromHex(0xAARRGGBB)
    static constexpr Color fromHex(uint32_t argb) {
        return Color{static_cast<uint8_t>(argb >> 16),
                     static_cast<uint8_t>(argb >> 8),
                     static_cast<uint8_t>(argb),
                     static_cast<uint8_t>(argb >> 24)};
    }

    uint32_t toARGB() const {
        return (uint32_t{a} << 24) | (uint32_t{r} << 16) |
               (uint32_t{g} << 8) | uint32_t{b};
    }

    constexpr Color withAlpha(uint8_t alpha) const { return Color{r, g, b, alpha}; }
};

// Mix toward white (amount in [0,1]).
inline Color lighten(Color c, float amount) {
    amount = amount < 0.f ? 0.f : (amount > 1.f ? 1.f : amount);
    auto mix = [amount](uint8_t v) {
        return static_cast<uint8_t>(static_cast<float>(v) +
                                    (255.f - static_cast<float>(v)) * amount);
    };
    return Color{mix(c.r), mix(c.g), mix(c.b), c.a};
}

// Mix toward black (amount in [0,1]).
inline Color darken(Color c, float amount) {
    amount = amount < 0.f ? 0.f : (amount > 1.f ? 1.f : amount);
    auto mix = [amount](uint8_t v) {
        return static_cast<uint8_t>(static_cast<float>(v) * (1.f - amount));
    };
    return Color{mix(c.r), mix(c.g), mix(c.b), c.a};
}

// A small default palette (light theme).
namespace Colors {
inline constexpr Color transparent{0, 0, 0, 0};
inline constexpr Color white{255, 255, 255};
inline constexpr Color black{0, 0, 0};

inline constexpr Color background   = Color::fromHex(0xFFF3F3F5);
inline constexpr Color surface      = Color::fromHex(0xFFFFFFFF);
inline constexpr Color primary      = Color::fromHex(0xFF0067C0);
inline constexpr Color primaryDark  = Color::fromHex(0xFF00529C);
inline constexpr Color primaryLight = Color::fromHex(0xFF3E8FD9);
inline constexpr Color text         = Color::fromHex(0xFF1B1B1F);
inline constexpr Color textSecondary= Color::fromHex(0xFF6E6E73);
inline constexpr Color border       = Color::fromHex(0xFFD9D9DE);
inline constexpr Color danger       = Color::fromHex(0xFFC42B1C);
inline constexpr Color success      = Color::fromHex(0xFF0F7B0F);
inline constexpr Color trackOff     = Color::fromHex(0xFFC9C9CE);
} // namespace Colors

} // namespace v1
} // namespace miune
