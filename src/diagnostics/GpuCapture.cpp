#include "GpuCapture.hpp"
#include "GpuShaders.hpp"

#include <hrender/renderer/gaussian/ShaderAbi.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace hrender {

std::string_view debugPassName(DebugPass pass) noexcept {
    switch (pass) {
    case DebugPass::Statistics: return "frame.statistics";
    case DebugPass::Projection: return "gaussian.projection";
    case DebugPass::TileCount: return "gaussian.count";
    case DebugPass::Scan: return "gaussian.scan";
    case DebugPass::Emit: return "gaussian.emit";
    case DebugPass::Sort: return "gaussian.sort";
    case DebugPass::TileRange: return "gaussian.range";
    case DebugPass::Raster: return "gaussian.raster";
    }
    return {};
}

std::string_view debugFieldName(DebugField field) noexcept {
    switch (field) {
    case DebugField::CenterX: return "centerX";
    case DebugField::CenterY: return "centerY";
    case DebugField::Depth: return "depth";
    case DebugField::Opacity: return "opacity";
    case DebugField::ConicA: return "conicA";
    case DebugField::ConicB: return "conicB";
    case DebugField::ConicC: return "conicC";
    case DebugField::Red: return "red";
    case DebugField::Green: return "green";
    case DebugField::Blue: return "blue";
    case DebugField::MinX: return "minX";
    case DebugField::MinY: return "minY";
    case DebugField::MaxX: return "maxX";
    case DebugField::MaxY: return "maxY";
    case DebugField::Visible: return "visible";
    case DebugField::DepthKey: return "depthKey";
    case DebugField::GaussianId: return "gaussianId";
    case DebugField::Count: return "count";
    case DebugField::Offset: return "offset";
    case DebugField::TileId: return "tileId";
    case DebugField::Begin: return "begin";
    case DebugField::End: return "end";
    case DebugField::Transmittance: return "transmittance";
    }
    return {};
}

} // namespace hrender

