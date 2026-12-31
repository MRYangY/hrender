#pragma once

#include <hrender/rhi/Surface.hpp>

namespace hrender::rhi {

// Keep the device alive until the surface has been destroyed.
Result<std::unique_ptr<Surface>> createVulkanOffscreenSurface(Device& device, Extent2D extent);

struct VulkanWindow {
    std::unique_ptr<Device> device;
    std::unique_ptr<Surface> surface;
};

// nativeWindow is an HWND on Windows. Its owner must outlive the returned surface.
Result<VulkanWindow> createVulkanWindow(void* nativeWindow, Extent2D extent);

} // namespace hrender::rhi
