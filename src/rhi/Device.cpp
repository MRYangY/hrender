#include <hrender/rhi/Device.hpp>

#if HRENDER_HAS_WEBGPU
#include "backends/webgpu/WebGPU.hpp"
#endif

namespace hrender::rhi {

Result<std::unique_ptr<Device>> createDevice(Backend backend) {
#if HRENDER_HAS_WEBGPU
    if (backend == Backend::WebGPU) {
        return webgpu::createDevice();
    }
#endif
    return Error{ErrorCode::Unsupported, "Requested graphics backend is not built"};
}

} // namespace hrender::rhi