namespace hrender::diagnostics::detail {
using namespace rhi;
using namespace gaussian;
using namespace gaussian::abi;
namespace {

constexpr uint32_t workgroupSize = 128;
struct alignas(16) GpuFrameCounters { uint32_t visible; uint32_t references; uint32_t flags; uint32_t reserved; };
static_assert(sizeof(GpuFrameCounters) == 16);

struct FieldSpec { DebugField field; uint32_t word; bool floating = false; };
struct Layout { uint32_t stride; std::span<const FieldSpec> fields; };

Layout layoutFor(DebugPass pass) {
    using F = DebugField;
    static constexpr std::array projection{
        FieldSpec{F::CenterX,0,true}, FieldSpec{F::CenterY,1,true}, FieldSpec{F::Depth,2,true}, FieldSpec{F::Opacity,3,true},
        FieldSpec{F::ConicA,4,true}, FieldSpec{F::ConicB,5,true}, FieldSpec{F::ConicC,6,true},
        FieldSpec{F::Red,8,true}, FieldSpec{F::Green,9,true}, FieldSpec{F::Blue,10,true},
        FieldSpec{F::MinX,12}, FieldSpec{F::MinY,13}, FieldSpec{F::MaxX,14}, FieldSpec{F::MaxY,15},
        FieldSpec{F::Visible,16}, FieldSpec{F::DepthKey,17}, FieldSpec{F::GaussianId,18}};
    static constexpr std::array counts{FieldSpec{F::Count,0}};
    static constexpr std::array offsets{FieldSpec{F::Offset,0}};
    static constexpr std::array references{FieldSpec{F::TileId,0}, FieldSpec{F::DepthKey,1}, FieldSpec{F::GaussianId,2}};
    static constexpr std::array ranges{FieldSpec{F::Begin,0}, FieldSpec{F::End,1}};
    static constexpr std::array pixels{FieldSpec{F::Red,0,true}, FieldSpec{F::Green,1,true}, FieldSpec{F::Blue,2,true}, FieldSpec{F::Transmittance,3,true}};
    switch (pass) {
    case DebugPass::Statistics: return {0, {}};
    case DebugPass::Projection: return {sizeof(GpuProjectedGaussian), projection};
    case DebugPass::TileCount: return {4, counts};
    case DebugPass::Scan: return {4, offsets};
    case DebugPass::Emit:
    case DebugPass::Sort: return {sizeof(GpuTileReference), references};
    case DebugPass::TileRange: return {sizeof(GpuTileRange), ranges};
    case DebugPass::Raster: return {16, pixels};
    }
    return {0, {}};
}

Error invalid(std::string message) { return {ErrorCode::InvalidArgument, std::move(message)}; }
Error capacity(std::string message) { return {ErrorCode::CapacityExceeded, std::move(message)}; }

} // namespace

Result<DebugCaptureRequest> validateRequest(DebugCaptureRequest request, uint32_t maxRecords, uint64_t maxBytes) {
    if (request.pass == DebugPass::Statistics) {
        if (request.maxRecords || !request.fields.empty()) return invalid("Statistics requests do not select records or fields");
        return request;
    }
    const auto layout = layoutFor(request.pass);
    if (!layout.stride || !request.maxRecords) return invalid("Invalid capture pass or record limit");
    if (request.maxRecords > maxRecords || uint64_t{request.maxRecords} * layout.stride + sizeof(GpuFrameCounters) > maxBytes)
        return capacity("Capture exceeds configured record or byte budget");
    if (request.fields.empty()) for (const auto& field : layout.fields) request.fields.push_back(field.field);
    for (size_t i = 0; i < request.fields.size(); ++i) {
        const auto field = request.fields[i];
        if (std::ranges::none_of(layout.fields, [&](const auto& spec) { return spec.field == field; }) ||
            std::find(request.fields.begin(), request.fields.begin() + i, field) != request.fields.begin() + i)
            return invalid("Capture contains an unsupported or duplicate field");
    }
    return request;
}

Result<std::shared_ptr<CapturePipelines>> createCapturePipelines(Device& device) {
    constexpr auto read = StorageAccess::ReadOnly;
    constexpr auto write = StorageAccess::ReadWrite;
    auto result = std::make_shared<CapturePipelines>();
    auto counters = device.createComputePipeline({shaders::frameCounters, "csMain",
        {{0, read, sizeof(GpuProjectedGaussian)}, {1, read, sizeof(GpuRenderParams)}, {2, read, sizeof(compute::GpuScanStatus)}, {3, write, sizeof(GpuFrameCounters)}}});
    if (!counters) return counters.error();
    result->counters = std::move(counters).value();
    auto raster = device.createComputePipeline({shaders::rasterCapture, "csMain", {{0, read, 16}, {1, write, 16}}, {}, {{2, TextureFormat::RGBA32Float}}});
    if (!raster) return raster.error();
    result->raster = std::move(raster).value();
    return result;
}

Result<std::shared_ptr<CaptureWork>> prepareCapture(Device& device, const std::shared_ptr<CapturePipelines>& pipelines,
    const GpuGaussianFrame& frame, const DebugCaptureRequest& request, uint64_t maxBytes) {
    auto work = std::make_shared<CaptureWork>();
    work->pipelines = pipelines;
    work->stride = layoutFor(request.pass).stride;
    const auto& pre = frame.preprocess();
    const auto count = pre.gaussianCount();
    const auto extent = frame.linearImage().extent();
    const auto grid = pre.grid();
    switch (request.pass) {
    case DebugPass::Statistics: break;
    case DebugPass::Projection: work->source = &pre.projected(); work->totalCapacity = count; break;
    case DebugPass::TileCount: work->source = &pre.counts(); work->totalCapacity = count; break;
    case DebugPass::Scan: work->source = &pre.offsets(); work->totalCapacity = count + 1; break;
    case DebugPass::Emit: work->source = &pre.references(); work->totalCapacity = pre.referenceCapacity(); break;
    case DebugPass::Sort: work->source = &frame.sorted(); work->totalCapacity = pre.referenceCapacity(); break;
    case DebugPass::TileRange: work->source = &frame.ranges(); work->totalCapacity = grid.columns * grid.rows; break;
    case DebugPass::Raster: work->totalCapacity = extent.width * extent.height; break;
    }
    work->records = std::min(request.maxRecords, work->totalCapacity);
    const uint64_t recordBytes = uint64_t{work->records} * work->stride;
    const uint64_t stagingBytes = sizeof(GpuFrameCounters) + recordBytes;
    if (stagingBytes > maxBytes || stagingBytes > device.capabilities().maxBufferSize || stagingBytes > SIZE_MAX)
        return capacity("Capture staging allocation exceeds the configured or device budget");
    auto staging = device.createBuffer({stagingBytes, BufferUsage::CopyDestination | BufferUsage::MapRead});
    if (!staging) return staging.error();
    work->staging = std::move(staging).value();
    auto counters = device.createBuffer({sizeof(GpuFrameCounters), BufferUsage::Storage | BufferUsage::CopyDestination | BufferUsage::CopySource});
    if (!counters) return counters.error();
    work->counters = std::move(counters).value();
    const GpuFrameCounters zero{};
    auto reset = device.createBuffer({sizeof(zero), BufferUsage::CopySource}, std::as_bytes(std::span(&zero, 1)));
    if (!reset) return reset.error();
    work->reset = std::move(reset).value();
    const auto& projected = pre.projected();
    const std::array counterBindings{BufferBinding{0, &projected, 0, projected.descriptor().size},
        BufferBinding{1, &pre.parameters(), 0, sizeof(GpuRenderParams)}, BufferBinding{2, &frame.status(), 0, sizeof(compute::GpuScanStatus)},
        BufferBinding{3, work->counters.get(), 0, sizeof(GpuFrameCounters)}};
    auto counterPass = compute::detail::preparePass(device, *pipelines->counters, counterBindings, std::max(count, 1u), workgroupSize);
    if (!counterPass) return counterPass.error();
    work->countersPass.emplace(std::move(counterPass).value());

    if (request.pass == DebugPass::Raster && work->records) {
        auto output = device.createBuffer({recordBytes, BufferUsage::Storage | BufferUsage::CopySource});
        if (!output) return output.error();
        work->rasterOutput = std::move(output).value();
        work->source = work->rasterOutput.get();
        const std::array<uint32_t, 4> parameters{work->records, extent.width, 0, 0};
        auto params = device.createBuffer({sizeof(parameters), BufferUsage::Storage}, std::as_bytes(std::span(parameters)));
        if (!params) return params.error();
        work->rasterParams = std::move(params).value();
        const std::array bindings{BufferBinding{0, work->rasterParams.get(), 0, sizeof(parameters)}, BufferBinding{1, work->rasterOutput.get(), 0, recordBytes}};
        const std::array textures{TextureBinding{2, &frame.linearImage()}};
        auto pass = compute::detail::preparePass(device, *pipelines->raster, bindings, work->records, workgroupSize, textures);
        if (!pass) return pass.error();
        work->rasterPass.emplace(std::move(pass).value());
    }
    return work;
}

Result<void> CaptureWork::record(CommandEncoder& encoder) const {
    if (auto result = encoder.copyBufferToBuffer(*reset, 0, *counters, 0, sizeof(GpuFrameCounters)); !result) return result.error();
    if (auto result = countersPass->record(encoder); !result) return result.error();
    if (rasterPass) {
        if (auto result = rasterPass->record(encoder); !result) return result.error();
    }
    if (auto result = encoder.copyBufferToBuffer(*counters, 0, *staging, 0, sizeof(GpuFrameCounters)); !result) return result.error();
    if (records) return encoder.copyBufferToBuffer(*source, 0, *staging, sizeof(GpuFrameCounters), uint64_t{records} * stride);
    return {};
}

Result<DebugCaptureResult> CaptureWork::decode(uint64_t requestId, const DebugCaptureRequest& request,
    FrameStatistics& frame, std::span<const std::byte> bytes) const {
    if (bytes.size() != sizeof(GpuFrameCounters) + uint64_t{records} * stride)
        return Error{ErrorCode::Validation, "Unexpected GPU capture readback size"};
    GpuFrameCounters values{};
    std::memcpy(&values, bytes.data(), sizeof(values));
    if (values.visible > frame.inputGaussians || values.references > frame.referenceCapacity || values.reserved)
        return Error{ErrorCode::Validation, "GPU frame counters are outside valid bounds"};
    frame.visibleGaussians = values.visible;
    frame.referenceCount = values.references;
    frame.gpuStatusFlags = values.flags;
    if (!values.flags) frame.logicalReferenceBytes = uint64_t{values.references} * sizeof(GpuTileReference);
    if (values.flags && !frame.error) {
        frame.error = Error{values.flags & compute::scanCapacityExceeded ? ErrorCode::CapacityExceeded : ErrorCode::Validation,
            "GPU frame status flags: " + std::to_string(values.flags)};
    }
    DebugCaptureResult result;
    result.requestId = requestId;
    result.frameId = frame.frameId;
    result.pass = request.pass;
    const bool dynamic = request.pass == DebugPass::Emit || request.pass == DebugPass::Sort;
    result.totalRecords = dynamic ? values.references : totalCapacity;
    result.recordCount = dynamic && values.flags ? 0 : std::min(records, result.totalRecords);
    result.truncated = result.recordCount < result.totalRecords;
    result.error = frame.error;
    const auto layout = layoutFor(request.pass);
    const auto readWord = [&](uint32_t record, uint32_t word) {
        uint32_t value;
        std::memcpy(&value, bytes.data() + sizeof(GpuFrameCounters) + size_t{record} * stride + size_t{word} * 4, 4);
        return value;
    };
    for (const auto field : request.fields) {
        const auto spec = std::ranges::find_if(layout.fields, [&](const auto& value) { return value.field == field; });
        if (spec == layout.fields.end()) return invalid("Capture field layout is no longer valid");
        if (spec->floating) {
            std::vector<float> data;
            data.reserve(result.recordCount);
            for (uint32_t i = 0; i < result.recordCount; ++i) data.push_back(std::bit_cast<float>(readWord(i, spec->word)));
            result.fields.push_back({field, std::move(data)});
        } else {
            std::vector<uint32_t> data;
            data.reserve(result.recordCount);
            for (uint32_t i = 0; i < result.recordCount; ++i) data.push_back(readWord(i, spec->word));
            result.fields.push_back({field, std::move(data)});
        }
    }
    result.statistics = frame;
    return result;
}

} // namespace hrender::diagnostics::detail
