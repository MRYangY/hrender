#include <hrender/rhi/Device.hpp>
#include <hrender/rhi/VulkanSurface.hpp>

#if HRENDER_HAS_WEBGPU
#include "backends/webgpu/WebGPU.hpp"
#endif

#if HRENDER_HAS_VULKAN
#include "backends/vulkan/Vulkan.hpp"
#endif

namespace hrender::rhi {

Result<std::unique_ptr<Device>> createDevice(Backend backend) {
#if HRENDER_HAS_WEBGPU
    if (backend == Backend::WebGPU) {
        return webgpu::createDevice();
    }
#endif
#if HRENDER_HAS_VULKAN
    if (backend == Backend::Vulkan) {
        return vulkan::createDevice();
    }
#endif
    return Error{ErrorCode::Unsupported, "Requested graphics backend is not built"};
}

Result<std::unique_ptr<Surface>> createVulkanOffscreenSurface(Device& device, Extent2D extent) {
#if HRENDER_HAS_VULKAN
    return vulkan::createOffscreenSurface(device, extent);
#else
    (void)device;
    (void)extent;
    return Error{ErrorCode::Unsupported, "Vulkan is not built"};
#endif
}

Result<VulkanWindow> createVulkanWindow(void* nativeWindow, Extent2D extent) {
#if HRENDER_HAS_VULKAN
    return vulkan::createWindow(nativeWindow, extent);
#else
    (void)nativeWindow;
    (void)extent;
    return Error{ErrorCode::Unsupported, "Vulkan is not built"};
#endif
}

} // namespace hrender::rhi
