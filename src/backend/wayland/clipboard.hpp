// Miune — the clipboard of a Wayland desktop. A program that copies keeps the text and
// writes it into a pipe for each one that pastes.
//
// Internal; not installed, not part of the public API.
#pragma once

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <unistd.h>
#include <wayland-client.h>

#include <array>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <ctime>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "keyboard.hpp"
#include "miune/core/clipboard.hpp"

namespace miune {
inline namespace v1 {
namespace detail {

class WaylandClipboard : public Clipboard {
public:
    void setDisplay(wl_display* display) { m_display = display; }
    // The two come in any order.
    void setSeat(wl_seat* seat) {
        m_seat = seat;
        listen();
    }
    void setManager(wl_data_device_manager* manager) {
        m_manager.reset(manager);
        listen();
    }
    // A program may only copy in answer to a key or a click.
    void inputCame(std::uint32_t serial) { m_serial = serial; }

    void close() {
        m_source.reset();
        m_selection = {};
        m_offers.clear();
        m_device.reset();
        m_manager.reset();
    }

    void write(std::string text) override {
        if (!m_device) {
            return;
        }
        m_copied = std::move(text);
        m_source.reset(wl_data_device_manager_create_data_source(m_manager.get()));
        static constexpr wl_data_source_listener kSource = {
            .target = [](void*, wl_data_source*, const char*) {},
            .send = [](void* data, wl_data_source*, const char*,
                       std::int32_t file) { static_cast<WaylandClipboard*>(data)->send(file); },
            // Another program copied something.
            .cancelled =
                [](void* data, wl_data_source* source) {
                    auto& self = *static_cast<WaylandClipboard*>(data);
                    if (self.m_source.get() == source) {
                        self.m_source.reset();
                    }
                },
            .dnd_drop_performed = [](void*, wl_data_source*) {},
            .dnd_finished = [](void*, wl_data_source*) {},
            .action = [](void*, wl_data_source*, std::uint32_t) {},
        };
        wl_data_source_add_listener(m_source.get(), &kSource, this);
        for (const char* type : kTextTypes) {
            wl_data_source_offer(m_source.get(), type);
        }
        wl_data_device_set_selection(m_device.get(), m_source.get(), m_serial);
        wl_display_flush(m_display);
    }

    std::string read() override {
        if (m_source) {
            return m_copied;   // this window would have to write while it reads
        }
        std::array<int, 2> pipe{};
        if (!m_selection.offer || m_selection.type == kNoText ||
            pipe2(pipe.data(), O_CLOEXEC | O_NONBLOCK) != 0) {
            return {};
        }
        wl_data_offer_receive(m_selection.offer.get(), kTextTypes[m_selection.type], pipe[1]);
        wl_display_flush(m_display);
        ::close(pipe[1]);
        std::string text;
        std::array<char, 4096> part{};
        while (waitFor(pipe[0], POLLIN)) {
            const ssize_t count = ::read(pipe[0], part.data(), part.size());
            if (count > 0) {
                text.append(part.data(), static_cast<std::size_t>(count));
            } else if (count == 0 || (errno != EINTR && errno != EAGAIN)) {
                break;
            }
        }
        ::close(pipe[0]);
        return text;
    }

private:
    // Best first. The older programs of X11 know the second.
    static constexpr std::array<const char*, 3> kTextTypes = {"text/plain;charset=utf-8",
                                                              "UTF8_STRING", "text/plain"};
    static constexpr std::size_t kNoText = kTextTypes.size();

    // What another program copied, or drags over the window.
    struct Offer {
        std::unique_ptr<wl_data_offer, Releases<wl_data_offer_destroy>> offer;
        std::size_t type = kNoText;   // the best one it has
    };

    // The other program has a second for each part of the text; the window waits meanwhile.
    static bool waitFor(int file, short what) {
        pollfd source{.fd = file, .events = what, .revents = 0};
        int found = 0;
        do {
            found = poll(&source, 1, 1000);
        } while (found < 0 && errno == EINTR);
        return found > 0;
    }

    void listen() {
        if (m_device || !m_seat || !m_manager) {
            return;
        }
        m_device.reset(wl_data_device_manager_get_data_device(m_manager.get(), m_seat));
        static constexpr auto self = [](void* data) -> WaylandClipboard& {
            return *static_cast<WaylandClipboard*>(data);
        };
        static constexpr wl_data_device_listener kDevice = {
            .data_offer = [](void* data, wl_data_device*,
                             wl_data_offer* offer) { self(data).add(offer); },
            .enter = [](void*, wl_data_device*, std::uint32_t, wl_surface*, wl_fixed_t, wl_fixed_t,
                        wl_data_offer*) {},
            .leave = [](void* data, wl_data_device*) { self(data).m_offers.clear(); },
            .motion = [](void*, wl_data_device*, std::uint32_t, wl_fixed_t, wl_fixed_t) {},
            .drop = [](void* data, wl_data_device*) { self(data).m_offers.clear(); },
            .selection = [](void* data, wl_data_device*,
                            wl_data_offer* offer) { self(data).select(offer); },
        };
        wl_data_device_add_listener(m_device.get(), &kDevice, this);
    }

    void add(wl_data_offer* offer) {
        static constexpr wl_data_offer_listener kOffer = {
            .offer =
                [](void* data, wl_data_offer* from, const char* type) {
                    for (Offer& known : static_cast<WaylandClipboard*>(data)->m_offers) {
                        for (std::size_t i = 0; known.offer.get() == from && i < known.type; ++i) {
                            if (std::string_view(type) == kTextTypes[i]) {
                                known.type = i;
                            }
                        }
                    }
                },
            .source_actions = [](void*, wl_data_offer*, std::uint32_t) {},
            .action = [](void*, wl_data_offer*, std::uint32_t) {},
        };
        Offer added;
        added.offer.reset(offer);
        m_offers.push_back(std::move(added));
        wl_data_offer_add_listener(offer, &kOffer, this);
    }

    void select(wl_data_offer* offer) {
        m_selection = {};
        for (auto it = m_offers.begin(); it != m_offers.end(); ++it) {
            if (it->offer.get() == offer) {
                m_selection = std::move(*it);
                m_offers.erase(it);
                return;
            }
        }
    }

    void send(int file) const {
        fcntl(file, F_SETFL, fcntl(file, F_GETFL) | O_NONBLOCK);
        // The other program may go away before it has read everything. That would end this one.
        sigset_t pipe;
        sigset_t before;
        sigemptyset(&pipe);
        sigaddset(&pipe, SIGPIPE);
        pthread_sigmask(SIG_BLOCK, &pipe, &before);
        std::string_view left = m_copied;
        while (!left.empty() && waitFor(file, POLLOUT)) {
            const ssize_t count = ::write(file, left.data(), left.size());
            if (count > 0) {
                left.remove_prefix(static_cast<std::size_t>(count));
            } else if (errno == EPIPE) {
                const timespec now{};
                sigtimedwait(&pipe, nullptr, &now);   // takes the signal back
                break;
            } else if (errno != EINTR && errno != EAGAIN) {
                break;
            }
        }
        pthread_sigmask(SIG_SETMASK, &before, nullptr);
        ::close(file);
    }

    wl_display* m_display = nullptr;
    wl_seat* m_seat = nullptr;
    std::uint32_t m_serial = 0;
    std::unique_ptr<wl_data_device_manager, Releases<wl_data_device_manager_destroy>> m_manager;
    std::unique_ptr<wl_data_device, Releases<wl_data_device_destroy>> m_device;
    std::vector<Offer> m_offers;   // that are not known to be the clipboard
    Offer m_selection;
    std::unique_ptr<wl_data_source, Releases<wl_data_source_destroy>> m_source;
    std::string m_copied;
};

} // namespace detail
} // namespace v1
} // namespace miune
