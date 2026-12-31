// Miune — a Wayland compositor for tests, inside of the test program: it shows
// the window to nobody, keeps its pixels, and moves a mouse and types on a
// keyboard that do not exist. The user's own desktop takes no part.
#pragma once

#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-server.h>
#include <xkbcommon/xkbcommon.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <future>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "miune/core/canvas.hpp"
#include "fractional-scale-v1-server-protocol.h"
#include "viewporter-server-protocol.h"
#include "xdg-shell-server-protocol.h"

namespace miune_test {

class Compositor {
public:
    // `layout` is the keyboard's, such as "us" or "pl". Programs started or
    // windows opened after this find the compositor in the environment.
    explicit Compositor(const std::string& layout) {
        std::string folder =
            (std::filesystem::temp_directory_path() / "miune-wayland-XXXXXX").string();
        if (!mkdtemp(folder.data())) throw std::runtime_error("no folder for the socket");
        m_folder = folder;
        setenv("XDG_RUNTIME_DIR", folder.c_str(), 1);

        m_display = wl_display_create();
        const char* socket = wl_display_add_socket_auto(m_display);
        if (!socket) throw std::runtime_error("no socket");
        setenv("WAYLAND_DISPLAY", socket, 1);
        makeKeymap(layout);

        wl_display_init_shm(m_display);
        offer<&wl_compositor_interface, compositorRequests>(4);
        offer<&wl_subcompositor_interface, subcompositorRequests>(1);
        offer<&xdg_wm_base_interface, shellRequests>(2);
        offer<&wl_seat_interface, seatRequests>(8);
        offer<&wl_data_device_manager_interface, clipboardRequests>(3);
        offer<&wp_viewporter_interface, viewporterRequests>(1);
        offer<&wp_fractional_scale_manager_v1_interface, scaleRequests>(1);

        m_wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        m_wakeSource = wl_event_loop_add_fd(
            wl_display_get_event_loop(m_display), m_wake, WL_EVENT_READABLE,
            [](int file, std::uint32_t, void* data) {
                std::uint64_t count = 0;
                (void)!read(file, &count, sizeof(count));
                static_cast<Compositor*>(data)->runTasks();
                return 0;
            },
            this);
        m_thread = std::thread([this] { wl_display_run(m_display); });
    }

    ~Compositor() {
        call([this] { wl_display_terminate(m_display); });
        m_thread.join();
        wl_event_source_remove(m_wakeSource);
        wl_display_destroy_clients(m_display);
        wl_display_destroy(m_display);
        close(m_wake);
        close(m_keymapFile);
        xkb_state_unref(m_keys);
        xkb_keymap_unref(m_keymap);
        std::filesystem::remove_all(m_folder);
    }

    Compositor(const Compositor&) = delete;
    Compositor& operator=(const Compositor&) = delete;

    // ---- the mouse, in the window's DIPs --------------------------------------
    void enter(double x, double y) {
        call([=, this] {
            wl_pointer_send_enter(m_pointer, ++m_serial, m_window->resource,
                                  wl_fixed_from_double(x), wl_fixed_from_double(y));
            wl_pointer_send_frame(m_pointer);
        });
    }
    void leave() {
        call([this] {
            wl_pointer_send_leave(m_pointer, ++m_serial, m_window->resource);
            wl_pointer_send_frame(m_pointer);
        });
    }
    void moveTo(double x, double y) {
        call([=, this] {
            wl_pointer_send_motion(m_pointer, ++m_time, wl_fixed_from_double(x),
                                   wl_fixed_from_double(y));
            wl_pointer_send_frame(m_pointer);
        });
    }
    void button(std::uint32_t code, bool pressed) {
        call([=, this] {
            wl_pointer_send_button(m_pointer, ++m_serial, ++m_time, code,
                                   pressed ? WL_POINTER_BUTTON_STATE_PRESSED
                                           : WL_POINTER_BUTTON_STATE_RELEASED);
            wl_pointer_send_frame(m_pointer);
        });
    }
    void click(std::uint32_t code = BTN_LEFT) {
        button(code, true);
        button(code, false);
    }
    // A wheel, towards the user; also in parts of a notch.
    void turnWheel(double notches) {
        call([=, this] {
            wl_pointer_send_axis_source(m_pointer, WL_POINTER_AXIS_SOURCE_WHEEL);
            wl_pointer_send_axis_value120(m_pointer, WL_POINTER_AXIS_VERTICAL_SCROLL,
                                          static_cast<int>(notches * 120));
            wl_pointer_send_axis(m_pointer, ++m_time, WL_POINTER_AXIS_VERTICAL_SCROLL,
                                 wl_fixed_from_double(notches * 15));
            wl_pointer_send_frame(m_pointer);
        });
    }
    // Two fingers on a touchpad, in DIPs.
    void swipe(double down) {
        call([=, this] {
            wl_pointer_send_axis_source(m_pointer, WL_POINTER_AXIS_SOURCE_FINGER);
            wl_pointer_send_axis(m_pointer, ++m_time, WL_POINTER_AXIS_VERTICAL_SCROLL,
                                 wl_fixed_from_double(down));
            wl_pointer_send_frame(m_pointer);
        });
    }

