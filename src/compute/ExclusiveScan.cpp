#include <hrender/compute/ExclusiveScan.hpp>
#include "GpuPass.hpp"
#include "GpuShaders.hpp"

#include <array>
#include <limits>

namespace hrender::compute {
namespace {

using namespace rhi;
using detail::GpuPass;

struct Pipelines {
    std::unique_ptr<ComputePipeline> blocks;
    std::unique_ptr<ComputePipeline> add;
    std::unique_ptr<ComputePipeline> finalize;
};

Result<std::unique_ptr<ComputePipeline>> pipeline(Device& device, const char* shader, std::vector<StorageBindingLayout> layout) {
    return device.createComputePipeline({shader, "csMain", std::move(layout)});
}

uint64_t bytes(uint32_t count) { return uint64_t{count} * sizeof(uint32_t); }

bool storageRange(const Buffer& buffer, uint64_t size) {
    return hasUsage(buffer.descriptor().usage, BufferUsage::Storage) && buffer.descriptor().size >= size;
}

} // namespace

struct GpuExclusiveScan::State {
    rhi::Device* device;
    std::shared_ptr<Pipelines> pipelines;
};

struct ExclusiveScanPlan::State {
    std::shared_ptr<Pipelines> pipelines;
    std::vector<std::unique_ptr<rhi::Buffer>> scratch;
    std::vector<GpuPass> passes;
    uint32_t levels = 0;
};

GpuExclusiveScan::GpuExclusiveScan(std::unique_ptr<State> state) : state_(std::move(state)) {}
GpuExclusiveScan::~GpuExclusiveScan() = default;
ExclusiveScanPlan::ExclusiveScanPlan(std::unique_ptr<State> state) : state_(std::move(state)) {}
ExclusiveScanPlan::~ExclusiveScanPlan() = default;

Result<std::unique_ptr<GpuExclusiveScan>> GpuExclusiveScan::create(rhi::Device& device) {
    const auto& caps = device.capabilities();
    if (caps.maxComputeWorkgroupSizeX < scanWorkgroupSize || caps.maxComputeInvocationsPerWorkgroup < scanWorkgroupSize ||
        caps.maxComputeWorkgroupStorageSize < scanWorkgroupSize * sizeof(uint32_t) || caps.maxStorageBuffersPerShaderStage < 5)
        return Error{ErrorCode::Unsupported, "Device lacks exclusive scan compute capabilities"};
    constexpr auto read = StorageAccess::ReadOnly;
    constexpr auto write = StorageAccess::ReadWrite;
    auto pipelines = std::make_shared<Pipelines>();
    auto blocks = pipeline(device, shaders::scanBlocks, {{0, read, 4}, {1, write, 4}, {2, write, 4}, {3, read, 16}, {4, write, 16}});
    if (!blocks) return blocks.error();
    pipelines->blocks = std::move(blocks).value();
    auto add = pipeline(device, shaders::scanAdd, {{0, write, 4}, {1, read, 4}, {2, read, 16}, {3, write, 16}});
    if (!add) return add.error();
    pipelines->add = std::move(add).value();
    auto finalize = pipeline(device, shaders::scanFinalize, {{0, read, 4}, {1, write, 4}, {2, read, 16}, {3, write, 16}});
    if (!finalize) return finalize.error();
    pipelines->finalize = std::move(finalize).value();
    auto state = std::make_unique<State>(State{&device, std::move(pipelines)});
    return std::unique_ptr<GpuExclusiveScan>(new GpuExclusiveScan(std::move(state)));
}

Result<std::unique_ptr<ExclusiveScanPlan>> GpuExclusiveScan::prepare(const rhi::Buffer& counts, const rhi::Buffer& offsets,
    const rhi::Buffer& status, uint32_t count, uint32_t capacity) const {
    auto& device = *state_->device;
    const uint64_t countBytes = bytes(std::max(count, 1u));
    const uint64_t offsetBytes = (uint64_t{count} + 1) * sizeof(uint32_t);
    if (count == std::numeric_limits<uint32_t>::max() || offsetBytes > device.capabilities().maxStorageBufferBindingSize)
        return Error{ErrorCode::CapacityExceeded, "Exclusive scan N+1 offsets exceed the device or u32 array limit"};
    if (&counts == &offsets || &counts == &status || &offsets == &status || !storageRange(counts, countBytes) ||
        !storageRange(offsets, offsetBytes) || !storageRange(status, sizeof(GpuScanStatus)))
        return Error{ErrorCode::InvalidArgument, "Invalid exclusive scan buffer sizes or usages"};
    auto plan = std::make_unique<ExclusiveScanPlan::State>();
    plan->pipelines = state_->pipelines;

    const std::array<uint32_t, 4> parameters{count, capacity, 0, 0};
    auto params = device.createBuffer({sizeof(parameters), BufferUsage::Storage}, std::as_bytes(std::span(parameters)));
    if (!params) return params.error();
    const auto* paramsBuffer = params.value().get();
    plan->scratch.push_back(std::move(params).value());
    const auto allocate = [&](uint32_t elements) -> Result<const Buffer*> {
        auto buffer = device.createBuffer({bytes(elements), BufferUsage::Storage});
        if (!buffer) return buffer.error();
        const auto* pointer = buffer.value().get();
        plan->scratch.push_back(std::move(buffer).value());
        return pointer;
    };

    struct Level { const Buffer* output; uint32_t count; };
    std::vector<Level> levels;
    const Buffer* input = &counts;
    const Buffer* output = &offsets;
    uint32_t elements = count;
    while (elements) {
        const uint32_t blocks = (elements - 1) / scanWorkgroupSize + 1;
        auto sums = allocate(blocks);
        if (!sums) return sums.error();
        const std::array bindings{BufferBinding{0, input, 0, bytes(elements)}, BufferBinding{1, output, 0, bytes(elements)},
            BufferBinding{2, sums.value(), 0, bytes(blocks)}, BufferBinding{3, paramsBuffer, 0, sizeof(parameters)},
            BufferBinding{4, &status, 0, sizeof(GpuScanStatus)}};
        auto pass = detail::preparePass(device, *plan->pipelines->blocks, bindings, elements, scanWorkgroupSize);
        if (!pass) return pass.error();
        plan->passes.push_back(std::move(pass).value());
        levels.push_back({output, elements});
        if (blocks == 1) break;
        input = sums.value();
        auto parentOutput = allocate(blocks);
        if (!parentOutput) return parentOutput.error();
        output = parentOutput.value();
        elements = blocks;
    }
    plan->levels = static_cast<uint32_t>(levels.size());

    // Propagate already-global parent offsets downwards; each level is a separate GPU pass.
    for (size_t i = levels.size(); i > 1; --i) {
        const auto& parent = levels[i - 1];
        const auto& child = levels[i - 2];
        const std::array bindings{BufferBinding{0, child.output, 0, bytes(child.count)},
            BufferBinding{1, parent.output, 0, bytes(parent.count)}, BufferBinding{2, paramsBuffer, 0, sizeof(parameters)},
            BufferBinding{3, &status, 0, sizeof(GpuScanStatus)}};
        auto pass = detail::preparePass(device, *plan->pipelines->add, bindings, child.count, scanWorkgroupSize);
        if (!pass) return pass.error();
        plan->passes.push_back(std::move(pass).value());
    }

    const std::array finalBindings{BufferBinding{0, &counts, 0, countBytes}, BufferBinding{1, &offsets, 0, offsetBytes},
        BufferBinding{2, paramsBuffer, 0, sizeof(parameters)}, BufferBinding{3, &status, 0, sizeof(GpuScanStatus)}};
    auto finalize = detail::preparePass(device, *plan->pipelines->finalize, finalBindings, 1, 1);
    if (!finalize) return finalize.error();
    plan->passes.push_back(std::move(finalize).value());
    return std::unique_ptr<ExclusiveScanPlan>(new ExclusiveScanPlan(std::move(plan)));
}

Result<void> ExclusiveScanPlan::record(rhi::CommandEncoder& encoder) const {
    for (const auto& pass : state_->passes) {
        if (auto result = pass.record(encoder); !result) return result.error();
    }
    return {};
}

uint32_t ExclusiveScanPlan::levels() const noexcept { return state_->levels; }
uint64_t ExclusiveScanPlan::allocatedBufferBytes() const noexcept {
    uint64_t bytes = 0;
    for (const auto& buffer : state_->scratch) bytes += buffer->descriptor().size;
    return bytes;
}

} // namespace hrender::compute
