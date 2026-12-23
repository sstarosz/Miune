// Miune — the Vulkan canvas on a platform without window support: it only
// draws offscreen.
#include "window_surface.hpp"

namespace miune {
inline namespace v1 {
namespace detail {

bool vulkanInstalled() {
    return true; // the program would not have started
}

const char* windowSurfaceExtension() {
    return nullptr;
}

VkResult createWindowSurface(VkInstance, void*, VkSurfaceKHR&) {
    return VK_ERROR_EXTENSION_NOT_PRESENT;
}

float windowScale(void*) {
    return 1.f;
}

VkExtent2D windowPixelSize(void*) {
    return {1, 1};
}

} // namespace detail
} // namespace v1
} // namespace miune