    // ---- the keyboard; codes as in linux/input-event-codes.h ------------------
    void press(std::uint32_t code) { key(code, true); }
    void release(std::uint32_t code) { key(code, false); }
    void type(std::uint32_t code) {
        press(code);
        release(code);
    }

    // ---- the clipboard ----------------------------------------------------------
    // Another program copies a text; `types` are the forms it has it in.
    void copyElsewhere(std::string text, std::vector<std::string> types) {
        call([&] {
            if (m_copied) {
                wl_data_source_send_cancelled(std::exchange(m_copied, nullptr));
            }
            m_textElsewhere = std::move(text);
            static const struct wl_data_offer_interface requests = {
                .accept = ignore,
                .receive =
                    [](wl_client*, wl_resource* from, const char* type, std::int32_t file) {
                        Compositor& compositor = self(from);
                        compositor.m_askedFor = type;
                        const std::string& elsewhere = compositor.m_textElsewhere;
                        (void)!write(file, elsewhere.data(), elsewhere.size());
                        close(file);
                    },
                .destroy = destroy,
                .finish = ignore,
                .set_actions = ignore,
            };
            wl_resource* made = add(wl_resource_get_client(m_dataDevice), &wl_data_offer_interface,
                                    versionOf(m_dataDevice), 0, &requests, this);
            wl_data_device_send_data_offer(m_dataDevice, made);
            for (const std::string& type : types) {
                wl_data_offer_send_offer(made, type.c_str());
            }
            wl_data_device_send_selection(m_dataDevice, made);
        });
    }
    // The form in which the window asked for that text.
    std::string askedFor() {
        std::string type;
        call([&] { type = m_askedFor; });
        return type;
    }
    // What the window copied, as another program gets it. That one reads only the first
    // `most` bytes, then goes away.
    std::string copiedByWindow(std::size_t most = std::string::npos) {
        std::array<int, 2> pipe{-1, -1};
        call([&] {
            if (m_copied && pipe2(pipe.data(), O_CLOEXEC) == 0) {
                wl_data_source_send_send(m_copied, "text/plain;charset=utf-8", pipe[1]);
                wl_display_flush_clients(m_display);
                close(pipe[1]);
            }
        });
        std::string text;
        std::array<char, 1024> part{};
        pollfd source{.fd = pipe[0], .events = POLLIN, .revents = 0};
        while (pipe[0] >= 0 && text.size() < most && poll(&source, 1, 5000) > 0) {
            const ssize_t count = read(pipe[0], part.data(), part.size());
            if (count <= 0) break;
            text.append(part.data(), static_cast<std::size_t>(count));
        }
        if (pipe[0] >= 0) close(pipe[0]);
        return text;
    }

