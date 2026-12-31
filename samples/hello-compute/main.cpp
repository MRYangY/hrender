#include <hrender/rhi/Device.hpp>
#include "ComputeShader.hpp"

#include "../common/SampleBackend.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

using namespace hrender;
using namespace hrender::rhi;

namespace {

constexpr uint32_t workgroupSize = 64;
constexpr uint32_t guard = 0xDEADBEEFu;

struct DispatchSize { uint32_t x; uint32_t y; uint32_t z; };
struct TestCase { uint32_t count; DispatchSize groups; };

constexpr std::array cases{
    TestCase{0, {0, 1, 1}}, TestCase{1, {1, 1, 1}}, TestCase{63, {1, 1, 1}},
    TestCase{64, {1, 1, 1}}, TestCase{65, {2, 1, 1}}, TestCase{257, {5, 1, 1}},
    TestCase{1025, {3, 3, 2}},
};

std::unique_ptr<Device> device;
std::unique_ptr<ComputePipeline> pipeline;

#ifdef __EMSCRIPTEN__
EM_JS(void, resetReport, (), {
    window.hrenderResult = {status: 'pending'};
    window.hrenderComputeCases = [];
    document.getElementById('status').textContent = 'Running WebGPU compute and readback...';
    document.getElementById('results').replaceChildren();
});

EM_JS(void, publishError, (const char* message), {
    const text = UTF8ToString(message);
    window.hrenderResult = {status: 'error', message: text};
    document.getElementById('status').textContent = text;
    console.error(text);
});

EM_JS(void, publishCase, (uint32_t count, uint32_t x, uint32_t y, uint32_t z, uint32_t compared,
                         uint32_t guardWords, uint32_t checksum, uint32_t first, uint32_t last), {
    const data = {count, groups: [x, y, z], compared, guardWords, checksum: checksum >>> 0,
        first: first >>> 0, last: last >>> 0};
    window.hrenderComputeCases.push(data);
    const row = document.createElement('tr');
    for (const value of [count, x + ' x ' + y + ' x ' + z, compared, guardWords,
                          (checksum >>> 0).toString(16).padStart(8, '0'), 'PASS']) {
        const cell = document.createElement('td');
        cell.textContent = value;
        row.appendChild(cell);
    }
    document.getElementById('results').appendChild(row);
});

EM_JS(void, finishReport, (const char* adapter, double maxStorageBufferSize, uint32_t maxStorageBuffers,
                          uint32_t alignment, uint32_t maxDispatch, uint32_t maxInvocations), {
    window.hrenderResult = {status: 'pass', backend: 'WebGPU', adapter: UTF8ToString(adapter),
        limits: {maxStorageBufferSize, maxStorageBuffers, alignment, maxDispatch, maxInvocations},
        cases: window.hrenderComputeCases};
    document.getElementById('status').textContent = 'PASS | ' + window.hrenderComputeCases.length +
        ' cases | ' + UTF8ToString(adapter) + ' | GPU readback matches CPU reference';
    console.log('HRender GPU compute:', JSON.stringify(window.hrenderResult));
});

#else
void resetReport() {}
void publishError(const char* message) { std::cerr << message << '\n'; }
void publishCase(uint32_t count, uint32_t, uint32_t, uint32_t, uint32_t compared,
                 uint32_t, uint32_t, uint32_t, uint32_t) {
    std::cout << count << " elements, " << compared << " comparisons passed\n";
}
void finishReport(const char* adapter, double, uint32_t, uint32_t, uint32_t, uint32_t) {
    std::cout << "PASS on " << adapter << '\n';
}
#endif

Error validation(std::string message) { return {ErrorCode::Validation, std::move(message)}; }

template<class T>
bool rejected(const Result<T>& result, ErrorCode code) {
    return !result && result.error().code == code;
}

uint32_t inputValue(uint32_t index) {
    if (index == 0) return 0;
    if (index == 1) return std::numeric_limits<uint32_t>::max();
    if (index == 2) return 0x80000000u;
    return (index * 0x9E3779B9u) ^ 0x13579BDFu;
}

uint32_t reference(uint32_t input) { return input * 3u + 7u; }

Result<void> initialize() {
    auto result = createDevice(samples::backend);
    if (!result) return result.error();
    device = std::move(result).value();
    const auto& limits = device->capabilities();
    if (limits.maxComputeInvocationsPerWorkgroup < workgroupSize || limits.maxComputeWorkgroupSizeX < workgroupSize ||
        limits.maxStorageBuffersPerShaderStage < 2 || !limits.minStorageBufferOffsetAlignment ||
        limits.minStorageBufferOffsetAlignment % 4 || limits.maxComputeWorkgroupsPerDimension < 5)
        return Error{ErrorCode::Unsupported, "Device limits are insufficient for Hello Compute"};

    ComputePipelineDesc desc;
    desc.wgsl = computeShader;
    desc.storageBindings = {{0, StorageAccess::ReadOnly, 4}, {1, StorageAccess::ReadWrite, 4}};
    auto created = device->createComputePipeline(desc);
    if (!created) return created.error();
    pipeline = std::move(created).value();

    desc.storageBindings.push_back(desc.storageBindings.front());
    if (!rejected(device->createComputePipeline(desc), ErrorCode::InvalidArgument))
        return validation("Duplicate storage binding layout was accepted");
    if (!rejected(device->createBuffer({4, BufferUsage::Storage | BufferUsage::MapRead}), ErrorCode::InvalidArgument))
        return validation("Storage and MapRead usage combination was accepted");
    return {};
}

Result<void> runCase(TestCase test) {
    const uint32_t payloadCount = std::max(test.count, 1u);
    const uint64_t bindingOffset = device->capabilities().minStorageBufferOffsetAlignment;
    const uint64_t bindingSize = uint64_t{payloadCount} * sizeof(uint32_t);
    const uint32_t prefixWords = static_cast<uint32_t>(bindingOffset / sizeof(uint32_t));
    constexpr uint32_t suffixWords = 2;
    const uint64_t storageSize = bindingOffset + bindingSize + suffixWords * sizeof(uint32_t);
    if (bindingSize > device->capabilities().maxStorageBufferBindingSize)
        return Error{ErrorCode::Unsupported, "Storage binding exceeds device limits"};

    // The upload buffer has a leading canary. Only the actual input range is copied to storage.
    std::vector<uint32_t> uploadValues(payloadCount + 1, guard);
    for (uint32_t i = 0; i < test.count; ++i) uploadValues[i + 1] = inputValue(i);
    auto upload = device->createBuffer({uploadValues.size() * sizeof(uint32_t), BufferUsage::CopySource},
        std::as_bytes(std::span(uploadValues)));
    if (!upload) return upload.error();
    const std::vector<uint32_t> initial(prefixWords + payloadCount + suffixWords, guard);
    const auto initialBytes = std::as_bytes(std::span(initial));
    auto input = device->createBuffer({storageSize, BufferUsage::Storage | BufferUsage::CopyDestination}, initialBytes);
    if (!input) return input.error();
    auto intermediate = device->createBuffer({storageSize, BufferUsage::Storage | BufferUsage::CopySource}, initialBytes);
    if (!intermediate) return intermediate.error();
    auto output = device->createBuffer({storageSize, BufferUsage::Storage | BufferUsage::CopySource}, initialBytes);
    if (!output) return output.error();

    // Explicit nonzero resource offsets and reversed entry order on the second pass.
    const std::array firstBindings{
        BufferBinding{0, input.value().get(), bindingOffset, bindingSize},
        BufferBinding{1, intermediate.value().get(), bindingOffset, bindingSize}};
    const std::array secondBindings{
        BufferBinding{1, output.value().get(), bindingOffset, bindingSize},
        BufferBinding{0, intermediate.value().get(), bindingOffset, bindingSize}};
    auto firstSet = device->createResourceSet(*pipeline, firstBindings);
    if (!firstSet) return firstSet.error();
    auto secondSet = device->createResourceSet(*pipeline, secondBindings);
    if (!secondSet) return secondSet.error();

    auto invalidBindings = firstBindings;
    invalidBindings[0].offset += 1;
    if (!rejected(device->createResourceSet(*pipeline, invalidBindings), ErrorCode::InvalidArgument))
        return validation("Unaligned storage binding was accepted");
    invalidBindings = firstBindings;
    invalidBindings[1].buffer = input.value().get();
    if (!rejected(device->createResourceSet(*pipeline, invalidBindings), ErrorCode::InvalidArgument))
        return validation("Overlapping writable storage binding was accepted");
    invalidBindings = firstBindings;
    invalidBindings[0].buffer = upload.value().get();
    if (!rejected(device->createResourceSet(*pipeline, invalidBindings), ErrorCode::InvalidArgument))
        return validation("A non-storage buffer was bound as storage");

    // Map two separate aligned ranges from the same staging allocation, after one GPU submission.
    constexpr uint64_t firstReadOffset = 8;
    const uint64_t secondReadOffset = (firstReadOffset + storageSize + 7) & ~uint64_t{7};
    auto staging = device->createBuffer({secondReadOffset + storageSize, BufferUsage::CopyDestination | BufferUsage::MapRead});
    if (!staging) return staging.error();

    auto encoder = device->createCommandEncoder();
    if (!encoder) return encoder.error();
    auto& commands = *encoder.value();
    if (!rejected(commands.copyBufferToBuffer(*upload.value(), 1, *input.value(), bindingOffset, bindingSize), ErrorCode::InvalidArgument) ||
        !rejected(commands.copyBufferToBuffer(*upload.value(), 4, *input.value(), bindingOffset, storageSize), ErrorCode::InvalidArgument) ||
        !rejected(commands.copyBufferToBuffer(*input.value(), 0, *staging.value(), 0, 4), ErrorCode::InvalidArgument))
        return validation("Invalid buffer copy was accepted");
    if (auto status = commands.copyBufferToBuffer(*upload.value(), 4, *input.value(), bindingOffset, bindingSize); !status) return status.error();

    auto first = commands.beginComputePass();
    if (!first) return first.error();
    if (!rejected(first.value()->dispatch(1), ErrorCode::InvalidState) ||
        !rejected(commands.finish(), ErrorCode::InvalidState) ||
        !rejected(commands.copyBufferToBuffer(*upload.value(), 4, *input.value(), bindingOffset, bindingSize), ErrorCode::InvalidState))
        return validation("Open compute pass state was not enforced");
    if (auto status = first.value()->setPipeline(*pipeline); !status) return status.error();
    if (!rejected(first.value()->dispatch(1), ErrorCode::InvalidState)) return validation("Missing resource set was accepted");
    if (auto status = first.value()->setResourceSet(*firstSet.value()); !status) return status.error();
    if (!rejected(first.value()->dispatch(device->capabilities().maxComputeWorkgroupsPerDimension + 1), ErrorCode::InvalidArgument))
        return validation("Dispatch exceeding device limits was accepted");
    if (auto status = first.value()->dispatch(test.groups.x, test.groups.y, test.groups.z); !status) return status.error();
    if (auto status = first.value()->end(); !status) return status.error();
    if (!rejected(first.value()->dispatch(1), ErrorCode::InvalidState)) return validation("Dispatch after pass end was accepted");

    // A distinct pass consumes the GPU-produced intermediate buffer with no host synchronization.
    auto second = commands.beginComputePass();
    if (!second) return second.error();
    if (auto status = second.value()->setPipeline(*pipeline); !status) return status.error();
    if (auto status = second.value()->setResourceSet(*secondSet.value()); !status) return status.error();
    if (auto status = second.value()->dispatch(test.groups.x, test.groups.y, test.groups.z); !status) return status.error();
    if (auto status = second.value()->end(); !status) return status.error();

    if (auto status = commands.copyBufferToBuffer(*intermediate.value(), 0, *staging.value(), firstReadOffset, storageSize); !status) return status.error();
    if (auto status = commands.copyBufferToBuffer(*output.value(), 0, *staging.value(), secondReadOffset, storageSize); !status) return status.error();
    auto finished = commands.finish();
    if (!finished) return finished.error();
    if (!rejected(commands.beginComputePass(), ErrorCode::InvalidState)) return validation("Finished encoder was reused");

    auto submitted = device->submit(std::move(finished).value());
    if (!submitted) return submitted.error();
    if (auto status = submitted.value()->wait(); !status) return status.error();
    if (!rejected(device->readBuffer(*staging.value(), 4, 4), ErrorCode::InvalidArgument) ||
        !rejected(device->readBuffer(*output.value()), ErrorCode::InvalidArgument))
        return validation("Invalid readback was accepted");
    auto stageOne = device->readBuffer(*staging.value(), firstReadOffset, storageSize);
    if (!stageOne) return stageOne.error();
    auto stageTwo = device->readBuffer(*staging.value(), secondReadOffset, storageSize);
    if (!stageTwo) return stageTwo.error();

    std::vector<uint32_t> firstValues(initial.size());
    std::vector<uint32_t> secondValues(initial.size());
    std::memcpy(firstValues.data(), stageOne.value().data(), stageOne.value().size());
    std::memcpy(secondValues.data(), stageTwo.value().data(), stageTwo.value().size());
    uint32_t checksum = 0;
    for (uint32_t i = 0; i < initial.size(); ++i) {
        const bool payload = i >= prefixWords && i - prefixWords < test.count;
        const uint32_t expected1 = payload ? reference(uploadValues[i - prefixWords + 1]) : guard;
        const uint32_t expected2 = payload ? reference(expected1) : guard;
        if (firstValues[i] != expected1 || secondValues[i] != expected2)
            return validation("GPU/CPU mismatch at element " + std::to_string(i) + " for length " + std::to_string(test.count));
        if (payload) checksum += secondValues[i];
    }
    const uint32_t guardWords = 2 * (prefixWords + suffixWords + payloadCount - test.count);
    const uint32_t firstValue = secondValues[prefixWords];
    const uint32_t lastValue = secondValues[prefixWords + payloadCount - 1];
    publishCase(test.count, test.groups.x, test.groups.y, test.groups.z, 2 * test.count, guardWords, checksum, firstValue, lastValue);
    return {};
}

} // namespace

extern "C" HRENDER_SAMPLE_EXPORT int hrender_compute_run() {
    resetReport();
    if (!device || !pipeline) {
        publishError("Hello Compute has not been initialized");
        return 1;
    }
    for (auto test : cases) {
        if (auto status = runCase(test); !status) {
            publishError(status.error().message.c_str());
            return 1;
        }
    }
    const auto& limits = device->capabilities();
    finishReport(limits.adapterDescription.c_str(), static_cast<double>(limits.maxStorageBufferBindingSize),
        limits.maxStorageBuffersPerShaderStage, limits.minStorageBufferOffsetAlignment,
        limits.maxComputeWorkgroupsPerDimension, limits.maxComputeInvocationsPerWorkgroup);
    return 0;
}

int main() {
    if (auto status = initialize(); !status) {
        publishError(status.error().message.c_str());
        return 1;
    }
    return hrender_compute_run();
}
