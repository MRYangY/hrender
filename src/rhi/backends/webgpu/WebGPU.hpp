#pragma once

#include <hrender/platform/Browser.hpp>

namespace hrender::rhi::webgpu {

Result<std::unique_ptr<Device>> createDevice();
Result<std::unique_ptr<Surface>> createCanvasSurface(Device& device, const platform::CanvasDesc& desc);

} // namespace hrender::rhi::webgpu