    // ---- the window -----------------------------------------------------------
    void resize(int width, int height) {
        call([=, this] { configure(width, height); });
    }
    // Of the screen the window is on.
    void setScale(double scale) {
        call([=, this] {
            wp_fractional_scale_v1_send_preferred_scale(m_scale,
                                                        static_cast<std::uint32_t>(scale * 120));
        });
    }
    // The size the window asks to be shown in, whatever its pixels.
    std::pair<int, int> shownSize() {
        std::pair<int, int> size;
        call([&] { size = m_shownSize; });
        return size;
    }
    void askToClose() {
        call([this] { xdg_toplevel_send_close(m_toplevel); });
    }
    // A hidden window is told of no more frames, as when another covers it.
    void hide(bool hidden) {
        call([=, this] {
            m_hidden = hidden;
            if (!hidden && m_window) sendFrames(*m_window);
        });
    }
    struct Picture {
        int width = 0;
        int height = 0;
        int count = 0; // of the pictures so far
        std::vector<std::uint32_t> pixels;
        miune::Color at(int x, int y) const {
            if (x >= width || y >= height) return {0, 0, 0, 0};
            const std::uint32_t pixel = pixels[static_cast<std::size_t>(y) * width + x];
            return {static_cast<std::uint8_t>(pixel >> 16), static_cast<std::uint8_t>(pixel >> 8),
                    static_cast<std::uint8_t>(pixel), 255};
        }
    };
    Picture picture() {
        std::lock_guard lock(m_pictureMutex);
        return m_picture;
    }
    std::string title() {
        std::string text;
        call([&] { text = m_title; });
        return text;
    }
    bool hasWindow() {
        bool open = false;
        call([&] { open = m_toplevel != nullptr; });
        return open;
    }
    int cursorChanges() const { return m_cursorChanges; }

private:
    struct Surface {
        Compositor* compositor = nullptr;
        wl_resource* resource = nullptr;
        wl_resource* buffer = nullptr;
        std::vector<wl_resource*> frames;
    };

    // ---- what the program asks for ----------------------------------------------

    static Compositor& self(wl_resource* resource) {
        return *static_cast<Compositor*>(wl_resource_get_user_data(resource));
    }
    static Surface& surfaceOf(wl_resource* resource) {
        return *static_cast<Surface*>(wl_resource_get_user_data(resource));
    }
    static void destroy(wl_client*, wl_resource* resource) { wl_resource_destroy(resource); }
    template <typename... Arguments> static void ignore(wl_client*, wl_resource*, Arguments...) {}

    template <const wl_interface* type, auto requests> void offer(int version) {
        wl_global_create(m_display, type, version, this,
                         [](wl_client* client, void* data, std::uint32_t bound, std::uint32_t id) {
                             wl_resource* made = add(client, type, bound, id, requests(), data);
                             if (type == &wl_seat_interface)
                                 wl_seat_send_capabilities(made, WL_SEAT_CAPABILITY_POINTER |
                                                                     WL_SEAT_CAPABILITY_KEYBOARD);
                         });
    }
    static wl_resource* add(wl_client* client, const wl_interface* type, std::uint32_t version,
                            std::uint32_t id, const void* requests, void* data,
                            wl_resource_destroy_func_t destroyed = nullptr) {
        wl_resource* made = wl_resource_create(client, type, static_cast<int>(version), id);
        wl_resource_set_implementation(made, requests, data, destroyed);
        return made;
    }
    static std::uint32_t versionOf(wl_resource* resource) {
        return static_cast<std::uint32_t>(wl_resource_get_version(resource));
    }

    static const void* compositorRequests() {
        static const struct wl_compositor_interface requests = {
            .create_surface =
                [](wl_client* client, wl_resource* from, std::uint32_t id) {
                    auto* surface = new Surface{.compositor = &self(from)};
                    surface->resource = add(client, &wl_surface_interface, versionOf(from), id,
                                            surfaceRequests(), surface, [](wl_resource* gone) {
                                                Surface* old = &surfaceOf(gone);
                                                if (old->compositor->m_window == old)
                                                    old->compositor->m_window = nullptr;
                                                delete old;
                                            });
                },
            .create_region =
                [](wl_client* client, wl_resource* from, std::uint32_t id) {
                    static const struct wl_region_interface region = {
                        .destroy = destroy, .add = ignore, .subtract = ignore};
                    add(client, &wl_region_interface, versionOf(from), id, &region, nullptr);
                },
        };
        return &requests;
    }

    static const void* surfaceRequests() {
        static const struct wl_surface_interface requests = {
            .destroy = destroy,
            .attach = [](wl_client*, wl_resource* surface, wl_resource* buffer, std::int32_t,
                         std::int32_t) { surfaceOf(surface).buffer = buffer; },
            .damage = ignore,
            .frame =
                [](wl_client* client, wl_resource* surface, std::uint32_t id) {
                    surfaceOf(surface).frames.push_back(
                        add(client, &wl_callback_interface, 1, id, nullptr, nullptr));
                },
            .set_opaque_region = ignore,
            .set_input_region = ignore,
            .commit = [](wl_client*, wl_resource* surface) { committed(surfaceOf(surface)); },
            .set_buffer_transform = ignore,
            .set_buffer_scale = ignore,
            .damage_buffer = ignore,
            .offset = ignore,
        };
        return &requests;
    }

