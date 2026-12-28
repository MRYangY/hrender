#pragma once

#include <hrender/core/Result.hpp>
#include <hrender/core/Types.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace hrender::rhi {

enum class Backend { WebGPU, Vulkan, OpenGL, OpenGLES };
enum class TextureFormat { RGBA8Unorm, BGRA8Unorm, RGBA32Float };
enum class TextureUsage : uint32_t {
    RenderAttachment = 1 << 0, CopySource = 1 << 1, CopyDestination = 1 << 2,
    Storage = 1 << 3, Sampled = 1 << 4,
};

constexpr TextureUsage operator|(TextureUsage left, TextureUsage right) noexcept {
    return static_cast<TextureUsage>(static_cast<uint32_t>(left) | static_cast<uint32_t>(right));
}

constexpr bool hasUsage(TextureUsage value, TextureUsage usage) noexcept {
    return (static_cast<uint32_t>(value) & static_cast<uint32_t>(usage)) == static_cast<uint32_t>(usage);
}

constexpr uint32_t texelBytes(TextureFormat format) noexcept {
    switch (format) {
    case TextureFormat::RGBA8Unorm:
    case TextureFormat::BGRA8Unorm: return 4;
    case TextureFormat::RGBA32Float: return 16;
    }
    return 0;
}
enum class VertexFormat { Float32x2, Float32x3, Float32x4 };
enum class BufferUsage : uint32_t {
    Vertex = 1 << 0, CopySource = 1 << 1, CopyDestination = 1 << 2, MapRead = 1 << 3,
    Storage = 1 << 4,
};

constexpr BufferUsage operator|(BufferUsage left, BufferUsage right) noexcept {
    return static_cast<BufferUsage>(static_cast<uint32_t>(left) | static_cast<uint32_t>(right));
}

constexpr bool hasUsage(BufferUsage value, BufferUsage usage) noexcept {
    return (static_cast<uint32_t>(value) & static_cast<uint32_t>(usage)) == static_cast<uint32_t>(usage);
}

using hrender::Extent2D;
struct Color { double r; double g; double b; double a; };
struct Capabilities {
    Backend backend;
    uint64_t maxBufferSize;
    uint32_t maxTextureDimension2D;
    std::string adapterDescription;
    uint64_t maxStorageBufferBindingSize = 0;
    uint32_t maxStorageBuffersPerShaderStage = 0;
    uint32_t minStorageBufferOffsetAlignment = 0;
    uint32_t maxComputeInvocationsPerWorkgroup = 0;
    uint32_t maxComputeWorkgroupSizeX = 0;
    uint32_t maxComputeWorkgroupSizeY = 0;
    uint32_t maxComputeWorkgroupSizeZ = 0;
    uint32_t maxComputeWorkgroupsPerDimension = 0;
    uint32_t maxComputeWorkgroupStorageSize = 0;
    uint32_t maxStorageTexturesPerShaderStage = 0;
    uint32_t maxSampledTexturesPerShaderStage = 0;
};

struct BufferDesc { uint64_t size; BufferUsage usage; };
struct TextureDesc { Extent2D extent; TextureFormat format; TextureUsage usage; };
struct VertexAttribute { uint32_t location; VertexFormat format; uint64_t offset; };
struct GraphicsPipelineDesc {
    std::string wgsl;
    std::string vertexEntry = "vsMain";
    std::string fragmentEntry = "fsMain";
    TextureFormat colorFormat = TextureFormat::RGBA8Unorm;
    uint64_t vertexStride = 0;
    std::vector<VertexAttribute> attributes;
};

enum class StorageAccess { ReadOnly, ReadWrite };

struct StorageBindingLayout {
    uint32_t binding;
    StorageAccess access;
    uint64_t minBindingSize = 4;
};

// Write-only storage texture and unfiltered sampled texture (textureLoad) in group 0.
struct StorageTextureBindingLayout { uint32_t binding; TextureFormat format; };
struct SampledTextureBindingLayout { uint32_t binding; TextureFormat format; };

struct ComputePipelineDesc {
    std::string wgsl;
    std::string entry = "csMain";
    // One explicit resource set (group 0). Each binding has an access and minimum size.
    std::vector<StorageBindingLayout> storageBindings;
    std::vector<StorageTextureBindingLayout> storageTextures;
    std::vector<SampledTextureBindingLayout> sampledTextures;
};

class Buffer {
public:
    virtual ~Buffer() = default;
    virtual const BufferDesc& descriptor() const noexcept = 0;
};

struct BufferBinding {
    uint32_t binding;
    const Buffer* buffer;
    uint64_t offset;
    uint64_t size;
};

class Texture {
public:
    virtual ~Texture() = default;
    virtual Extent2D extent() const noexcept = 0;
    virtual TextureFormat format() const noexcept = 0;
    virtual TextureUsage usage() const noexcept = 0;
};

struct TextureBinding { uint32_t binding; const Texture* texture; };

class GraphicsPipeline {
public:
    virtual ~GraphicsPipeline() = default;
};

class ComputePipeline {
public:
    virtual ~ComputePipeline() = default;
};

