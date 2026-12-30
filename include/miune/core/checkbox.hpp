// Miune — Checkbox: a box with a check mark, and its label beside it.
#pragma once

#include <concepts>
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "miune/core/composer.hpp"
#include "miune/core/element.hpp"
#include "miune/core/layout.hpp"
#include "miune/core/modifier.hpp"
#include "miune/core/node.hpp"
#include "miune/core/state.hpp"
#include "miune/core/stroke.hpp"
#include "miune/core/theme.hpp"
#include "miune/core/widgets.hpp"

namespace miune {
inline namespace v1 {

struct CheckboxOptions {
    bool enabled = true; // false: dimmed, and clicks do nothing
};

// ---------------------------------------------------------------------------
// CheckboxNode — the box and the label, one element: a click on either, or
// Space while it has focus, toggles it.
// ---------------------------------------------------------------------------
struct CheckboxNode : Node {
    static constexpr int kBox = 18;
    static constexpr float kRadius = 4.f;
    static constexpr int kGap = 8;
    static constexpr int kRing = 3; // from the box to the focus ring

    std::string label;
    bool checked = false;
    bool enabled = true;
    Theme theme;

    CheckboxNode(Modifier m, std::string label_, bool checked_, bool enabled_, Theme t)
        : Node(NodeKind::Checkbox, std::move(m)), label(std::move(label_)), checked(checked_),
          enabled(enabled_), theme(std::move(t)) {}

    void applyConfig(const Node& src) override {
        Node::applyConfig(src);
        const auto& o = static_cast<const CheckboxNode&>(src);
        label = o.label;
        checked = o.checked;
        enabled = o.enabled;
        theme = o.theme;
    }

    Size measure(const Constraints& c, Composer& comp) override {
        const Size t = label.empty() ? Size{0, 0} : comp.measureText(label, theme.bodyFont);
        Size r = measureWithModifier(mod, c, [&](const Constraints&) {
            return Size{kBox + (label.empty() ? 0 : kGap + t.w), std::max(kBox, t.h) + 4};
        });
        measuredSize = r;
        return r;
    }

    bool isEnabled() const override { return enabled; }

    void place(int x, int y) override { bounds = {x, y, measuredSize.w, measuredSize.h}; }

    Rect boxRect() const {
        const Rect inner = innerBounds();
        return {inner.x, inner.y + (inner.h - kBox) / 2, kBox, kBox};
    }

    std::optional<FocusRing> focusRing() const override {
        return FocusRing{boxRect().outset(kRing), kRadius + 2.f};
    }

    void draw(Canvas& cv) override {
        const auto dim = [this](Color c) {
            return enabled ? c : c.withAlpha(static_cast<uint8_t>(c.a * 45 / 100));
        };
        const Rect inner = innerBounds();
        const Rect box = boxRect();
        if (checked) {
            Color fill = theme.primary;
            if (enabled && pressed)
                fill = darken(fill, 0.18f);
            else if (enabled && hovered)
                fill = lighten(fill, 0.07f);
            cv.fillRoundedRect(box, kRadius, dim(fill));
            const auto at = [&box](float fx, float fy) {
                return Point{static_cast<float>(box.x) + fx * kBox,
                             static_cast<float>(box.y) + fy * kBox};
            };
            cv.drawPolyline({at(0.24f, 0.52f), at(0.43f, 0.70f), at(0.77f, 0.32f)},
                            dim(theme.onPrimary),
                            {.width = 2.f, .join = StrokeJoin::Round, .cap = StrokeCap::Round});
        } else {
            cv.fillRoundedRect(box, kRadius, dim(theme.surface));
            const Color edge =
                enabled && (hovered || pressed) ? theme.primary : theme.textSecondary;
            cv.strokeRoundedRect(box, kRadius, 1.5f, dim(edge));
        }
        if (label.empty()) return;
        const Size t = cv.measureText(label, theme.bodyFont);
        cv.drawText(label,
                    theme.bodyFont,
                    dim(theme.text),
                    box.right() + kGap,
                    inner.y + (inner.h - t.h) / 2);
    }
};

// A box to tick, with its label: a click on either, or Space, toggles it. For
// options to include, such as which runs to show.
//
//   Checkbox(showModel, "Show model")
//   Checkbox(run.shown, run.name, [id](bool on) { sim.send(ShowRun{id, on}); })
//   Checkbox(smoothing, "Smoothing", {.enabled = hasData})
inline Element Checkbox(bool checked,
                        std::string_view label,
                        std::function<void(bool)> onChange,
                        CheckboxOptions options = {},
                        Modifier m = {}) {
    if (options.enabled && onChange)
        m.clickable([onChange = std::move(onChange), checked] { onChange(!checked); });
    return Element(std::make_unique<CheckboxNode>(std::move(m),
                                                  std::string(label),
                                                  checked,
                                                  options.enabled,
                                                  currentTheme()));
}
inline Element Checkbox(State<bool> checked,
                        std::string_view label,
                        CheckboxOptions options = {},
                        Modifier m = {}) {
    return Checkbox(
        checked.value(),
        label,
        // The value at the click, not the one shown: two clicks can come before the next frame.
        [checked](bool) { checked = !checked.value(); },
        options,
        std::move(m));
}

template <std::same_as<Modifier> M>
inline Element Checkbox(State<bool> checked, std::string_view label, M m) {
    return Checkbox(std::move(checked), label, CheckboxOptions{}, std::move(m));
}
template <std::same_as<Modifier> M>
inline Element Checkbox(bool checked, std::string_view label, std::function<void(bool)> onChange,
                        M m) {
    return Checkbox(checked, label, std::move(onChange), CheckboxOptions{}, std::move(m));
}

} // namespace v1
} // namespace miune
