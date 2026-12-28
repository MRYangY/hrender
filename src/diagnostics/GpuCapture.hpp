#pragma once

#include <hrender/diagnostics/Diagnostics.hpp>
#include "../compute/GpuPass.hpp"

namespace hrender::diagnostics::detail {

struct CapturePipelines {
    std::unique_ptr<rhi::ComputePipeline> counters;
    std::unique_ptr<rhi::ComputePipeline> raster;
};

Result<std::shared_ptr<CapturePipelines>> createCapturePipelines(rhi::Device& device);
Result<DebugCaptureRequest> validateRequest(DebugCaptureRequest request, uint32_t maxRecords, uint64_t maxBytes);

struct CaptureWork {
    std::shared_ptr<CapturePipelines> pipelines;
    std::unique_ptr<rhi::Buffer> staging;
    std::unique_ptr<rhi::Buffer> counters;
    std::unique_ptr<rhi::Buffer> reset;
    std::unique_ptr<rhi::Buffer> rasterOutput;
    std::unique_ptr<rhi::Buffer> rasterParams;
    const rhi::Buffer* source = nullptr;
    uint32_t records = 0;
    uint32_t totalCapacity = 0;
    uint32_t stride = 0;
    std::optional<compute::detail::GpuPass> countersPass;
    std::optional<compute::detail::GpuPass> rasterPass;

    Result<void> record(rhi::CommandEncoder& encoder) const;
    Result<DebugCaptureResult> decode(uint64_t requestId, const DebugCaptureRequest& request,
        FrameStatistics& frame, std::span<const std::byte> bytes) const;
};

Result<std::shared_ptr<CaptureWork>> prepareCapture(rhi::Device& device, const std::shared_ptr<CapturePipelines>& pipelines,
    const gaussian::GpuGaussianFrame& frame, const DebugCaptureRequest& request, uint64_t maxBytes);

} // namespace hrender::diagnostics::detail
