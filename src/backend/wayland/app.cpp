// Miune — App's window on Linux: a Wayland window with libdecor's title bar,
// mouse and keyboard input, and the frame loop.
#include "miune/app.hpp"

#include <libdecor.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include <wayland-cursor.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string_view>
#include <utility>

#include "../paint_frame.hpp"
#include "fractional-scale-v1-client-protocol.h"
#include "clipboard.hpp"
#include "keyboard.hpp"
#include "viewporter-client-protocol.h"
#include "miune/backend/vulkan/vulkan_canvas.hpp"
#include "miune/backend/wayland/wayland_window.hpp"

namespace miune {
inline namespace v1 {

namespace {

using detail::Releases;

// A touchpad's scrolling as wheel notches: the content follows the fingers.
constexpr float kDipsPerNotch = 48.f;
// A coroutine that waits for the next frame gets it after this long.
constexpr long long kFrameMs = 10;

long long nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// The names a cursor theme may have for c, best first.
struct CursorNames {
    const char* name;
    const char* older;
};
constexpr CursorNames cursorNames(Cursor c) {
    switch (c) {
        case Cursor::Default:
        case Cursor::Arrow: return {"default", "left_ptr"};
        case Cursor::Hand: return {"pointer", "hand2"};
        case Cursor::Grab: return {"grab", "openhand"};
        case Cursor::Grabbing: return {"grabbing", "closedhand"};
        case Cursor::Crosshair: return {"crosshair", "cross"};
        case Cursor::Text: return {"text", "xterm"};
        case Cursor::Move: return {"move", "fleur"};
        case Cursor::ResizeHorizontal: return {"ew-resize", "sb_h_double_arrow"};
        case Cursor::ResizeVertical: return {"ns-resize", "sb_v_double_arrow"};
        case Cursor::ResizeDiagonal: return {"nwse-resize", "bd_double_arrow"};
        case Cursor::ResizeAntiDiagonal: return {"nesw-resize", "fd_double_arrow"};
        case Cursor::Wait: return {"wait", "watch"};
        case Cursor::NotAllowed: return {"not-allowed", "crossed_circle"};
    }
    return {"default", "left_ptr"};
}

} // namespace

struct App::Window {
    Window(AppOptions options, Composer::RootFn root);
    ~Window();

    int run();

    Composer& composer() { return m_composer; }
    Canvas& canvas() { return *m_canvas; }
    wl_surface* surface() const { return m_surface.get(); }

private:
    // A held key that the client has to repeat itself.
    struct Repeat {
        std::uint32_t code;
        long long dueMs;
    };
    // The wheel movement of one wl_pointer frame.
    struct Wheel {
        float across = 0.f; // notches, right is positive
        float down = 0.f;
        bool exact = false; // counted in notches by the wheel itself
    };

    bool open();
    void bind(wl_registry* registry, std::uint32_t name, std::string_view interface,
              std::uint32_t version);
    void configure(libdecor_configuration* configuration);
    void setScale(float scale);
    void seatCapabilities(std::uint32_t capabilities);
    void listenToPointer();
    void listenToKeyboard();

    void button(std::uint32_t timeMs, std::uint32_t code, bool pressed);
    void wheelNotches(std::uint32_t axis, float notches);
    void scroll();
    void key(std::uint32_t code, bool repeat);
    void showCursor();

    void runCoroutines();
    long long coroutinesDueMs() const;
    long long nextWakeMs() const;
    bool mustPaint() const;
    void paint();
    void wait();
    void fail(const char* message);
    void leaveScreen();

    AppOptions m_config;
    detail::Keyboard m_keys;
    detail::WaylandClipboard m_clipboard;

    std::unique_ptr<wl_display, Releases<wl_display_disconnect>> m_display;
    std::unique_ptr<wl_registry, Releases<wl_registry_destroy>> m_registry;
    std::unique_ptr<wl_compositor, Releases<wl_compositor_destroy>> m_compositor;
    std::unique_ptr<wl_shm, Releases<wl_shm_destroy>> m_shm;
    std::unique_ptr<wl_seat, Releases<wl_seat_destroy>> m_seat;
    std::unique_ptr<wl_pointer, Releases<wl_pointer_destroy>> m_pointer;
    std::unique_ptr<wl_keyboard, Releases<wl_keyboard_destroy>> m_keyboard;
    std::unique_ptr<wl_cursor_theme, Releases<wl_cursor_theme_destroy>> m_cursorTheme;
    // Both or neither: a desktop without them enlarges the window itself.
    std::unique_ptr<wp_viewporter, Releases<wp_viewporter_destroy>> m_viewporter;
    std::unique_ptr<wp_fractional_scale_manager_v1,
                    Releases<wp_fractional_scale_manager_v1_destroy>>
        m_scales;
    std::unique_ptr<wl_surface, Releases<wl_surface_destroy>> m_cursorSurface;
    std::unique_ptr<wp_viewport, Releases<wp_viewport_destroy>> m_cursorViewport;
    std::unique_ptr<wl_surface, Releases<wl_surface_destroy>> m_surface;
    std::unique_ptr<wp_viewport, Releases<wp_viewport_destroy>> m_viewport;
    std::unique_ptr<wp_fractional_scale_v1, Releases<wp_fractional_scale_v1_destroy>> m_scale;
    std::unique_ptr<libdecor, Releases<libdecor_unref>> m_decorations;
    std::unique_ptr<libdecor_frame, Releases<libdecor_frame_unref>> m_window;
    // Exists until the next frame may be drawn.
    std::unique_ptr<wl_callback, Releases<wl_callback_destroy>> m_frame;
    // After the surface it draws on, so that it goes first.
    std::optional<VulkanCanvas> m_canvas{std::in_place};
    Composer m_composer;

    WaylandWindow m_target;
    bool m_configured = false;
    bool m_resized = false; // the canvas has yet to take the window's size
    bool m_closed = false;
    int m_exitCode = 0;
    int m_wake = -1; // eventfd: something was posted

    std::uint32_t m_seatVersion = 0;
    bool m_pointerInside = false;
    std::uint32_t m_pointerSerial = 0; // of its last enter
    int m_pointerX = 0;
    int m_pointerY = 0;
    int m_heldButtons = 0; // PointerButton bits
    Wheel m_wheel;
    std::optional<Cursor> m_shownCursor;

    int m_repeatPerSecond = 25;
    int m_repeatDelayMs = 600;
    std::optional<Repeat> m_repeat;

    long long m_coroutinesRanMs = 0;
};

App::Window::Window(AppOptions options, Composer::RootFn root)
    : m_config(std::move(options)), m_composer(std::move(root)),
      m_wake(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)) {
    m_composer.windowTheme() = m_config.theme;
    if (m_config.onError) m_composer.setErrorHandler(std::move(m_config.onError));
    // Layout and the caret need the real text sizes.
    m_composer.setMeasureCanvas(&*m_canvas);
}

App::Window::~Window() {
    m_composer.setPostWake(nullptr);
    if (m_wake >= 0) close(m_wake);
}

void App::Window::fail(const char* message) {
    m_composer.reportError(message);
    m_exitCode = 1;
    m_closed = true;
}

// ---- the window ---------------------------------------------------------------

bool App::Window::open() {
    m_display.reset(wl_display_connect(nullptr));
    if (!m_display) {
        fail("No Wayland display to open a window on");
        return false;
    }
    m_clipboard.setDisplay(m_display.get());
    m_registry.reset(wl_display_get_registry(m_display.get()));
    static constexpr wl_registry_listener kRegistry = {
        .global =
            [](void* data, wl_registry* registry, std::uint32_t name, const char* interface,
               std::uint32_t version) {
                static_cast<Window*>(data)->bind(registry, name, interface, version);
            },
        .global_remove = [](void*, wl_registry*, std::uint32_t) {},
    };
    wl_registry_add_listener(m_registry.get(), &kRegistry, this);
    wl_display_roundtrip(m_display.get());
    if (!m_compositor) {
        fail("The Wayland display has no compositor");
        return false;
    }

    m_surface.reset(wl_compositor_create_surface(m_compositor.get()));
    m_target = {.display = m_display.get(),
                .surface = m_surface.get(),
                .width = m_config.width,
                .height = m_config.height};

    if (m_viewporter && m_scales) {
        m_viewport.reset(wp_viewporter_get_viewport(m_viewporter.get(), m_surface.get()));
        m_scale.reset(
            wp_fractional_scale_manager_v1_get_fractional_scale(m_scales.get(), m_surface.get()));
        static constexpr wp_fractional_scale_v1_listener kScale = {
            .preferred_scale = [](void* data, wp_fractional_scale_v1*, std::uint32_t scale) {
                static_cast<Window*>(data)->setScale(static_cast<float>(scale) / 120.f);
            }};
        wp_fractional_scale_v1_add_listener(m_scale.get(), &kScale, this);
    }

    // The errors come without a pointer to the window; it finds the closed
    // connection by itself.
    static libdecor_interface errors = {
        .error = [](libdecor*, libdecor_error, const char* message) {
            std::fprintf(stderr, "Miune: the window's decoration failed: %s\n", message);
        }};
    static libdecor_frame_interface frame = {
        .configure = [](libdecor_frame*, libdecor_configuration* configuration,
                        void* data) { static_cast<Window*>(data)->configure(configuration); },
        .close = [](libdecor_frame*, void* data) { static_cast<Window*>(data)->m_closed = true; },
        .commit = [](libdecor_frame*,
                     void* data) { wl_surface_commit(static_cast<Window*>(data)->surface()); },
        .dismiss_popup = [](libdecor_frame*, const char*, void*) {},
    };
    m_decorations.reset(libdecor_new(m_display.get(), &errors));
    if (m_decorations)
        m_window.reset(libdecor_decorate(m_decorations.get(), m_surface.get(), &frame, this));
    if (!m_window) {
        fail("The Wayland display cannot show a window");
        return false;
    }
    libdecor_frame_set_title(m_window.get(), m_config.title.c_str());
    libdecor_frame_set_app_id(m_window.get(), program_invocation_short_name);
    libdecor_frame_map(m_window.get());
    return true;
}

void App::Window::bind(wl_registry* registry, std::uint32_t name, std::string_view interface,
                       std::uint32_t version) {
    const auto take = [&](const wl_interface& type, std::uint32_t newest) {
        return wl_registry_bind(registry, name, &type, std::min(version, newest));
    };
    if (interface == wl_compositor_interface.name) {
        m_compositor.reset(static_cast<wl_compositor*>(take(wl_compositor_interface, 4)));
    } else if (interface == wl_shm_interface.name) {
        m_shm.reset(static_cast<wl_shm*>(take(wl_shm_interface, 1)));
    } else if (interface == wp_viewporter_interface.name) {
        m_viewporter.reset(static_cast<wp_viewporter*>(take(wp_viewporter_interface, 1)));
    } else if (interface == wp_fractional_scale_manager_v1_interface.name) {
        m_scales.reset(static_cast<wp_fractional_scale_manager_v1*>(
            take(wp_fractional_scale_manager_v1_interface, 1)));
    } else if (interface == wl_seat_interface.name && !m_seat) {
        m_seatVersion = std::min(version, 8u);
        m_seat.reset(static_cast<wl_seat*>(take(wl_seat_interface, 8)));
        static constexpr wl_seat_listener kSeat = {
            .capabilities =
                [](void* data, wl_seat*, std::uint32_t capabilities) {
                    static_cast<Window*>(data)->seatCapabilities(capabilities);
                },
            .name = [](void*, wl_seat*, const char*) {},
        };
        wl_seat_add_listener(m_seat.get(), &kSeat, this);
        m_clipboard.setSeat(m_seat.get());
    } else if (interface == wl_data_device_manager_interface.name) {
        m_clipboard.setManager(static_cast<wl_data_device_manager*>(
            take(wl_data_device_manager_interface, 3)));
    }
}

void App::Window::configure(libdecor_configuration* configuration) {
    int width = 0;
    int height = 0;
    // Without a size, the window chooses.
    if (!libdecor_configuration_get_content_size(configuration, m_window.get(), &width, &height)) {
        width = m_target.width;
        height = m_target.height;
    }
    width = std::max(width, 1);
    height = std::max(height, 1);
    libdecor_state* state = libdecor_state_new(width, height);
    libdecor_frame_commit(m_window.get(), state, configuration);
    libdecor_state_free(state);
    // Every configure is answered with a frame.
    m_resized = true;
    m_configured = true;
    m_target.width = width;
    m_target.height = height;
}

// The window moved to a screen with another scale, or the scale was changed.
void App::Window::setScale(float scale) {
    if (!(scale > 0.f) || scale == m_target.scale) return;
    m_target.scale = scale;
    m_resized = true;
    m_cursorTheme.reset(); // has pictures of the old size
    m_shownCursor.reset();
}

// ---- mouse --------------------------------------------------------------------

void App::Window::seatCapabilities(std::uint32_t capabilities) {
    const bool pointer = (capabilities & WL_SEAT_CAPABILITY_POINTER) != 0;
    if (pointer && !m_pointer) {
        m_pointer.reset(wl_seat_get_pointer(m_seat.get()));
        listenToPointer();
    } else if (!pointer) {
        m_pointer.reset();
    }
    const bool keyboard = (capabilities & WL_SEAT_CAPABILITY_KEYBOARD) != 0;
    if (keyboard && !m_keyboard) {
        m_keyboard.reset(wl_seat_get_keyboard(m_seat.get()));
        listenToKeyboard();
    } else if (!keyboard) {
        m_keyboard.reset();
        m_repeat.reset();
    }
}

// The title bar's surfaces are the program's own too, so their events arrive
// here as well: only what happens inside of the window counts.
void App::Window::listenToPointer() {
    static constexpr auto self = [](void* data) { return static_cast<Window*>(data); };
    static constexpr auto moveTo = [](Window& window, wl_fixed_t x, wl_fixed_t y) {
        window.m_pointerX = static_cast<int>(std::floor(wl_fixed_to_double(x)));
        window.m_pointerY = static_cast<int>(std::floor(wl_fixed_to_double(y)));
        window.m_composer.handleMouseMove(window.m_pointerX, window.m_pointerY,
                                          window.m_keys.mods());
    };
    static constexpr wl_pointer_listener kPointer = {
        .enter =
            [](void* data, wl_pointer*, std::uint32_t serial, wl_surface* surface, wl_fixed_t x,
               wl_fixed_t y) {
                Window& window = *self(data);
                if (!surface || surface != window.surface()) return;
                window.m_pointerInside = true;
                window.m_pointerSerial = serial;
                window.m_shownCursor.reset(); // it starts out undefined
                moveTo(window, x, y);
            },
        .leave =
            [](void* data, wl_pointer*, std::uint32_t, wl_surface*) {
                Window& window = *self(data);
                if (!window.m_pointerInside) return;
                window.m_pointerInside = false;
                // Taken away while a button is held: its release will not come.
                if (std::exchange(window.m_heldButtons, 0) != 0)
                    window.m_composer.handleMouseCancel();
                window.m_composer.handleMouseLeave();
            },
        .motion =
            [](void* data, wl_pointer*, std::uint32_t, wl_fixed_t x, wl_fixed_t y) {
                if (self(data)->m_pointerInside) moveTo(*self(data), x, y);
            },
        .button =
            [](void* data, wl_pointer*, std::uint32_t serial, std::uint32_t timeMs,
               std::uint32_t code, std::uint32_t state) {
                self(data)->m_clipboard.inputCame(serial);
                self(data)->button(timeMs, code, state == WL_POINTER_BUTTON_STATE_PRESSED);
            },
        .axis =
            [](void* data, wl_pointer*, std::uint32_t, std::uint32_t axis, wl_fixed_t value) {
                Window& window = *self(data);
                if (window.m_wheel.exact) return;
                const auto notches = static_cast<float>(wl_fixed_to_double(value)) / kDipsPerNotch;
                (axis == WL_POINTER_AXIS_VERTICAL_SCROLL ? window.m_wheel.down
                                                         : window.m_wheel.across) += notches;
                if (window.m_seatVersion < WL_POINTER_FRAME_SINCE_VERSION) window.scroll();
            },
        .frame = [](void* data, wl_pointer*) { self(data)->scroll(); },
        .axis_source = [](void*, wl_pointer*, std::uint32_t) {},
        .axis_stop = [](void*, wl_pointer*, std::uint32_t, std::uint32_t) {},
        .axis_discrete =
            [](void* data, wl_pointer*, std::uint32_t axis, std::int32_t notches) {
                self(data)->wheelNotches(axis, static_cast<float>(notches));
            },
        .axis_value120 =
            [](void* data, wl_pointer*, std::uint32_t axis, std::int32_t value) {
                self(data)->wheelNotches(axis, static_cast<float>(value) / 120.f);
            },
        .axis_relative_direction = [](void*, wl_pointer*, std::uint32_t, std::uint32_t) {},
    };
    wl_pointer_add_listener(m_pointer.get(), &kPointer, this);
}

// A wheel says how many notches it turned besides how far that scrolls, in
// either order.
void App::Window::wheelNotches(std::uint32_t axis, float notches) {
    if (!std::exchange(m_wheel.exact, true)) m_wheel.across = m_wheel.down = 0.f;
    (axis == WL_POINTER_AXIS_VERTICAL_SCROLL ? m_wheel.down : m_wheel.across) += notches;
}

void App::Window::scroll() {
    const Wheel wheel = std::exchange(m_wheel, {});
    if (!m_pointerInside) return;
    const Mods mods = m_keys.mods();
    // Away from the user and to the left are positive for the composer. Shift
    // turns an upright wheel sideways.
    if (wheel.down != 0.f)
        m_composer.handleMouseWheel(m_pointerX, m_pointerY, -wheel.down, mods.has(Mods::Shift),
                                    mods);
    if (wheel.across != 0.f)
        m_composer.handleMouseWheel(m_pointerX, m_pointerY, -wheel.across, true, mods);
}

void App::Window::button(std::uint32_t timeMs, std::uint32_t code, bool pressed) {
    if (!m_pointerInside) return;
    PointerButton button = PointerButton::Left;
    switch (code) {
        case BTN_LEFT: break;
        case BTN_RIGHT: button = PointerButton::Right; break;
        case BTN_MIDDLE: button = PointerButton::Middle; break;
        default: return;
    }
    const Mods mods = m_keys.mods();
    if (pressed) {
        m_heldButtons |= static_cast<int>(button);
        m_composer.handleMouseDown(m_pointerX, m_pointerY, button, mods, timeMs);
    } else {
        m_heldButtons &= ~static_cast<int>(button);
        m_composer.handleMouseUp(m_pointerX, m_pointerY, button, mods);
    }
}

void App::Window::showCursor() {
    if (!m_pointer || !m_pointerInside || !m_shm) return;
    const Cursor cursor = m_composer.cursor();
    if (m_shownCursor == cursor) return;
    m_shownCursor = cursor;
    if (!m_cursorTheme) {
        const char* size = std::getenv("XCURSOR_SIZE");
        const int dips = size ? std::atoi(size) : 0;
        const float pixels = static_cast<float>(dips > 0 ? dips : 24) * m_target.scale;
        m_cursorTheme.reset(wl_cursor_theme_load(
            std::getenv("XCURSOR_THEME"), static_cast<int>(std::lround(pixels)), m_shm.get()));
        if (!m_cursorTheme) return;
        if (!m_cursorSurface) {
            m_cursorSurface.reset(wl_compositor_create_surface(m_compositor.get()));
            if (m_viewport)
                m_cursorViewport.reset(
                    wp_viewporter_get_viewport(m_viewporter.get(), m_cursorSurface.get()));
        }
    }
    const CursorNames names = cursorNames(cursor);
    wl_cursor* shape = nullptr;
    for (const char* name : {names.name, names.older, "default", "left_ptr"}) {
        shape = wl_cursor_theme_get_cursor(m_cursorTheme.get(), name);
        if (shape) break;
    }
    if (!shape || shape->image_count == 0) return;
    wl_cursor_image& image = *shape->images[0];
    wl_surface* surface = m_cursorSurface.get();
    const auto inDips = [this](std::uint32_t pixels) {
        return static_cast<int>(std::lround(static_cast<float>(pixels) / m_target.scale));
    };
    wl_pointer_set_cursor(m_pointer.get(), m_pointerSerial, surface, inDips(image.hotspot_x),
                          inDips(image.hotspot_y));
    if (m_cursorViewport)
        wp_viewport_set_destination(m_cursorViewport.get(), std::max(1, inDips(image.width)),
                                    std::max(1, inDips(image.height)));
    wl_surface_attach(surface, wl_cursor_image_get_buffer(&image), 0, 0);
    wl_surface_damage(surface, 0, 0, static_cast<int>(image.width), static_cast<int>(image.height));
    wl_surface_commit(surface);
}

// ---- keyboard -----------------------------------------------------------------

void App::Window::listenToKeyboard() {
    static constexpr auto self = [](void* data) { return static_cast<Window*>(data); };
    static constexpr wl_keyboard_listener kKeyboard = {
        .keymap =
            [](void* data, wl_keyboard*, std::uint32_t format, int file, std::uint32_t size) {
                if (format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
                    void* text = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, file, 0);
                    if (text != MAP_FAILED) {
                        self(data)->m_keys.setLayout(static_cast<const char*>(text));
                        munmap(text, size);
                    }
                }
                close(file);
            },
        .enter = [](void*, wl_keyboard*, std::uint32_t, wl_surface*, wl_array*) {},
        .leave = [](void* data, wl_keyboard*, std::uint32_t,
                    wl_surface*) { self(data)->m_repeat.reset(); },
        .key =
            [](void* data, wl_keyboard*, std::uint32_t serial, std::uint32_t, std::uint32_t code,
               std::uint32_t state) {
                Window& window = *self(data);
                window.m_clipboard.inputCame(serial);
                if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
                    if (window.m_repeat && window.m_repeat->code == code) window.m_repeat.reset();
                    return;
                }
                if (window.m_repeatPerSecond > 0 && window.m_keys.repeats(code))
                    window.m_repeat = Repeat{code, nowMs() + window.m_repeatDelayMs};
                window.key(code, false);
            },
        .modifiers =
            [](void* data, wl_keyboard*, std::uint32_t, std::uint32_t depressed,
               std::uint32_t latched, std::uint32_t locked, std::uint32_t group) {
                self(data)->m_keys.setModifiers(depressed, latched, locked, group);
            },
        .repeat_info =
            [](void* data, wl_keyboard*, std::int32_t perSecond, std::int32_t delayMs) {
                self(data)->m_repeatPerSecond = perSecond;
                self(data)->m_repeatDelayMs = delayMs;
            },
    };
    wl_keyboard_add_listener(m_keyboard.get(), &kKeyboard, this);
}

