// Miune — a Wayland window as VulkanCanvas::init and resize take it.
#pragma once

struct wl_display;
struct wl_surface;

namespace miune {
inline namespace v1 {

struct WaylandWindow {
    wl_display* display = nullptr;
    wl_surface* surface = nullptr;
    int width = 0; // DIPs
    int height = 0;
    float scale = 1.f; // physical pixels per DIP
};

} // namespace v1
} // namespace miune