    static const void* subcompositorRequests() {
        static const struct wl_subcompositor_interface requests = {
            .destroy = destroy,
            .get_subsurface =
                [](wl_client* client, wl_resource*, std::uint32_t id, wl_resource*, wl_resource*) {
                    static const struct wl_subsurface_interface subsurface = {.destroy = destroy,
                                                                              .set_position =
                                                                                  ignore,
                                                                              .place_above = ignore,
                                                                              .place_below = ignore,
                                                                              .set_sync = ignore,
                                                                              .set_desync = ignore};
                    add(client, &wl_subsurface_interface, 1, id, &subsurface, nullptr);
                },
        };
        return &requests;
    }

    static const void* shellRequests() {
        static const struct xdg_wm_base_interface requests = {
            .destroy = destroy,
            .create_positioner = ignore,
            .get_xdg_surface =
                [](wl_client* client, wl_resource* from, std::uint32_t id, wl_resource* surface) {
                    self(from).m_window = &surfaceOf(surface);
                    self(from).m_shellSurface = add(client, &xdg_surface_interface, versionOf(from),
                                                    id, shellSurfaceRequests(), &self(from));
                },
            .pong = ignore,
        };
        return &requests;
    }

    static const void* shellSurfaceRequests() {
        static const struct xdg_surface_interface requests = {
            .destroy = destroy,
            .get_toplevel =
                [](wl_client* client, wl_resource* from, std::uint32_t id) {
                    self(from).m_configured = false;
                    self(from).m_toplevel = add(
                        client, &xdg_toplevel_interface, versionOf(from), id, toplevelRequests(),
                        &self(from), [](wl_resource* gone) { self(gone).m_toplevel = nullptr; });
                },
            .get_popup = ignore,
            .set_window_geometry = ignore,
            .ack_configure = ignore,
        };
        return &requests;
    }

    static const void* toplevelRequests() {
        static const struct xdg_toplevel_interface requests = {
            .destroy = destroy,
            .set_parent = ignore,
            .set_title = [](wl_client*, wl_resource* window,
                            const char* title) { self(window).m_title = title; },
            .set_app_id = ignore,
            .show_window_menu = ignore,
            .move = ignore,
            .resize = ignore,
            .set_max_size = ignore,
            .set_min_size = ignore,
            .set_maximized = ignore,
            .unset_maximized = ignore,
            .set_fullscreen = ignore,
            .unset_fullscreen = ignore,
            .set_minimized = ignore,
        };
        return &requests;
    }

    static const void* viewporterRequests() {
        static const struct wp_viewporter_interface requests = {
            .destroy = destroy,
            .get_viewport =
                [](wl_client* client, wl_resource* from, std::uint32_t id, wl_resource* surface) {
                    static const struct wp_viewport_interface ofWindow = {
                        .destroy = destroy,
                        .set_source = ignore,
                        .set_destination =
                            [](wl_client*, wl_resource* viewport, std::int32_t width,
                               std::int32_t height) {
                                Surface& target = surfaceOf(viewport);
                                if (&target == target.compositor->m_window)
                                    target.compositor->m_shownSize = {width, height};
                            },
                    };
                    add(client, &wp_viewport_interface, versionOf(from), id, &ofWindow,
                        &surfaceOf(surface));
                },
        };
        return &requests;
    }

    static const void* scaleRequests() {
        static const struct wp_fractional_scale_manager_v1_interface requests = {
            .destroy = destroy,
            .get_fractional_scale =
                [](wl_client* client, wl_resource* from, std::uint32_t id, wl_resource*) {
                    static const struct wp_fractional_scale_v1_interface scale = {.destroy =
                                                                                      destroy};
                    self(from).m_scale = add(client, &wp_fractional_scale_v1_interface,
                                             versionOf(from), id, &scale, &self(from));
                },
        };
        return &requests;
    }