void App::Window::key(std::uint32_t code, bool repeat) {
    const KeyEvent event = m_keys.event(code, repeat);
    if (m_composer.handleKeyDown(event)) return;
    // Escape first drops focus (if any); only an Escape nothing used, with
    // nothing focused, closes the window.
    if (event.key == Key::Escape && !repeat) {
        m_closed = true;
        return;
    }
    const std::string text = m_keys.type(code);
    if (!text.empty()) m_composer.handleText(text);
}

// What the screen keeps and the window itself go when run() ends, not when the
// App does.
void App::Window::leaveScreen() {
    m_composer.close();
    m_composer.setPostWake(nullptr);
    m_clipboard.close();
    m_canvas.emplace(); // the old one draws on the surface
    m_frame.reset();
    m_window.reset();
    m_scale.reset();
    m_viewport.reset();
    m_surface.reset();
    if (m_display) wl_display_flush(m_display.get());
}

// ---- the loop -----------------------------------------------------------------

void App::Window::runCoroutines() {
    m_coroutinesRanMs = nowMs();
    m_composer.runCoroutines(m_coroutinesRanMs);
}

// -1 when no coroutine waits.
long long App::Window::coroutinesDueMs() const {
    if (m_config.timerIntervalMs > 0) return m_coroutinesRanMs + m_config.timerIntervalMs;
    const long long due = m_composer.nextCoroutineDeadlineMs();
    return due < 0 ? -1 : std::max(due, m_coroutinesRanMs + kFrameMs);
}

