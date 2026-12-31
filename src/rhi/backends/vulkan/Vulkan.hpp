#pragma once

#include <hrender/rhi/Device.hpp>
#include <hrender/rhi/VulkanSurface.hpp>

namespace hrender::rhi::vulkan {
Result<std::unique_ptr<Device>> createDevice();
Result<std::unique_ptr<Surface>> createOffscreenSurface(Device& device, Extent2D extent);
Result<VulkanWindow> createWindow(void* nativeWindow, Extent2D extent);
}