    static const void* seatRequests() {
        static const struct wl_seat_interface requests = {
            .get_pointer =
                [](wl_client* client, wl_resource* from, std::uint32_t id) {
                    static const struct wl_pointer_interface pointer = {
                        .set_cursor = [](wl_client*, wl_resource* mouse, std::uint32_t,
                                         wl_resource*, std::int32_t,
                                         std::int32_t) { ++self(mouse).m_cursorChanges; },
                        .release = destroy,
                    };
                    self(from).m_pointer = add(client, &wl_pointer_interface, versionOf(from), id,
                                               &pointer, &self(from));
                },
            .get_keyboard =
                [](wl_client* client, wl_resource* from, std::uint32_t id) {
                    static const struct wl_keyboard_interface keyboard = {.release = destroy};
                    Compositor& compositor = self(from);
                    compositor.m_keyboardInside = false;
                    compositor.m_keyboard = add(client, &wl_keyboard_interface, versionOf(from), id,
                                                &keyboard, &compositor);
                    wl_keyboard_send_keymap(compositor.m_keyboard, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,
                                            compositor.m_keymapFile, compositor.m_keymapSize);
                    wl_keyboard_send_repeat_info(compositor.m_keyboard, 50, 200);
                },
            .get_touch = ignore,
            .release = destroy,
        };
        return &requests;
    }

    static const void* clipboardRequests() {
        static const struct wl_data_device_manager_interface requests = {
            .create_data_source =
                [](wl_client* client, wl_resource* from, std::uint32_t id) {
                    static const struct wl_data_source_interface source = {
                        .offer = ignore, .destroy = destroy, .set_actions = ignore};
                    add(client, &wl_data_source_interface, versionOf(from), id, &source,
                        &self(from), [](wl_resource* gone) {
                            if (self(gone).m_copied == gone) self(gone).m_copied = nullptr;
                        });
                },
            .get_data_device =
                [](wl_client* client, wl_resource* from, std::uint32_t id, wl_resource*) {
                    static const struct wl_data_device_interface device = {
                        .start_drag = ignore,
                        .set_selection =
                            [](wl_client*, wl_resource* on, wl_resource* source, std::uint32_t) {
                                self(on).m_copied = source;
                            },
                        .release = destroy,
                    };
                    self(from).m_dataDevice = add(client, &wl_data_device_interface,
                                                  versionOf(from), id, &device, &self(from));
                },
        };
        return &requests;
    }

    // ---- what the compositor does -------------------------------------------------

    static void committed(Surface& surface) {
        Compositor& compositor = *surface.compositor;
        const bool isWindow = compositor.m_window == &surface;
        if (isWindow && compositor.m_toplevel && !std::exchange(compositor.m_configured, true))
            compositor.configure(0, 0); // the program chooses its size
        if (wl_resource* buffer = std::exchange(surface.buffer, nullptr)) {
            if (isWindow) compositor.keepPicture(buffer);
            wl_buffer_send_release(buffer);
        }
        if (!compositor.m_hidden) sendFrames(surface);
    }

    static void sendFrames(Surface& surface) {
        for (wl_resource* frame : std::exchange(surface.frames, {})) {
            wl_callback_send_done(frame, 0);
            wl_resource_destroy(frame);
        }
    }

    void configure(int width, int height) {
        wl_array states;
        wl_array_init(&states);
        xdg_toplevel_send_configure(m_toplevel, width, height, &states);
        wl_array_release(&states);
        xdg_surface_send_configure(m_shellSurface, ++m_serial);
    }

    void keepPicture(wl_resource* buffer) {
        wl_shm_buffer* memory = wl_shm_buffer_get(buffer);
        if (!memory) return;
        std::lock_guard lock(m_pictureMutex);
        m_picture.width = wl_shm_buffer_get_width(memory);
        m_picture.height = wl_shm_buffer_get_height(memory);
        ++m_picture.count;
        const int rowBytes = wl_shm_buffer_get_stride(memory);
        m_picture.pixels.resize(static_cast<std::size_t>(m_picture.width) * m_picture.height);
        wl_shm_buffer_begin_access(memory);
        for (int y = 0; y < m_picture.height; ++y) {
            std::memcpy(m_picture.pixels.data() + static_cast<std::size_t>(y) * m_picture.width,
                        static_cast<const char*>(wl_shm_buffer_get_data(memory)) +
                            static_cast<std::ptrdiff_t>(y) * rowBytes,
                        static_cast<std::size_t>(m_picture.width) * 4);
        }
        wl_shm_buffer_end_access(memory);
    }

