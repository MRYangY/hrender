#include <hrender/platform/Browser.hpp>

#if HRENDER_HAS_WEBGPU
#include "../../rhi/backends/webgpu/WebGPU.hpp"
#endif

namespace hrender::platform {

Result<std::unique_ptr<rhi::Surface>> createCanvasSurface(rhi::Device& device, const CanvasDesc& desc) {
#if HRENDER_HAS_WEBGPU
    return rhi::webgpu::createCanvasSurface(device, desc);
#else
    return Error{ErrorCode::Unsupported, "Browser WebGPU support is not built"};
#endif
}

} // namespace hrender::platform
