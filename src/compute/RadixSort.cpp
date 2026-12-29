#include <hrender/compute/RadixSort.hpp>
#include "GpuPass.hpp"
#include "GpuShaders.hpp"

#include <array>
#include <limits>
#include <optional>

namespace hrender::compute {
using namespace rhi;
namespace {

constexpr uint32_t workgroupSize = 128;
constexpr uint32_t digits = 16;

struct Pipelines {
    std::unique_ptr<ComputePipeline> histogram;
    std::unique_ptr<ComputePipeline> scatter;
    std::unique_ptr<ComputePipeline> emptyCheck;
    std::unique_ptr<GpuExclusiveScan> scan;
};

struct Digit { detail::GpuPass histogram; detail::GpuPass scatter; };

} // namespace

struct GpuRadixSort::State {
    Device* device;
    std::shared_ptr<Pipelines> pipelines;
};

struct RadixSortPlan::State {
    std::shared_ptr<Pipelines> pipelines;
    std::vector<std::unique_ptr<Buffer>> buffers;
    const Buffer* inputStatus = nullptr;
    const Buffer* sorted = nullptr;
    const Buffer* status = nullptr;
    const Buffer* scanStatus = nullptr;
    const Buffer* reset = nullptr;
    std::unique_ptr<ExclusiveScanPlan> scan;
    std::vector<Digit> passes;
    std::optional<detail::GpuPass> emptyCheck;
};

GpuRadixSort::GpuRadixSort(std::unique_ptr<State> state) : state_(std::move(state)) {}
GpuRadixSort::~GpuRadixSort() = default;
RadixSortPlan::RadixSortPlan(std::unique_ptr<State> state) : state_(std::move(state)) {}
RadixSortPlan::~RadixSortPlan() = default;

Result<std::unique_ptr<GpuRadixSort>> GpuRadixSort::create(Device& device) {
    const auto& caps = device.capabilities();
    if (caps.maxStorageBuffersPerShaderStage < 7 || caps.maxComputeWorkgroupStorageSize < (workgroupSize + digits) * 4)
        return Error{ErrorCode::Unsupported, "Device lacks stable radix sort compute capabilities"};
    auto pipelines = std::make_shared<Pipelines>();
    auto scan = GpuExclusiveScan::create(device);
    if (!scan) return scan.error();
    pipelines->scan = std::move(scan).value();
    constexpr auto read = StorageAccess::ReadOnly;
    constexpr auto write = StorageAccess::ReadWrite;
    auto histogram = device.createComputePipeline({shaders::radixHistogram, "csMain",
        {{0, read, 16}, {1, write, 4}, {2, write, 4}, {3, read, 16}, {4, write, 16}}});
    if (!histogram) return histogram.error();
    pipelines->histogram = std::move(histogram).value();
    auto scatter = device.createComputePipeline({shaders::radixScatter, "csMain",
        {{0, read, 16}, {1, read, 4}, {2, read, 4}, {3, write, 16}, {4, read, 16}, {5, write, 16}, {6, write, 16}}});
    if (!scatter) return scatter.error();
    pipelines->scatter = std::move(scatter).value();
    auto empty = device.createComputePipeline({shaders::radixEmptyCheck, "csMain", {{0, write, sizeof(GpuScanStatus)}}});
    if (!empty) return empty.error();
    pipelines->emptyCheck = std::move(empty).value();
    return std::unique_ptr<GpuRadixSort>(new GpuRadixSort(std::make_unique<State>(State{&device, std::move(pipelines)})));
}

Result<std::unique_ptr<RadixSortPlan>> GpuRadixSort::prepare(const Buffer& input, const Buffer& inputStatus,
    uint32_t capacity, uint32_t primaryBits) const {
    auto& device = *state_->device;
    if (primaryBits > 32) return Error{ErrorCode::InvalidArgument, "Invalid radix primary key width"};
    const uint32_t digitPassCount = 8 + (primaryBits + 3) / 4;
    const auto allocated = std::max(capacity, 1u);
    const uint64_t recordBytes = uint64_t{allocated} * radixRecordBytes;
    if (recordBytes > device.capabilities().maxStorageBufferBindingSize || recordBytes > device.capabilities().maxBufferSize || recordBytes > SIZE_MAX)
        return Error{ErrorCode::CapacityExceeded, "Radix records exceed device storage capacity"};
    if (&input == &inputStatus || input.descriptor().size < recordBytes || !hasUsage(input.descriptor().usage, BufferUsage::Storage) ||
        inputStatus.descriptor().size < sizeof(GpuScanStatus) || !hasUsage(inputStatus.descriptor().usage, BufferUsage::CopySource))
        return Error{ErrorCode::InvalidArgument, "Invalid radix sort inputs"};

    auto plan = std::make_unique<RadixSortPlan::State>();
    plan->pipelines = state_->pipelines;
    plan->inputStatus = &inputStatus;
    const auto allocate = [&](uint64_t size, BufferUsage usage, std::span<const std::byte> data = {}) -> Result<const Buffer*> {
        auto buffer = device.createBuffer({size, usage}, data);
        if (!buffer) return buffer.error();
        const auto* pointer = buffer.value().get();
        plan->buffers.push_back(std::move(buffer).value());
        return pointer;
    };
    constexpr auto storage = BufferUsage::Storage;
    auto status = allocate(sizeof(GpuScanStatus), storage | BufferUsage::CopyDestination | BufferUsage::CopySource);
    if (!status) return status.error();
    plan->status = status.value();
    auto pong = allocate(recordBytes, storage | BufferUsage::CopySource);
    if (!pong) return pong.error();
    plan->sorted = pong.value();
    if (!capacity) {
        const std::array bindings{BufferBinding{0, plan->status, 0, sizeof(GpuScanStatus)}};
        auto check = detail::preparePass(device, *plan->pipelines->emptyCheck, bindings, 1, 1);
        if (!check) return check.error();
        plan->emptyCheck.emplace(std::move(check).value());
        return std::unique_ptr<RadixSortPlan>(new RadixSortPlan(std::move(plan)));
    }

    const uint32_t blocks = (capacity - 1) / workgroupSize + 1;
    const uint64_t histogramCount = uint64_t{blocks} * digits;
    const uint64_t histogramBytes = histogramCount * 4;
    const uint64_t offsetBytes = (histogramCount + 1) * 4;
    if (histogramCount >= std::numeric_limits<uint32_t>::max() || offsetBytes > device.capabilities().maxStorageBufferBindingSize)
        return Error{ErrorCode::CapacityExceeded, "Radix histogram exceeds device capacity"};
    auto ping = allocate(recordBytes, storage | BufferUsage::CopySource);
    if (!ping) return ping.error();
    auto ranks = allocate(uint64_t{capacity} * 4, storage);
    if (!ranks) return ranks.error();
    auto histogram = allocate(histogramBytes, storage);
    if (!histogram) return histogram.error();
    auto offsets = allocate(offsetBytes, storage);
    if (!offsets) return offsets.error();
    auto scanStatus = allocate(sizeof(GpuScanStatus), storage | BufferUsage::CopyDestination);
    if (!scanStatus) return scanStatus.error();
    plan->scanStatus = scanStatus.value();
    const GpuScanStatus zero{};
    auto reset = allocate(sizeof(zero), BufferUsage::CopySource, std::as_bytes(std::span(&zero, 1)));
    if (!reset) return reset.error();
    plan->reset = reset.value();
    auto scan = plan->pipelines->scan->prepare(*histogram.value(), *offsets.value(), *plan->scanStatus,
        static_cast<uint32_t>(histogramCount), capacity);
    if (!scan) return scan.error();
    plan->scan = std::move(scan).value();

    const Buffer* source = &input;
    for (uint32_t step = 0; step < digitPassCount; ++step) {
        const Buffer* destination = step % 2 == 0 ? ping.value() : pong.value();
        const std::array<uint32_t, 4> parameters{capacity, blocks, (step % 8) * 4, step < 8 ? 1u : 0u};
        auto params = allocate(sizeof(parameters), storage, std::as_bytes(std::span(parameters)));
        if (!params) return params.error();
        const std::array histogramBindings{BufferBinding{0, source, 0, recordBytes}, BufferBinding{1, ranks.value(), 0, uint64_t{capacity} * 4},
            BufferBinding{2, histogram.value(), 0, histogramBytes}, BufferBinding{3, params.value(), 0, sizeof(parameters)},
            BufferBinding{4, plan->status, 0, sizeof(GpuScanStatus)}};
        auto histogramPass = detail::preparePass(device, *plan->pipelines->histogram, histogramBindings, capacity, workgroupSize);
        if (!histogramPass) return histogramPass.error();
        const std::array scatterBindings{BufferBinding{0, source, 0, recordBytes}, BufferBinding{1, ranks.value(), 0, uint64_t{capacity} * 4},
            BufferBinding{2, offsets.value(), 0, offsetBytes}, BufferBinding{3, destination, 0, recordBytes},
            BufferBinding{4, params.value(), 0, sizeof(parameters)}, BufferBinding{5, plan->status, 0, sizeof(GpuScanStatus)},
            BufferBinding{6, plan->scanStatus, 0, sizeof(GpuScanStatus)}};
        auto scatterPass = detail::preparePass(device, *plan->pipelines->scatter, scatterBindings, capacity, workgroupSize);
        if (!scatterPass) return scatterPass.error();
        plan->passes.push_back({std::move(histogramPass).value(), std::move(scatterPass).value()});
        source = destination;
    }
    plan->sorted = source;
    return std::unique_ptr<RadixSortPlan>(new RadixSortPlan(std::move(plan)));
}

Result<void> RadixSortPlan::record(CommandEncoder& encoder) const {
    if (auto status = encoder.copyBufferToBuffer(*state_->inputStatus, 0, *state_->status, 0, sizeof(GpuScanStatus)); !status) return status.error();
    if (state_->emptyCheck) return state_->emptyCheck->record(encoder);
    if (auto status = encoder.copyBufferToBuffer(*state_->reset, 0, *state_->scanStatus, 0, sizeof(GpuScanStatus)); !status) return status.error();
    for (const auto& pass : state_->passes) {
        if (auto result = pass.histogram.record(encoder); !result) return result.error();
        if (auto result = state_->scan->record(encoder); !result) return result.error();
        if (auto result = pass.scatter.record(encoder); !result) return result.error();
    }
    return {};
}

const Buffer& RadixSortPlan::sorted() const noexcept { return *state_->sorted; }
const Buffer& RadixSortPlan::status() const noexcept { return *state_->status; }
uint32_t RadixSortPlan::digitPasses() const noexcept { return static_cast<uint32_t>(state_->passes.size()); }
uint64_t RadixSortPlan::allocatedBufferBytes() const noexcept {
    uint64_t bytes = state_->scan ? state_->scan->allocatedBufferBytes() : 0;
    for (const auto& buffer : state_->buffers) bytes += buffer->descriptor().size;
    return bytes;
}

} // namespace hrender::compute