// When the loop has to go on although nothing arrives; -1 when it need not.
long long App::Window::nextWakeMs() const {
    if (mustPaint()) return 0;
    const long long coroutines = coroutinesDueMs();
    if (!m_repeat) return coroutines;
    return coroutines < 0 ? m_repeat->dueMs : std::min(coroutines, m_repeat->dueMs);
}

// A new size is drawn at once; the compositor waits for it.
bool App::Window::mustPaint() const {
    return m_configured && (m_resized || (!m_frame && m_composer.needsRepaint()));
}

void App::Window::paint() {
    const bool started = m_canvas->ok();
    if (!started) {
        if (!m_canvas->init(&m_target)) {
            fail("Vulkan could not start, and nothing else can draw a window here");
            return;
        }
    } else if (m_resized) {
        m_canvas->resize(&m_target);
        if (!m_canvas->ok()) return; // the next round starts a new one
    }
    const bool fresh = std::exchange(m_resized, false) || !started;
    if (m_viewport) wp_viewport_set_destination(m_viewport.get(), m_target.width, m_target.height);
    m_composer.setViewport(m_target.width, m_target.height);
    runCoroutines();
    if (!m_composer.update() && !fresh) return;

    // The compositor says when the next frame is worth drawing: not while the
    // window is hidden.
    static constexpr wl_callback_listener kFrame = {
        .done = [](void* data, wl_callback*, std::uint32_t) {
            static_cast<Window*>(data)->m_frame.reset();
        }};
    m_frame.reset(wl_surface_frame(m_surface.get()));
    wl_callback_add_listener(m_frame.get(), &kFrame, this);
    const bool full = fresh || std::getenv("MIUNE_FULL_PAINT") != nullptr;
    detail::paintFrame(m_composer, *m_canvas, {m_target.width, m_target.height}, m_target.scale,
                       full);
    if (!m_canvas->ok()) m_resized = true; // lost: draw again, on a new one
    // Presenting has done this, unless there was nothing to present; the
    // callback would then never come.
    wl_surface_commit(m_surface.get());
}

