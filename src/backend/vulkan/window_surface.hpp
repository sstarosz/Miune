// Miune — the window side of the Vulkan canvas: what differs between window
// systems. One source file for each platform implements it.
//
// Internal to the Vulkan backend; not installed, not part of the public API.
#pragma once

#include <vulkan/vulkan.h>

namespace miune {
inline namespace v1 {
namespace detail {

// Whether the system has the Vulkan loader. No Vulkan function may be called
// without it.
bool vulkanInstalled();

// The instance extension a surface for a window needs; nullptr when this
// platform has no window support.
const char* windowSurfaceExtension();

// A surface that presents to the window, a native handle as Canvas::init
// takes it.
VkResult createWindowSurface(VkInstance instance, void* window, VkSurfaceKHR& surface);

// Physical pixels per DIP.
float windowScale(void* window);

// The drawable size in physical pixels, at least 1 x 1.
VkExtent2D windowPixelSize(void* window);

} // namespace detail
} // namespace v1
} // namespace miune
