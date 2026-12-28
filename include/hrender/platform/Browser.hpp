#pragma once

#include <hrender/rhi/Surface.hpp>

namespace hrender::platform {

struct CanvasDesc {
    std::string selector;
    rhi::Extent2D extent;
};

Result<std::unique_ptr<rhi::Surface>> createCanvasSurface(rhi::Device& device, const CanvasDesc& desc);

} // namespace hrender::platform