// Handles what has arrived, and sleeps first when there is nothing to do.
void App::Window::wait() {
    // Vulkan reads from the connection too, and leaves events for the window.
    if (wl_display_dispatch_pending(m_display.get()) > 0) return;
    wl_display_flush(m_display.get());
    const long long next = nextWakeMs();
    const int timeoutMs =
        next < 0 ? -1 : static_cast<int>(std::clamp(next - nowMs(), 0LL, 60'000LL));
    pollfd sources[] = {
        {.fd = libdecor_get_fd(m_decorations.get()), .events = POLLIN, .revents = 0},
        {.fd = m_wake, .events = POLLIN, .revents = 0}};
    poll(sources, std::size(sources), timeoutMs);
    if (sources[1].revents != 0) {
        std::uint64_t count = 0;
        (void)!read(m_wake, &count, sizeof(count));
    }
    if (libdecor_dispatch(m_decorations.get(), 0) < 0 || wl_display_get_error(m_display.get()) != 0)
        fail("The connection to the Wayland display was lost");
}

int App::Window::run() {
    if (m_config.backend != Backend::Vulkan)
        m_composer.reportError("Direct2D is only on Windows, drawing with Vulkan");
    if (!open()) {
        leaveScreen();
        return m_exitCode;
    }
    m_composer.setPostWake([wake = m_wake] {
        const std::uint64_t one = 1;
        (void)!write(wake, &one, sizeof(one));
    });
    const detail::UseClipboard useClipboard(m_clipboard);
    while (!m_closed) {
        // Busy threads get one turn each round, so they leave room for the rest.
        m_composer.runPosted();
        const long long now = nowMs();
        if (m_repeat && now >= m_repeat->dueMs) {
            m_repeat->dueMs = now + 1000 / m_repeatPerSecond;
            key(m_repeat->code, true);
        }
        const long long due = coroutinesDueMs();
        if (due >= 0 && now >= due) runCoroutines();
        if (!m_closed && mustPaint()) paint();
        showCursor();
        if (!m_closed) wait();
    }
    leaveScreen();
    return m_exitCode;
}

App::App(AppOptions options, Composer::RootFn root)
    : window_(std::make_unique<Window>(std::move(options), std::move(root))) {}
App::~App() = default;

int App::run() {
    return window_->run();
}
void App::post(std::function<void()> fn) {
    window_->composer().post(std::move(fn));
}
void* App::nativeWindow() const {
    return window_->surface();
}
Composer& App::composer() {
    return window_->composer();
}
Canvas& App::canvas() {
    return window_->canvas();
}

} // namespace v1
} // namespace miune
