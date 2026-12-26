// Miune — what laying out a text gave, kept so that a text which is measured or
// drawn again is not laid out again.
//
// Internal to the Vulkan backend; not installed, not part of the public API.
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "miune/core/canvas.hpp"

namespace miune {
inline namespace v1 {
namespace detail {

// Keeps what was used last, in two halves: when the newer one is full it
// becomes the older one, and what the older one still held is forgotten.
template <typename Result> class TextCache {
  public:
    // Bytes of text in a half. A text counts for a little more than its length,
    // so that many short ones have a limit too.
    static constexpr std::size_t kHalf = 256 * 1024;
    static constexpr std::size_t kPerText = 32;

    // The result for `text` in `font`, from make() if it is not kept. It is valid
    // until the next call.
    template <typename Make>
    const Result &at(std::string_view text, const Font &font, Make &&make) {
        const View wanted{text, font.family, font.size, font.weight};
        if (const auto found = m_newer.find(wanted); found != m_newer.end()) {
            return found->second;
        }
        const auto older = m_older.find(wanted);
        if (older == m_older.end()) {
            Result made = make();
            makeRoom(text.size());
            return m_newer.emplace(Key{std::string(text), font}, std::move(made)).first->second;
        }
        auto kept = m_older.extract(older);
        makeRoom(text.size());
        return m_newer.insert(std::move(kept)).position->second;
    }

  private:
    struct View {
        std::string_view text;
        std::string_view family;
        float size = 0.f;
        FontWeight weight{};
        bool operator==(const View &) const = default;
    };
    struct Key {
        std::string text;
        Font font;
        View view() const { return {text, font.family, font.size, font.weight}; }
    };
    struct Hash {
        using is_transparent = void;
        std::size_t operator()(const View &view) const {
            std::size_t hash = std::hash<std::string_view>{}(view.text);
            const auto mix = [&hash](std::size_t part) { hash = hash * 31 + part; };
            mix(std::hash<std::string_view>{}(view.family));
            mix(std::hash<float>{}(view.size));
            mix(static_cast<std::size_t>(view.weight));
            return hash;
        }
        std::size_t operator()(const Key &key) const { return (*this)(key.view()); }
    };
    struct Equal {
        using is_transparent = void;
        static View view(const Key &key) { return key.view(); }
        static View view(const View &key) { return key; }
        bool operator()(const auto &left, const auto &right) const {
            return view(left) == view(right);
        }
    };
    using Half = std::unordered_map<Key, Result, Hash, Equal>;

    void makeRoom(std::size_t length) {
        if (m_newerBytes + length + kPerText > kHalf) {
            m_older = std::exchange(m_newer, {});
            m_newerBytes = 0;
        }
        m_newerBytes += length + kPerText;
    }

    Half m_newer;
    Half m_older;
    std::size_t m_newerBytes = 0;
};

} // namespace detail
} // namespace v1
} // namespace miune