class ResourceSet {
public:
    virtual ~ResourceSet() = default;
};

class RenderPassEncoder {
public:
    virtual ~RenderPassEncoder() = default;
    virtual Result<void> setPipeline(const GraphicsPipeline& pipeline) = 0;
    virtual Result<void> setVertexBuffer(const Buffer& buffer) = 0;
    virtual Result<void> draw(uint32_t vertexCount) = 0;
    virtual Result<void> end() = 0;
};

class ComputePassEncoder {
public:
    virtual ~ComputePassEncoder() = default;
    virtual Result<void> setPipeline(const ComputePipeline& pipeline) = 0;
    virtual Result<void> setResourceSet(const ResourceSet& resources) = 0;
    virtual Result<void> dispatch(uint32_t x, uint32_t y = 1, uint32_t z = 1) = 0;
    virtual Result<void> end() = 0;
};

class CommandBuffer {
public:
    virtual ~CommandBuffer() = default;
};

class SubmissionToken {
public:
    virtual ~SubmissionToken() = default;
    // Nonblocking: pending is false, completion/error is reported only after GPU work completes.
    virtual Result<bool> poll() const = 0;
    virtual std::optional<double> completionLatencyMs() const noexcept = 0;
    // Keep high-level resources alive even if the public submission token is dropped.
    virtual void retainUntilComplete(std::shared_ptr<void> resource) = 0;
    // Optional completion wait. A normal rendering frame need not call this.
    virtual Result<void> wait() = 0;
};

class ReadbackTicket {
public:
    virtual ~ReadbackTicket() = default;
    // A successful pending poll contains no vector. Ready data is transferred once.
    virtual Result<std::optional<std::vector<std::byte>>> poll() = 0;
    virtual Result<std::vector<std::byte>> wait() = 0;
    virtual void cancel() noexcept = 0;
};

class CommandEncoder {
public:
    virtual ~CommandEncoder() = default;
    virtual Result<std::unique_ptr<RenderPassEncoder>> beginRenderPass(const Texture& target, Color clear) = 0;
    virtual Result<std::unique_ptr<ComputePassEncoder>> beginComputePass() = 0;
    // Distinct buffers, explicit byte ranges; all offsets and size are multiples of four.
    virtual Result<void> copyBufferToBuffer(const Buffer& source, uint64_t sourceOffset,
        const Buffer& destination, uint64_t destinationOffset, uint64_t size) = 0;
    // Full texture copy, tightly packed rows padded to 256-byte alignment.
    virtual Result<void> copyTextureToBuffer(const Texture& source, const Buffer& destination,
                                             uint32_t bytesPerRow) = 0;
    virtual Result<void> copyBufferToTexture(const Buffer& source, const Texture& destination,
                                             uint32_t bytesPerRow) = 0;
    virtual Result<std::unique_ptr<CommandBuffer>> finish() = 0;
};

class Device {
public:
    virtual ~Device() = default;
    virtual const Capabilities& capabilities() const noexcept = 0;
    virtual Result<void> health() const = 0;
    virtual Result<std::unique_ptr<Buffer>> createBuffer(BufferDesc desc,
        std::span<const std::byte> initialData = {}) = 0;
    // Ordered queue write into CopyDestination buffer, 4-byte aligned range.
    virtual Result<void> writeBuffer(const Buffer& buffer, uint64_t offset, std::span<const std::byte> data) = 0;
    virtual Result<std::unique_ptr<Texture>> createTexture(TextureDesc desc) = 0;
    virtual Result<std::unique_ptr<GraphicsPipeline>> createGraphicsPipeline(const GraphicsPipelineDesc& desc) = 0;
    virtual Result<std::unique_ptr<ComputePipeline>> createComputePipeline(const ComputePipelineDesc& desc) = 0;
    virtual Result<std::unique_ptr<ResourceSet>> createResourceSet(const ComputePipeline& pipeline,
        std::span<const BufferBinding> bindings, std::span<const TextureBinding> textures = {}) = 0;
    virtual Result<std::unique_ptr<CommandEncoder>> createCommandEncoder() = 0;
    virtual Result<std::unique_ptr<SubmissionToken>> submit(std::unique_ptr<CommandBuffer> commands) = 0;
    virtual Result<std::unique_ptr<ReadbackTicket>> beginReadBuffer(Buffer& buffer, uint64_t offset, uint64_t size) = 0;
    // Explicit diagnostic operation. On the Web this suspends via Asyncify and
    // resumes after GPU completion, yielding control to the browser.
    Result<std::vector<std::byte>> readBuffer(Buffer& buffer) {
        return readBuffer(buffer, 0, buffer.descriptor().size);
    }
    Result<std::vector<std::byte>> readBuffer(Buffer& buffer, uint64_t offset, uint64_t size) {
        auto ticket = beginReadBuffer(buffer, offset, size);
        if (!ticket) return ticket.error();
        return ticket.value()->wait();
    }
};

// Browser creation is an asynchronous operation from the host's perspective.
// Native or unbuilt backends return Unsupported.
Result<std::unique_ptr<Device>> createDevice(Backend backend);

} // namespace hrender::rhi
