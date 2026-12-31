// Miune — copy and paste. Ctrl+C, Ctrl+X and Ctrl+V work in every text field; an
// app copies a text of its own with
//
//   Button("Copy position", [position] { copyToClipboard(position); })
//
// A window uses the clipboard of the system. A test without one has a clipboard in
// memory, so it leaves what the user copied alone.
#pragma once

#include <atomic>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace miune {
inline namespace v1 {

namespace detail {

class Clipboard {
public:
    virtual ~Clipboard() = default;
    virtual void write(std::string text) = 0;
    virtual std::string read() = 0;   // empty when it holds no text
};

class MemoryClipboard : public Clipboard {
public:
    void write(std::string text) override { m_text = std::move(text); }
    std::string read() override { return m_text; }

private:
    std::string m_text;
};

inline thread_local Clipboard* tlsClipboard = nullptr;   // of the window that runs here
inline std::atomic<int> windowsWithClipboard = 0;

// For as long as the window runs, on its thread.
class UseClipboard {
public:
    explicit UseClipboard(Clipboard& clipboard)
        : m_before(std::exchange(tlsClipboard, &clipboard)) {
        ++windowsWithClipboard;
    }
    ~UseClipboard() {
        tlsClipboard = m_before;
        --windowsWithClipboard;
    }
    UseClipboard(const UseClipboard&) = delete;
    UseClipboard& operator=(const UseClipboard&) = delete;

private:
    Clipboard* m_before;
};

inline Clipboard& currentClipboard() {
    if (tlsClipboard) {
        return *tlsClipboard;
    }
    if (windowsWithClipboard > 0) {
        throw std::logic_error("miune: the clipboard works only on the UI thread. From another "
                               "one, write app.post([text] { copyToClipboard(text); }).");
    }
    static thread_local MemoryClipboard inMemory;
    return inMemory;
}

// The length of the UTF-8 character that `text` starts with; 0 when it starts with none.
constexpr std::size_t utf8Length(std::string_view text) {
    const auto byte = [text](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    const unsigned first = byte(0);
    const std::size_t length = first < 0x80                    ? 1
                               : first >= 0xC2 && first < 0xE0 ? 2
                               : first >= 0xE0 && first < 0xF0 ? 3
                               : first >= 0xF0 && first < 0xF5 ? 4
                                                               : 0;
    if (length > text.size()) {
        return 0;
    }
    for (std::size_t i = 1; i < length; ++i) {
        if ((byte(i) & 0xC0) != 0x80) {
            return 0;
        }
    }
    return length;
}
static_assert(utf8Length("a") == 1 && utf8Length("\xC4\x85") == 2 && utf8Length("\xE2\x82\xAC") == 3);
static_assert(utf8Length("\xC4") == 0 && utf8Length("\x85") == 0 && utf8Length("\xE2\x82z") == 0);

// The text without the characters that a field can't show. Each kind of line end
// becomes '\n' or, in a field of one line, a space; there, those at the end go.
inline std::string pastedText(std::string_view text, bool oneLine) {
    std::string clean;
    clean.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        char ch = text[i];
        const std::size_t length = utf8Length(text.substr(i));
        if (length != 1) {
            clean.append(text, i, length);
            i += length > 0 ? length - 1 : 0;
            continue;
        }
        if (ch == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                continue;
            }
            ch = '\n';
        }
        const bool control = static_cast<unsigned char>(ch) < 0x20 || ch == 0x7F;
        if (!control || ch == '\n' || ch == '\t') {
            clean.push_back(ch);
        }
    }
    if (oneLine) {
        clean.erase(clean.find_last_not_of('\n') + 1);
        for (char& ch : clean) {
            if (ch == '\n' || ch == '\t') {
                ch = ' ';
            }
        }
    }
    return clean;
}

} // namespace detail

// Puts a text on the clipboard, for this and other programs. On the UI thread, such as
// in the action of a button.
inline void copyToClipboard(std::string_view text) {
    detail::currentClipboard().write(std::string(text));
}

// The text on the clipboard; empty when there is none, such as with a picture on it.
[[nodiscard]] inline std::string clipboardText() {
    return detail::pastedText(detail::currentClipboard().read(), false);
}

} // namespace v1
} // namespace miune
