#pragma once

#include <hrender/rhi/Device.hpp>

#include <algorithm>

namespace hrender::compute::detail {

struct DispatchGrid { uint32_t x; uint32_t y; };

inline Result<DispatchGrid> dispatchGrid(uint32_t elements, uint32_t workgroupSize, uint32_t limit) {
    if (!workgroupSize || !limit) return Error{ErrorCode::Unsupported, "Compute workgroups unavailable"};
    if (!elements) return DispatchGrid{0, 1};
    const uint32_t groups = (elements - 1) / workgroupSize + 1;
    const uint32_t x = std::min(groups, limit);
    const uint32_t y = (groups - 1) / x + 1;
    if (y > limit) return Error{ErrorCode::CapacityExceeded, "Compute workgroup grid exceeds device limits"};
    return DispatchGrid{x, y};
}

struct GpuPass {
    const rhi::ComputePipeline* pipeline;
    std::unique_ptr<rhi::ResourceSet> resources;
    DispatchGrid grid;

    Result<void> record(rhi::CommandEncoder& encoder) const {
        if (!grid.x) return {};
        auto pass = encoder.beginComputePass();
        if (!pass) return pass.error();
        if (auto status = pass.value()->setPipeline(*pipeline); !status) return status.error();
        if (auto status = pass.value()->setResourceSet(*resources); !status) return status.error();
        if (auto status = pass.value()->dispatch(grid.x, grid.y); !status) return status.error();
        return pass.value()->end();
    }
};

inline Result<GpuPass> preparePass(rhi::Device& device, const rhi::ComputePipeline& pipeline,
    std::span<const rhi::BufferBinding> bindings, uint32_t elements, uint32_t workgroupSize,
    std::span<const rhi::TextureBinding> textures = {}) {
    auto grid = dispatchGrid(elements, workgroupSize, device.capabilities().maxComputeWorkgroupsPerDimension);
    if (!grid) return grid.error();
    auto resources = device.createResourceSet(pipeline, bindings, textures);
    if (!resources) return resources.error();
    return GpuPass{&pipeline, std::move(resources).value(), grid.value()};
}

} // namespace hrender::compute::detail
