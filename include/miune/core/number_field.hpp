// Miune — NumberField: a number with its unit, a range and arrow-key steps.
#pragma once

#include <concepts>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "miune/core/element.hpp"
#include "miune/core/key.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/state.hpp"
#include "miune/core/theme.hpp"
#include "miune/core/widgets.hpp"

namespace miune {
inline namespace v1 {

// What a NumberField takes: its unit (shown in the field, after the number),
// its range, how far Up and Down move it, and how many decimals it shows (-1:
// as few as the number needs).
struct NumberFieldOptions {
    std::string unit;
    double min = -std::numeric_limits<double>::infinity();
    double max = std::numeric_limits<double>::infinity();
    double step = 1.0;
    int decimals = -1;
};

namespace detail {

inline std::string formatNumber(double v, int decimals) {
    if (decimals >= 0) return std::format("{:.{}f}", v, decimals);
    // 15 digits: all that a double always keeps, so that 0.1 + 0.2 shows as 0.3.
    return std::format("{:.15g}", v);
}

// The number the text reads as, if it is one and nothing else.
inline std::optional<double> parseNumber(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    if (!text.empty() && text.front() == '+') text.remove_prefix(1);
    if (text.empty()) return std::nullopt;
    double v = 0.0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (ec != std::errc{} || end != text.data() + text.size() || !std::isfinite(v))
        return std::nullopt;
    return v;
}

// What is wrong with the text, or empty when it is a number in the range.
inline std::string numberError(std::string_view text, const NumberFieldOptions& o) {
    const std::optional<double> v = parseNumber(text);
    const bool low = std::isfinite(o.min), high = std::isfinite(o.max);
    const auto bound = [&o](double b) { return formatNumber(b, o.decimals); };
    if (v && (!low || *v >= o.min) && (!high || *v <= o.max)) return {};
    if (low && high) return "Between " + bound(o.min) + " and " + bound(o.max);
    if (low) return "At least " + bound(o.min);
    if (high) return "At most " + bound(o.max);
    return "Not a number";
}

} // namespace detail

// ---------------------------------------------------------------------------
// NumberFieldNode — a TextField whose text is a draft of the number while it
// has focus. An edit that makes a number in the range is written at once; one
// that does not shows the field in the danger color and writes nothing. Without
// focus the field shows the value itself, so a bad draft is dropped when the
// focus moves on.
// ---------------------------------------------------------------------------
struct NumberFieldNode : TextFieldNode {
    std::function<double()> current;
    std::function<void(double)> onChange;
    NumberFieldOptions options;
    State<std::string> error; // what is wrong with the draft, shown below
    Color dangerColor;
    bool m_editing = false; // the draft is the text, since the focus came
    bool m_edited = false;  // the draft is no longer the number as it was shown
    int m_unitW = 0;

    NumberFieldNode(Modifier m,
                    State<std::string> draft,
                    State<std::string> error_,
                    std::function<double()> current_,
                    std::function<void(double)> onChange_,
                    NumberFieldOptions o)
        : TextFieldNode(std::move(m), std::move(draft)), current(std::move(current_)),
          onChange(std::move(onChange_)), options(std::move(o)), error(std::move(error_)),
          dangerColor(currentTheme().danger) {}

    void applyConfig(const Node& src) override {
        TextFieldNode::applyConfig(src);
        const auto& o = static_cast<const NumberFieldNode&>(src);
        current = o.current;
        onChange = o.onChange;
        options = o.options;
        error = o.error;
        dangerColor = o.dangerColor;
    }

    std::string shown() const { return detail::formatNumber(current(), options.decimals); }

    Size measure(const Constraints& c, Composer& comp) override {
        m_unitW = options.unit.empty() ? 0 : comp.measureText(options.unit, font).w + kPadH;
        Size r = TextFieldNode::measure(c, comp);
        if (!mod.size_ || mod.size_->w < 0) { // room for the unit
            r.w = c.clampW(r.w + m_unitW);
            measuredSize = r;
        }
        return r;
    }

    void onFocus(Composer& comp, int x, int y) override {
        begin();
        TextFieldNode::onFocus(comp, x, y);
    }

    void onBlur(Composer&) override {
        m_editing = false;
        if (!error.value().empty()) error = std::string();
    }

    bool handleTextInput(std::string_view text) override {
        begin();
        if (!TextFieldNode::handleTextInput(text)) return false;
        m_edited = true;
        take();
        return true;
    }

    bool handleKeyDown(const KeyEvent& e, Composer& comp) override {
        begin();
        if (e.key == Key::Up || e.key == Key::Down) {
            const double from = detail::parseNumber(value.value()).value_or(current());
            double v = from + (e.key == Key::Up ? options.step : -options.step);
            v = std::clamp(v, options.min, options.max);
            value = detail::formatNumber(v, options.decimals);
            caret = static_cast<int>(value.value().size());
            selAnchor = -1;
            m_edited = true;
            take();
            return true;
        }
        if (e.key == Key::Enter) {
            if (m_edited && take()) {
                value = shown();
            }
            caret = static_cast<int>(value.value().size());
            selAnchor = -1;
            return true;
        }
        const std::string before = value.value();
        if (!TextFieldNode::handleKeyDown(e, comp)) return false;
        if (value.value() != before) { // not when only the caret moved
            m_edited = true;
            take();
        }
        return true;
    }

    void draw(Canvas& cv) override {
        const bool bad = focused && !error.value().empty();
        if (focused) {
            TextFieldNode::draw(cv);
        } else { // the value itself, not a draft
            const Rect content = innerBounds();
            cv.fillRoundedRect(bounds, 4.f, bg);
            cv.pushClip(Rect{content.x, content.y, std::max(0, content.w - m_unitW), content.h});
            cv.drawText(shown(), font, textColor, content.x + kPadH, content.y + kPadV);
            cv.popClip();
            cv.strokeRoundedRect(bounds, 4.f, 1.f, borderColor);
        }
        if (bad) cv.strokeRoundedRect(bounds, 4.f, 1.5f, dangerColor);
        if (m_unitW > 0) {
            const Rect content = innerBounds();
            const Size s = cv.measureText(options.unit, font);
            const int x = bounds.x + bounds.w - mod.padRight() - kPadH - s.w;
            cv.fillRect(Rect{x - kPadH, content.y + 1, s.w + kPadH * 2 - 1, content.h - 2}, bg);
            cv.drawText(options.unit, font, currentTheme().textSecondary, x, content.y + kPadV);
        }
    }

private:
    // The first edit since the focus came starts from the value.
    void begin() {
        if (m_editing) return;
        m_editing = true;
        m_edited = false;
        value = shown();
        if (!error.value().empty()) error = std::string();
    }
    // Writes the draft when it is a number in the range; true then.
    bool take() {
        const std::string wrong = detail::numberError(value.value(), options);
        if (wrong != error.value()) error = wrong;
        if (!wrong.empty()) return false;
        const double v = *detail::parseNumber(value.value());
        if (v != current() && onChange) onChange(v);
        return true;
    }
};

namespace detail {

inline Element numberField(std::function<double()> current,
                           std::function<void(double)> onChange,
                           NumberFieldOptions options,
                           Modifier m) {
    return Element(std::function<Element()>([current = std::move(current),
                                             onChange = std::move(onChange),
                                             options = std::move(options),
                                             m = std::move(m)]() -> Element {
        auto draft = watch(std::string());
        auto error = watch(std::string());
        const Theme& t = currentTheme();
        Element field(
            std::make_unique<NumberFieldNode>(m, draft, error, current, onChange, options));
        // The same places with or without an error, so the field keeps its focus.
        return Column(std::move(field),
                      error.value().empty() ? Element::none()
                                          : Text(error.value(),
                                                 {.font = t.captionFont, .color = t.danger}));
    }));
}

} // namespace detail

// A number with its unit and range. Typing writes the value once the text is a
// number in the range; until then the field shows what is wrong below it.
// Up and Down step it, within the range. The value can be kept in a State:
//
//   NumberField(rate, {.unit = "°/s", .min = 1, .max = 10, .step = 0.5})
//
// or with the app, which is told about each change:
//
//   NumberField(sim.gain(), [](double g) { sim.send(SetGain{g}); }, {.decimals = 3})
inline Element NumberField(State<double> value, NumberFieldOptions options = {}, Modifier m = {}) {
    return detail::numberField([value] { return value.value(); },
                               [value](double v) { value = v; },
                               std::move(options),
                               std::move(m));
}
inline Element NumberField(double value,
                           std::function<void(double)> onChange,
                           NumberFieldOptions options = {},
                           Modifier m = {}) {
    return detail::numberField([value] { return value; },
                               std::move(onChange),
                               std::move(options),
                               std::move(m));
}

template <std::same_as<Modifier> M>
inline Element NumberField(State<double> value, M m) {
    return NumberField(std::move(value), NumberFieldOptions{}, std::move(m));
}
template <std::same_as<Modifier> M>
inline Element NumberField(double value, std::function<void(double)> onChange, M m) {
    return NumberField(value, std::move(onChange), NumberFieldOptions{}, std::move(m));
}

} // namespace v1
} // namespace miune