    void makeKeymap(const std::string& layout) {
        xkb_context* context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        const xkb_rule_names names = {.rules = nullptr,
                                      .model = nullptr,
                                      .layout = layout.c_str(),
                                      .variant = nullptr,
                                      .options = nullptr};
        m_keymap = xkb_keymap_new_from_names(context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
        if (!m_keymap) throw std::runtime_error("no keyboard layout " + layout);
        m_keys = xkb_state_new(m_keymap);
        char* text = xkb_keymap_get_as_string(m_keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
        m_keymapSize = static_cast<std::uint32_t>(std::strlen(text) + 1);
        m_keymapFile = memfd_create("keymap", MFD_CLOEXEC);
        (void)!write(m_keymapFile, text, m_keymapSize);
        std::free(text);
        xkb_context_unref(context);
    }

    void key(std::uint32_t code, bool pressed) {
        call([=, this] {
            if (!std::exchange(m_keyboardInside, true)) {
                wl_array held;
                wl_array_init(&held);
                wl_keyboard_send_enter(m_keyboard, ++m_serial, m_window->resource, &held);
                wl_array_release(&held);
            }
            wl_keyboard_send_key(m_keyboard, ++m_serial, ++m_time, code,
                                 pressed ? WL_KEYBOARD_KEY_STATE_PRESSED
                                         : WL_KEYBOARD_KEY_STATE_RELEASED);
            xkb_state_update_key(m_keys, code + 8, pressed ? XKB_KEY_DOWN : XKB_KEY_UP);
            wl_keyboard_send_modifiers(
                m_keyboard, ++m_serial, xkb_state_serialize_mods(m_keys, XKB_STATE_MODS_DEPRESSED),
                xkb_state_serialize_mods(m_keys, XKB_STATE_MODS_LATCHED),
                xkb_state_serialize_mods(m_keys, XKB_STATE_MODS_LOCKED),
                xkb_state_serialize_layout(m_keys, XKB_STATE_LAYOUT_EFFECTIVE));
        });
    }

    // Runs task on the compositor's thread and waits for it.
    void call(std::function<void()> task) {
        std::packaged_task<void()> packaged(std::move(task));
        std::future<void> done = packaged.get_future();
        {
            std::lock_guard lock(m_taskMutex);
            m_tasks.push_back(std::move(packaged));
        }
        const std::uint64_t one = 1;
        (void)!write(m_wake, &one, sizeof(one));
        done.get();
    }
    void runTasks() {
        std::vector<std::packaged_task<void()>> tasks;
        {
            std::lock_guard lock(m_taskMutex);
            tasks.swap(m_tasks);
        }
        for (auto& task : tasks)
            task();
        wl_display_flush_clients(m_display);
    }

    std::filesystem::path m_folder;
    wl_display* m_display = nullptr;
    int m_wake = -1;
    wl_event_source* m_wakeSource = nullptr;
    std::thread m_thread;
    std::mutex m_taskMutex;
    std::vector<std::packaged_task<void()>> m_tasks;

    xkb_keymap* m_keymap = nullptr;
    xkb_state* m_keys = nullptr;
    int m_keymapFile = -1;
    std::uint32_t m_keymapSize = 0;

    // One window at a time, on the compositor's thread.
    Surface* m_window = nullptr;
    wl_resource* m_shellSurface = nullptr;
    wl_resource* m_toplevel = nullptr;
    wl_resource* m_pointer = nullptr;
    wl_resource* m_keyboard = nullptr;
    wl_resource* m_scale = nullptr;
    wl_resource* m_dataDevice = nullptr;
    wl_resource* m_copied = nullptr;   // the window's text on the clipboard
    std::string m_textElsewhere;
    std::string m_askedFor;
    std::pair<int, int> m_shownSize;
    bool m_configured = false;
    bool m_keyboardInside = false;
    bool m_hidden = false;
    std::uint32_t m_serial = 0;
    std::uint32_t m_time = 1000;
    std::string m_title;
    std::atomic<int> m_cursorChanges{0};

    std::mutex m_pictureMutex;
    Picture m_picture;
};

} // namespace miune_test
