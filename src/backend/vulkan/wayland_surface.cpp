// Miune — the Wayland window surface of the Vulkan canvas.
#include "window_surface.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "miune/backend/wayland/wayland_window.hpp"

namespace miune {
inline namespace v1 {
namespace detail {

namespace {
const WaylandWindow& waylandWindow(void* window) {
    return *static_cast<const WaylandWindow*>(window);
}
} // namespace

bool vulkanInstalled() {
    return true; // the program would not have started
}

const char* windowSurfaceExtension() {
    return VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME;
}

VkResult createWindowSurface(VkInstance instance, void* window, VkSurfaceKHR& surface) {
    VkWaylandSurfaceCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR;
    info.display = waylandWindow(window).display;
    info.surface = waylandWindow(window).surface;
    return vkCreateWaylandSurfaceKHR(instance, &info, nullptr, &surface);
}

float windowScale(void* window) {
    return waylandWindow(window).scale;
}

VkExtent2D windowPixelSize(void* window) {
    const WaylandWindow& target = waylandWindow(window);
    const auto pixels = [&target](int dips) {
        return static_cast<std::uint32_t>(
            std::max(1L, std::lround(static_cast<float>(dips) * target.scale)));
    };
    return {pixels(target.width), pixels(target.height)};
}

} // namespace detail
} // namespace v1
} // namespace miune
