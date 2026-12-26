// Miune — the Win32 window surface of the Vulkan canvas.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "window_surface.hpp"

#include <algorithm>

namespace miune {
inline namespace v1 {
namespace detail {

// vulkan-1.dll comes with a graphics driver, so a PC may not have it. The
// linker loads it at the first call (/DELAYLOAD), which must not fail.
bool vulkanInstalled() {
    static const bool installed = LoadLibraryW(L"vulkan-1.dll") != nullptr;
    return installed;
}

const char* windowSurfaceExtension() {
    return VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
}

VkResult createWindowSurface(VkInstance instance, void* window, VkSurfaceKHR& surface) {
    VkWin32SurfaceCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    info.hwnd = static_cast<HWND>(window);
    info.hinstance = GetModuleHandleW(nullptr);
    return vkCreateWin32SurfaceKHR(instance, &info, nullptr, &surface);
}

float windowScale(void* window) {
    return static_cast<float>(GetDpiForWindow(static_cast<HWND>(window))) / 96.f;
}

VkExtent2D windowPixelSize(void* window) {
    RECT client{};
    GetClientRect(static_cast<HWND>(window), &client);
    return {static_cast<std::uint32_t>(std::max<LONG>(1, client.right - client.left)),
            static_cast<std::uint32_t>(std::max<LONG>(1, client.bottom - client.top))};
}

} // namespace detail
} // namespace v1
} // namespace miune
