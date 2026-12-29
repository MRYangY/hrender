#include <hrender/renderer/gaussian/GpuPreprocess.hpp>
#include <hrender/renderer/gaussian/ShaderAbi.hpp>
#include <hrender/core/Timing.hpp>

#include "../../compute/GpuPass.hpp"
#include "GpuShaders.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>

namespace hrender::gaussian {
namespace {

using namespace rhi;
using namespace abi;
using compute::detail::GpuPass;
constexpr uint32_t workgroupSize = 128;

struct Pipelines {
    std::unique_ptr<ComputePipeline> projection;
    std::unique_ptr<ComputePipeline> count;
    std::unique_ptr<ComputePipeline> emit;
    std::unique_ptr<compute::GpuExclusiveScan> scan;
};

Result<std::unique_ptr<ComputePipeline>> pipeline(Device& device, const char* shader, std::vector<StorageBindingLayout> layout) {
    return device.createComputePipeline({shader, "csMain", std::move(layout)});
}

} // namespace

struct GpuPreprocess::State {
    Device* device;
    std::shared_ptr<Pipelines> pipelines;
};

struct GpuPreprocessFrame::State {
    std::shared_ptr<Pipelines> pipelines;
    std::shared_ptr<const GpuSceneInput> input;
    uint32_t gaussianCount = 0;
    uint32_t referenceCapacity = 0;
    TileGrid grid{};
    Extent2D extent{};
    std::vector<std::unique_ptr<Buffer>> buffers;
    const Buffer* projected = nullptr;
    const Buffer* counts = nullptr;
    const Buffer* offsets = nullptr;
    const Buffer* references = nullptr;
    const Buffer* status = nullptr;
    const Buffer* statusReset = nullptr;
    const Buffer* parameters = nullptr;
    const Buffer* camera = nullptr;
    std::vector<GpuPass> preScan;
    std::unique_ptr<compute::ExclusiveScanPlan> scan;
    std::optional<GpuPass> emit;
};

GpuPreprocess::GpuPreprocess(std::unique_ptr<State> state) : state_(std::move(state)) {}
GpuPreprocess::~GpuPreprocess() = default;
GpuPreprocessFrame::GpuPreprocessFrame(std::unique_ptr<State> state) : state_(std::move(state)) {}
GpuPreprocessFrame::~GpuPreprocessFrame() = default;

Result<std::unique_ptr<GpuPreprocess>> GpuPreprocess::create(rhi::Device& device) {
    auto pipelines = std::make_shared<Pipelines>();
    auto scan = compute::GpuExclusiveScan::create(device);
    if (!scan) return scan.error();
    pipelines->scan = std::move(scan).value();
    constexpr auto read = StorageAccess::ReadOnly;
    constexpr auto write = StorageAccess::ReadWrite;
    auto projection = pipeline(device, shaders::gaussianProjection, {{0, read, sizeof(GpuGaussian)}, {1, read, sizeof(GpuCamera)},
        {2, read, sizeof(GpuRenderParams)}, {3, write, sizeof(GpuProjectedGaussian)}, {4, write, sizeof(compute::GpuScanStatus)},
        {5, read, sizeof(float)}});
    if (!projection) return projection.error();
    pipelines->projection = std::move(projection).value();
    auto count = pipeline(device, shaders::gaussianTileCount, {{0, read, sizeof(GpuProjectedGaussian)}, {1, read, sizeof(GpuRenderParams)},
        {2, write, sizeof(uint32_t)}, {3, write, sizeof(compute::GpuScanStatus)}});
    if (!count) return count.error();
    pipelines->count = std::move(count).value();
    auto emit = pipeline(device, shaders::gaussianEmit, {{0, read, sizeof(GpuProjectedGaussian)}, {1, read, sizeof(GpuRenderParams)},
        {2, read, sizeof(uint32_t)}, {3, write, sizeof(GpuTileReference)}, {4, write, sizeof(compute::GpuScanStatus)}});
    if (!emit) return emit.error();
    pipelines->emit = std::move(emit).value();
    auto state = std::make_unique<State>(State{&device, std::move(pipelines)});
    return std::unique_ptr<GpuPreprocess>(new GpuPreprocess(std::move(state)));
}

Result<std::unique_ptr<GpuPreprocessFrame>> GpuPreprocess::prepare(const SceneSnapshot& scene, const Camera& camera,
                                                               const ReferenceSettings& settings) const {
    auto input = uploadScene(scene);
    if (!input) return input.error();
    return prepare(std::move(input).value(), camera, settings);
}

Result<std::shared_ptr<const GpuSceneInput>> GpuPreprocess::uploadScene(const SceneSnapshot& scene) const {
    const auto& caps = state_->device->capabilities();
    if (scene.gaussians.size() >= std::numeric_limits<uint32_t>::max())
        return Error{ErrorCode::CapacityExceeded, "GPU scene input count exceeds u32 capacity"};
    const auto count = static_cast<uint32_t>(scene.gaussians.size());
    const auto stride = scene.shStride;
    if ((stride != 0 && stride != 3 && stride != 12 && stride != 27 && stride != 48) ||
        uint64_t{count} * stride != scene.sh.size() ||
        std::ranges::any_of(scene.sh, [](float value) { return !std::isfinite(value); }))
        return Error{ErrorCode::InvalidArgument, "Invalid Gaussian spherical harmonics"};
    auto shData = std::span<const float>(scene.sh);
    const float emptySh = 0.0f;
    if (shData.empty()) shData = std::span(&emptySh, 1);
    if (shData.size_bytes() > caps.maxBufferSize || shData.size_bytes() > caps.maxStorageBufferBindingSize)
        return Error{ErrorCode::CapacityExceeded, "Gaussian spherical harmonics exceed device buffer limits"};
    const uint64_t inputBytes = uint64_t{std::max(count, 1u)} * sizeof(GpuGaussian);
    if (inputBytes > SIZE_MAX || inputBytes > caps.maxBufferSize || inputBytes > caps.maxStorageBufferBindingSize)
        return Error{ErrorCode::CapacityExceeded, "GPU scene input exceeds device buffer limits"};
    std::vector<GpuGaussian> packed;
    packed.reserve(std::max(count, 1u));
    for (size_t i = 0; i < scene.gaussians.size(); ++i) {
        if (!validWorldGaussian(scene.gaussians[i])) return Error{ErrorCode::InvalidArgument, "Invalid world Gaussian at index " + std::to_string(i)};
        packed.push_back(packGaussian(scene.gaussians[i]));
    }
    if (packed.empty()) packed.emplace_back();
    auto buffer = state_->device->createBuffer({inputBytes, BufferUsage::Storage}, std::as_bytes(std::span(packed)));
    if (!buffer) return buffer.error();
    auto sh = state_->device->createBuffer({shData.size_bytes(), BufferUsage::Storage}, std::as_bytes(shData));
    if (!sh) return sh.error();
    return std::shared_ptr<const GpuSceneInput>(new GpuSceneInput(count, std::move(buffer).value(), std::move(sh).value()));
}

Result<std::unique_ptr<GpuPreprocessFrame>> GpuPreprocess::prepare(std::shared_ptr<const GpuSceneInput> input,
    const Camera& camera, const ReferenceSettings& settings) const {
    if (!input) return Error{ErrorCode::InvalidArgument, "GPU scene input is required"};
    const auto& caps = state_->device->capabilities();
    constexpr uint32_t exactF32Extent = 1u << 24;
    const auto maxExtent = std::min(caps.maxTextureDimension2D, exactF32Extent);
    if (settings.extent.width > maxExtent || settings.extent.height > maxExtent)
        return Error{ErrorCode::CapacityExceeded, "GPU preprocess viewport or input count exceeds device capacity"};
    auto grid = makeTileGrid(settings);
    if (!grid) return grid.error();
    auto matrices = makeCameraMatrices(camera, settings.extent);
    if (!matrices) return matrices.error();
    const auto n = input->gaussianCount();
    const uint64_t physical = std::min(caps.maxBufferSize, caps.maxStorageBufferBindingSize);
    const auto allocatedCount = std::max(n, 1u);
    const uint64_t projectedBytes = uint64_t{allocatedCount} * sizeof(GpuProjectedGaussian);
    const uint64_t inputBytes = uint64_t{allocatedCount} * sizeof(GpuGaussian);
    const uint64_t countBytes = uint64_t{allocatedCount} * sizeof(uint32_t);
    const uint64_t offsetsBytes = (uint64_t{n} + 1) * sizeof(uint32_t);
    if (projectedBytes > physical || inputBytes > physical || offsetsBytes > physical || physical < sizeof(GpuTileReference) ||
        projectedBytes > SIZE_MAX || inputBytes > SIZE_MAX || offsetsBytes > SIZE_MAX)
        return Error{ErrorCode::CapacityExceeded, "GPU preprocess buffers exceed storage binding limits"};

    // Only the known input count and grid size participate in this conservative budget; no CPU projection or count work.
    const uint64_t possibleReferences = uint64_t{n} * grid.value().columns * grid.value().rows;
    const uint64_t addressable = std::min<uint64_t>(physical, SIZE_MAX);
    const auto capacity = static_cast<uint32_t>(std::min({uint64_t{settings.maxReferences}, possibleReferences, addressable / sizeof(GpuTileReference)}));
    const uint64_t referenceBytes = uint64_t{std::max(capacity, 1u)} * sizeof(GpuTileReference);

    const auto packedCamera = packCamera(matrices.value());
    auto effectiveSettings = settings;
    effectiveSettings.maxReferences = capacity;
    const auto packedParams = packRenderParams(effectiveSettings, grid.value(), n);

    auto& device = *state_->device;
    auto frame = std::make_unique<GpuPreprocessFrame::State>();
    frame->pipelines = state_->pipelines;
    frame->input = std::move(input);
    frame->gaussianCount = n;
    frame->referenceCapacity = capacity;
    frame->grid = grid.value();
    frame->extent = settings.extent;
    const auto allocate = [&](uint64_t size, BufferUsage usage, std::span<const std::byte> data = {}) -> Result<const Buffer*> {
        auto buffer = device.createBuffer({size, usage}, data);
        if (!buffer) return buffer.error();
        const auto* pointer = buffer.value().get();
        frame->buffers.push_back(std::move(buffer).value());
        return pointer;
    };
    constexpr auto storage = BufferUsage::Storage;
    constexpr auto output = storage | BufferUsage::CopySource;
    auto cameraBuffer = allocate(sizeof(packedCamera), storage | BufferUsage::CopyDestination, std::as_bytes(std::span(&packedCamera, 1)));
    if (!cameraBuffer) return cameraBuffer.error();
    frame->camera = cameraBuffer.value();
    auto params = allocate(sizeof(packedParams), storage, std::as_bytes(std::span(&packedParams, 1)));
    if (!params) return params.error();
    frame->parameters = params.value();
    auto projected = allocate(projectedBytes, output);
    if (!projected) return projected.error();
    frame->projected = projected.value();
    auto counts = allocate(countBytes, output);
    if (!counts) return counts.error();
    frame->counts = counts.value();
    auto offsets = allocate(offsetsBytes, output);
    if (!offsets) return offsets.error();
    frame->offsets = offsets.value();
    auto references = allocate(referenceBytes, output);
    if (!references) return references.error();
    frame->references = references.value();
    const compute::GpuScanStatus zero{};
    auto status = allocate(sizeof(zero), output | BufferUsage::CopyDestination);
    if (!status) return status.error();
    frame->status = status.value();
    auto reset = allocate(sizeof(zero), BufferUsage::CopySource, std::as_bytes(std::span(&zero, 1)));
    if (!reset) return reset.error();
    frame->statusReset = reset.value();

    if (n) {
        const std::array projectionBindings{BufferBinding{0, &frame->input->buffer(), 0, inputBytes},
            BufferBinding{1, cameraBuffer.value(), 0, sizeof(packedCamera)}, BufferBinding{2, params.value(), 0, sizeof(packedParams)},
            BufferBinding{3, frame->projected, 0, projectedBytes}, BufferBinding{4, frame->status, 0, sizeof(zero)},
            BufferBinding{5, &frame->input->shBuffer(), 0, frame->input->shBuffer().descriptor().size}};
        auto projection = compute::detail::preparePass(device, *frame->pipelines->projection, projectionBindings, n, workgroupSize);
        if (!projection) return projection.error();
        frame->preScan.push_back(std::move(projection).value());
        const std::array countBindings{BufferBinding{0, frame->projected, 0, projectedBytes}, BufferBinding{1, params.value(), 0, sizeof(packedParams)},
            BufferBinding{2, frame->counts, 0, countBytes}, BufferBinding{3, frame->status, 0, sizeof(zero)}};
        auto count = compute::detail::preparePass(device, *frame->pipelines->count, countBindings, n, workgroupSize);
        if (!count) return count.error();
        frame->preScan.push_back(std::move(count).value());
        const std::array emitBindings{BufferBinding{0, frame->projected, 0, projectedBytes}, BufferBinding{1, params.value(), 0, sizeof(packedParams)},
            BufferBinding{2, frame->offsets, 0, offsetsBytes}, BufferBinding{3, frame->references, 0, referenceBytes},
            BufferBinding{4, frame->status, 0, sizeof(zero)}};
        auto emit = compute::detail::preparePass(device, *frame->pipelines->emit, emitBindings, n, workgroupSize);
        if (!emit) return emit.error();
        frame->emit.emplace(std::move(emit).value());
    }
    auto scan = frame->pipelines->scan->prepare(*frame->counts, *frame->offsets, *frame->status, n, capacity);
    if (!scan) return scan.error();
    frame->scan = std::move(scan).value();
    return std::unique_ptr<GpuPreprocessFrame>(new GpuPreprocessFrame(std::move(frame)));
}

Result<void> GpuPreprocessFrame::record(CommandEncoder& encoder, PreprocessEncodingTimings* timings) const {
    if (auto status = measureCpu([&] { return encoder.copyBufferToBuffer(*state_->statusReset, 0, *state_->status, 0, sizeof(compute::GpuScanStatus)); },
        timings ? &timings->resetMs : nullptr); !status)
        return status.error();
    for (size_t i = 0; i < state_->preScan.size(); ++i) {
        double* target = timings ? (i == 0 ? &timings->projectionMs : &timings->countMs) : nullptr;
        if (auto status = measureCpu([&] { return state_->preScan[i].record(encoder); }, target); !status) return status.error();
    }
    if (auto status = measureCpu([&] { return state_->scan->record(encoder); }, timings ? &timings->scanMs : nullptr); !status) return status.error();
    if (state_->emit) return measureCpu([&] { return state_->emit->record(encoder); }, timings ? &timings->emitMs : nullptr);
    return {};
}

Result<void> GpuPreprocessFrame::updateCamera(Device& device, const Camera& camera) const {
    auto matrices = makeCameraMatrices(camera, state_->extent);
    if (!matrices) return matrices.error();
    const auto packed = packCamera(matrices.value());
    return device.writeBuffer(*state_->camera, 0, std::as_bytes(std::span(&packed, 1)));
}

uint32_t GpuPreprocessFrame::gaussianCount() const noexcept { return state_->gaussianCount; }
uint32_t GpuPreprocessFrame::referenceCapacity() const noexcept { return state_->referenceCapacity; }
TileGrid GpuPreprocessFrame::grid() const noexcept { return state_->grid; }
uint32_t GpuPreprocessFrame::scanLevels() const noexcept { return state_->scan->levels(); }
const Buffer& GpuPreprocessFrame::projected() const noexcept { return *state_->projected; }
const Buffer& GpuPreprocessFrame::counts() const noexcept { return *state_->counts; }
const Buffer& GpuPreprocessFrame::offsets() const noexcept { return *state_->offsets; }
const Buffer& GpuPreprocessFrame::references() const noexcept { return *state_->references; }
const Buffer& GpuPreprocessFrame::status() const noexcept { return *state_->status; }
const Buffer& GpuPreprocessFrame::parameters() const noexcept { return *state_->parameters; }
uint64_t GpuPreprocessFrame::allocatedBufferBytes() const noexcept {
    uint64_t bytes = state_->input->allocatedBytes() + state_->scan->allocatedBufferBytes();
    for (const auto& buffer : state_->buffers) bytes += buffer->descriptor().size;
    return bytes;
}

} // namespace hrender::gaussian
