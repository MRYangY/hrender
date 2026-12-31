#include "Vulkan.hpp"
#include "VulkanShaders.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <deque>
#include <limits>
#include <set>

namespace hrender::rhi::vulkan {
namespace {

using Clock = std::chrono::steady_clock;

struct Context {
    VkInstance instance{};
    VkDevice device{};
    VkPhysicalDevice physical{};
    VkQueue queue{};
    VkSurfaceKHR window{};
    uint32_t family{};
    VkPhysicalDeviceMemoryProperties memory{};
    Capabilities capabilities{};
    bool lost{};

    ~Context() {
        if (device) vkDestroyDevice(device, nullptr);
        if (window) vkDestroySurfaceKHR(instance, window, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
    }
};

void require(bool condition, const char* message, ErrorCode code = ErrorCode::InvalidArgument) {
    if (!condition) throw Error{code, message};
}

void check(VkResult result, const char* operation, Context* context = nullptr) {
    if (result == VK_SUCCESS) return;
    if (result == VK_ERROR_DEVICE_LOST && context) context->lost = true;
    const auto code = result == VK_ERROR_DEVICE_LOST ? ErrorCode::DeviceLost :
        result == VK_ERROR_OUT_OF_DEVICE_MEMORY || result == VK_ERROR_OUT_OF_HOST_MEMORY ?
        ErrorCode::CapacityExceeded : ErrorCode::BackendError;
    throw Error{code, std::string(operation) + " failed (VkResult " + std::to_string(result) + ")"};
}

template<class F, class T = std::invoke_result_t<F>>
Result<T> attempt(F&& action) {
    try {
        if constexpr (std::is_void_v<T>) {
            action();
            return {};
        } else {
            return action();
        }
    } catch (const Error& error) {
        return error;
    }
}

uint32_t memoryType(const Context& context, uint32_t mask, VkMemoryPropertyFlags flags) {
    for (uint32_t i = 0; i < context.memory.memoryTypeCount; ++i)
        if ((mask & (1u << i)) && (context.memory.memoryTypes[i].propertyFlags & flags) == flags)
            return i;
    throw Error{ErrorCode::Unsupported, "No compatible Vulkan memory type"};
}

bool contains(uint64_t capacity, uint64_t offset, uint64_t size) {
    return size && offset <= capacity && size <= capacity - offset;
}

VkFormat nativeFormat(TextureFormat format) {
    switch (format) {
    case TextureFormat::RGBA8Unorm: return VK_FORMAT_R8G8B8A8_UNORM;
    case TextureFormat::BGRA8Unorm: return VK_FORMAT_B8G8R8A8_UNORM;
    case TextureFormat::RGBA32Float: return VK_FORMAT_R32G32B32A32_SFLOAT;
    }
    throw Error{ErrorCode::InvalidArgument, "Unknown texture format"};
}

struct BufferData {
    std::shared_ptr<Context> ctx;
    VkBuffer handle{};
    VkDeviceMemory memory{};
    BufferDesc desc{};

    ~BufferData() {
        vkDestroyBuffer(ctx->device, handle, nullptr);
        vkFreeMemory(ctx->device, memory, nullptr);
    }
};

struct VulkanBuffer final : Buffer {
    std::shared_ptr<BufferData> data;
    explicit VulkanBuffer(std::shared_ptr<BufferData> value) : data(std::move(value)) {}
    const BufferDesc& descriptor() const noexcept override { return data->desc; }
};

struct ImageData {
    std::shared_ptr<Context> ctx;
    VkImage handle{};
    VkDeviceMemory memory{};
    VkImageView view{};
    TextureDesc desc{};

    ~ImageData() {
        vkDestroyImageView(ctx->device, view, nullptr);
        vkDestroyImage(ctx->device, handle, nullptr);
        vkFreeMemory(ctx->device, memory, nullptr);
    }
};

struct SurfaceFrame {
    bool active = true;
    bool submitted{};
};

struct VulkanTexture final : Texture {
    std::shared_ptr<ImageData> data;
    std::shared_ptr<SurfaceFrame> frame;
    explicit VulkanTexture(std::shared_ptr<ImageData> value, std::shared_ptr<SurfaceFrame> acquired = {})
        : data(std::move(value)), frame(std::move(acquired)) {}
    Extent2D extent() const noexcept override { return data->desc.extent; }
    TextureFormat format() const noexcept override { return data->desc.format; }
    TextureUsage usage() const noexcept override { return data->desc.usage; }
};

struct PipelineData {
    std::shared_ptr<Context> ctx;
    VkDescriptorSetLayout setLayout{};
    VkPipelineLayout layout{};
    VkPipeline handle{};
    VkRenderPass renderPass{};
    TextureFormat colorFormat{};
    uint64_t vertexStride{};
    ComputePipelineDesc compute;

    ~PipelineData() {
        vkDestroyPipeline(ctx->device, handle, nullptr);
        vkDestroyRenderPass(ctx->device, renderPass, nullptr);
        vkDestroyPipelineLayout(ctx->device, layout, nullptr);
        vkDestroyDescriptorSetLayout(ctx->device, setLayout, nullptr);
    }
};

struct VulkanComputePipeline final : ComputePipeline {
    std::shared_ptr<PipelineData> data;
    explicit VulkanComputePipeline(std::shared_ptr<PipelineData> value) : data(std::move(value)) {}
};

struct VulkanGraphicsPipeline final : GraphicsPipeline {
    std::shared_ptr<PipelineData> data;
    explicit VulkanGraphicsPipeline(std::shared_ptr<PipelineData> value) : data(std::move(value)) {}
};

struct SetData {
    std::shared_ptr<PipelineData> pipeline;
    VkDescriptorPool pool{};
    VkDescriptorSet set{};
    std::vector<std::shared_ptr<void>> resources;

    ~SetData() { vkDestroyDescriptorPool(pipeline->ctx->device, pool, nullptr); }
};

struct VulkanResourceSet final : ResourceSet {
    std::shared_ptr<SetData> data;
    explicit VulkanResourceSet(std::shared_ptr<SetData> value) : data(std::move(value)) {}
};

template<class Native, class Public>
const Native& owned(const Public& object, const Context& context) {
    const auto* result = dynamic_cast<const Native*>(&object);
    require(result && result->data->ctx.get() == &context, "Resource belongs to another device");
    return *result;
}

struct Commands final : CommandBuffer {
    std::shared_ptr<Context> ctx;
    VkCommandPool pool{};
    VkCommandBuffer handle{};
    std::vector<std::shared_ptr<void>> resources;
    std::vector<std::shared_ptr<SurfaceFrame>> frames;
    std::vector<VkFramebuffer> framebuffers;
    std::vector<VkRenderPass> renderPasses;
    bool passOpen{};
    bool recording{true};

    explicit Commands(std::shared_ptr<Context> context) : ctx(std::move(context)) {}
    void use(const VulkanTexture& texture) {
        if (texture.frame) {
            require(texture.frame->active, "Vulkan surface frame expired", ErrorCode::InvalidState);
            frames.push_back(texture.frame);
        }
    }
    ~Commands() override {
        vkDestroyCommandPool(ctx->device, pool, nullptr);
        for (auto framebuffer : framebuffers) vkDestroyFramebuffer(ctx->device, framebuffer, nullptr);
        for (auto pass : renderPasses) vkDestroyRenderPass(ctx->device, pass, nullptr);
    }
};

void barrier(VkCommandBuffer commands) {
    // One queue and GENERAL image layouts allow a conservative dependency between RHI operations.
    const VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
        VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        0, 1, &memory, 0, nullptr, 0, nullptr);
}

std::unique_ptr<Commands> beginCommands(std::shared_ptr<Context> context) {
    auto commands = std::make_unique<Commands>(std::move(context));
    auto& ctx = *commands->ctx;
    const VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
        VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, ctx.family};
    check(vkCreateCommandPool(ctx.device, &pool, nullptr, &commands->pool), "vkCreateCommandPool", &ctx);
    const VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
        commands->pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    check(vkAllocateCommandBuffers(ctx.device, &alloc, &commands->handle), "vkAllocateCommandBuffers", &ctx);
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
        VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    check(vkBeginCommandBuffer(commands->handle, &begin), "vkBeginCommandBuffer", &ctx);
    barrier(commands->handle);
    return commands;
}

struct Submission {
    std::shared_ptr<Context> ctx;
    std::unique_ptr<CommandBuffer> commands;
    VkFence fence{};
    Clock::time_point started = Clock::now();
    std::optional<double> latency;
    std::vector<std::shared_ptr<void>> retained;
    bool submitted{};

    ~Submission() { vkDestroyFence(ctx->device, fence, nullptr); }

    bool complete(bool wait) {
        if (latency) return true;
        auto result = wait ? vkWaitForFences(ctx->device, 1, &fence, VK_TRUE, UINT64_MAX) :
            vkGetFenceStatus(ctx->device, fence);
        if (result == VK_NOT_READY) return false;
        check(result, "Vulkan submission fence", ctx.get());
        latency = std::chrono::duration<double, std::milli>(Clock::now() - started).count();
        commands.reset();
        retained.clear();
        return true;
    }
};

struct Token final : SubmissionToken {
    std::shared_ptr<Submission> submission;
    explicit Token(std::shared_ptr<Submission> value) : submission(std::move(value)) {}
    Result<bool> poll() const override { return attempt([&] { return submission->complete(false); }); }
    std::optional<double> completionLatencyMs() const noexcept override { return submission->latency; }
    void retainUntilComplete(std::shared_ptr<void> resource) override {
        if (!submission->latency) submission->retained.push_back(std::move(resource));
    }
    Result<void> wait() override { return attempt([&] { submission->complete(true); }); }
};

struct Readback final : ReadbackTicket {
    std::shared_ptr<BufferData> buffer;
    std::shared_ptr<Submission> dependency;
    uint64_t offset;
    uint64_t size;
    bool cancelled{};
    bool consumed{};

    Readback(std::shared_ptr<BufferData> source, std::shared_ptr<Submission> last, uint64_t start, uint64_t bytes)
        : buffer(std::move(source)), dependency(std::move(last)), offset(start), size(bytes) {}

    std::optional<std::vector<std::byte>> take(bool wait) {
        require(!cancelled, "Readback cancelled", ErrorCode::Cancelled);
        require(!consumed, "Readback already consumed", ErrorCode::InvalidState);
        require(!buffer->ctx->lost, "Vulkan device lost", ErrorCode::DeviceLost);
        if (dependency && !dependency->complete(wait)) return {};
        std::vector<std::byte> result(static_cast<size_t>(size));
        void* mapped{};
        auto& ctx = *buffer->ctx;
        check(vkMapMemory(ctx.device, buffer->memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory", &ctx);
        std::memcpy(result.data(), static_cast<const std::byte*>(mapped) + offset, result.size());
        vkUnmapMemory(ctx.device, buffer->memory);
        consumed = true;
        return result;
    }

    Result<std::optional<std::vector<std::byte>>> poll() override { return attempt([&] { return take(false); }); }
    Result<std::vector<std::byte>> wait() override { return attempt([&] { return std::move(take(true)).value(); }); }
    void cancel() noexcept override { cancelled = true; }
};

struct ComputePass final : ComputePassEncoder {
    std::shared_ptr<Commands> commands;
    std::shared_ptr<PipelineData> pipeline;
    bool bound{};
    bool ended{};
    explicit ComputePass(std::shared_ptr<Commands> source) : commands(std::move(source)) {}

    void active() const { require(!ended && commands->recording, "Compute pass ended", ErrorCode::InvalidState); }
    Result<void> setPipeline(const ComputePipeline& value) override {
        return attempt([&] {
            active();
            pipeline = owned<VulkanComputePipeline>(value, *commands->ctx).data;
            commands->resources.push_back(pipeline);
            vkCmdBindPipeline(commands->handle, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline->handle);
            bound = !pipeline->setLayout;
        });
    }
    Result<void> setResourceSet(const ResourceSet& value) override {
        return attempt([&] {
            active();
            auto* native = dynamic_cast<const VulkanResourceSet*>(&value);
            require(native && pipeline && native->data->pipeline == pipeline, "Compute resource set does not match pipeline");
            commands->resources.push_back(native->data);
            vkCmdBindDescriptorSets(commands->handle, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline->layout,
                0, 1, &native->data->set, 0, nullptr);
            bound = true;
        });
    }
    Result<void> dispatch(uint32_t x, uint32_t y, uint32_t z) override {
        return attempt([&] {
            active();
            require(bound, "Compute pipeline or resources missing", ErrorCode::InvalidState);
            const auto limit = commands->ctx->capabilities.maxComputeWorkgroupsPerDimension;
            require(x <= limit && y <= limit && z <= limit, "Dispatch exceeds device limits");
            if (x && y && z) {
                barrier(commands->handle);
                vkCmdDispatch(commands->handle, x, y, z);
            }
        });
    }
    Result<void> end() override {
        return attempt([&] {
            active();
            ended = true;
            commands->passOpen = false;
        });
    }
};

VkRenderPass renderPass(Context& ctx, TextureFormat format) {
    VkAttachmentDescription attachment{};
    attachment.format = nativeFormat(format);
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = VK_IMAGE_LAYOUT_GENERAL;
    attachment.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
    const VkAttachmentReference color{0, VK_IMAGE_LAYOUT_GENERAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color;
    const VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, nullptr, 0,
        1, &attachment, 1, &subpass, 0, nullptr};
    VkRenderPass pass{};
    check(vkCreateRenderPass(ctx.device, &info, nullptr, &pass), "vkCreateRenderPass", &ctx);
    return pass;
}

struct RenderPass final : RenderPassEncoder {
    std::shared_ptr<Commands> commands;
    TextureFormat format;
    bool ended{};
    uint64_t stride{};
    uint64_t vertexBytes{};

    RenderPass(std::shared_ptr<Commands> source, TextureFormat targetFormat)
        : commands(std::move(source)), format(targetFormat) {}
    void active() const { require(!ended && commands->recording, "Render pass ended", ErrorCode::InvalidState); }
    Result<void> setPipeline(const GraphicsPipeline& value) override {
        return attempt([&] {
            active();
            const auto& native = owned<VulkanGraphicsPipeline>(value, *commands->ctx);
            require(native.data->colorFormat == format, "Render pipeline format mismatch");
            commands->resources.push_back(native.data);
            vkCmdBindPipeline(commands->handle, VK_PIPELINE_BIND_POINT_GRAPHICS, native.data->handle);
            stride = native.data->vertexStride;
        });
    }
    Result<void> setVertexBuffer(const Buffer& value) override {
        return attempt([&] {
            active();
            const auto& native = owned<VulkanBuffer>(value, *commands->ctx);
            require(hasUsage(native.descriptor().usage, BufferUsage::Vertex), "Buffer has no Vertex usage");
            commands->resources.push_back(native.data);
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(commands->handle, 0, 1, &native.data->handle, &offset);
            vertexBytes = native.descriptor().size;
        });
    }
    Result<void> draw(uint32_t count) override {
        return attempt([&] {
            active();
            require(stride && vertexBytes, "Render pipeline or vertex buffer missing", ErrorCode::InvalidState);
            require(count && count <= vertexBytes / stride, "Draw exceeds Vulkan vertex buffer");
            vkCmdDraw(commands->handle, count, 1, 0, 0);
        });
    }
    Result<void> end() override {
        return attempt([&] {
            active();
            vkCmdEndRenderPass(commands->handle);
            ended = true;
            commands->passOpen = false;
        });
    }
};

struct Recorded final : CommandBuffer {
    std::shared_ptr<Commands> commands;
    explicit Recorded(std::shared_ptr<Commands> value) : commands(std::move(value)) {}
};

struct Encoder final : CommandEncoder {
    std::shared_ptr<Commands> commands;
    explicit Encoder(std::shared_ptr<Commands> value) : commands(std::move(value)) {}
    void available() const {
        require(commands->recording && !commands->passOpen, "Encoder finished or pass is open", ErrorCode::InvalidState);
    }
    Result<std::unique_ptr<RenderPassEncoder>> beginRenderPass(const Texture& target, Color clear) override {
        return attempt([&]() -> std::unique_ptr<RenderPassEncoder> {
            available();
            auto& ctx = *commands->ctx;
            const auto& native = owned<VulkanTexture>(target, ctx);
            commands->use(native);
            auto image = native.data;
            require(hasUsage(target.usage(), TextureUsage::RenderAttachment), "Texture has no RenderAttachment usage");
            VkRenderPass pass = renderPass(ctx, target.format());
            commands->renderPasses.push_back(pass);
            const auto [width, height] = target.extent();
            const VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0,
                pass, 1, &image->view, width, height, 1};
            VkFramebuffer framebuffer{};
            check(vkCreateFramebuffer(ctx.device, &info, nullptr, &framebuffer), "vkCreateFramebuffer", &ctx);
            commands->framebuffers.push_back(framebuffer);
            commands->resources.push_back(image);
            VkClearValue value{};
            value.color = {{float(clear.r), float(clear.g), float(clear.b), float(clear.a)}};
            const VkRect2D area{{0, 0}, {width, height}};
            const VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, pass, framebuffer, area, 1, &value};
            barrier(commands->handle);
            vkCmdBeginRenderPass(commands->handle, &begin, VK_SUBPASS_CONTENTS_INLINE);
            const VkViewport viewport{0, float(height), float(width), -float(height), 0, 1};
            vkCmdSetViewport(commands->handle, 0, 1, &viewport);
            vkCmdSetScissor(commands->handle, 0, 1, &area);
            commands->passOpen = true;
            return std::make_unique<RenderPass>(commands, target.format());
        });
    }
    Result<std::unique_ptr<ComputePassEncoder>> beginComputePass() override {
        return attempt([&]() -> std::unique_ptr<ComputePassEncoder> {
            available();
            commands->passOpen = true;
            return std::make_unique<ComputePass>(commands);
        });
    }
    Result<void> copyBufferToBuffer(const Buffer& source, uint64_t start, const Buffer& destination,
                                   uint64_t offset, uint64_t size) override {
        return attempt([&] {
            available();
            const auto src = owned<VulkanBuffer>(source, *commands->ctx).data;
            const auto dst = owned<VulkanBuffer>(destination, *commands->ctx).data;
            require(src != dst && hasUsage(src->desc.usage, BufferUsage::CopySource) &&
                hasUsage(dst->desc.usage, BufferUsage::CopyDestination) && (start | offset | size) % 4 == 0 &&
                contains(src->desc.size, start, size) && contains(dst->desc.size, offset, size), "Invalid buffer copy");
            const VkBufferCopy region{start, offset, size};
            commands->resources.push_back(src);
            commands->resources.push_back(dst);
            barrier(commands->handle);
            vkCmdCopyBuffer(commands->handle, src->handle, dst->handle, 1, &region);
        });
    }
    void copyImage(const Texture& texture, const Buffer& buffer, uint32_t bytesPerRow, bool toImage) {
        available();
        const auto& native = owned<VulkanTexture>(texture, *commands->ctx);
        commands->use(native);
        auto image = native.data;
        auto linear = owned<VulkanBuffer>(buffer, *commands->ctx).data;
        const auto [width, height] = texture.extent();
        const auto texel = texelBytes(texture.format());
        require(hasUsage(texture.usage(), toImage ? TextureUsage::CopyDestination : TextureUsage::CopySource) &&
            hasUsage(linear->desc.usage, toImage ? BufferUsage::CopySource : BufferUsage::CopyDestination) &&
            bytesPerRow % 256 == 0 && bytesPerRow >= uint64_t(width) * texel &&
            contains(linear->desc.size, 0, uint64_t(bytesPerRow) * (height - 1) + uint64_t(width) * texel),
            "Invalid texture copy");
        const VkBufferImageCopy region{0, bytesPerRow / texel, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            {0, 0, 0}, {width, height, 1}};
        commands->resources.push_back(linear);
        commands->resources.push_back(image);
        barrier(commands->handle);
        if (toImage) {
            vkCmdCopyBufferToImage(commands->handle, linear->handle, image->handle, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        } else
            vkCmdCopyImageToBuffer(commands->handle, image->handle, VK_IMAGE_LAYOUT_GENERAL, linear->handle, 1, &region);
    }
    Result<void> copyTextureToBuffer(const Texture& source, const Buffer& destination, uint32_t bytesPerRow) override {
        return attempt([&] { copyImage(source, destination, bytesPerRow, false); });
    }
    Result<void> copyBufferToTexture(const Buffer& source, const Texture& destination, uint32_t bytesPerRow) override {
        return attempt([&] { copyImage(destination, source, bytesPerRow, true); });
    }
    Result<std::unique_ptr<CommandBuffer>> finish() override {
        return attempt([&]() -> std::unique_ptr<CommandBuffer> {
            available();
            check(vkEndCommandBuffer(commands->handle), "vkEndCommandBuffer", commands->ctx.get());
            commands->recording = false;
            return std::make_unique<Recorded>(commands);
        });
    }
};

std::shared_ptr<BufferData> allocateBuffer(std::shared_ptr<Context> ctx, BufferDesc desc,
                                           VkBufferUsageFlags usage, VkMemoryPropertyFlags flags) {
    auto buffer = std::make_shared<BufferData>();
    buffer->ctx = std::move(ctx);
    buffer->desc = desc;
    const auto device = buffer->ctx->device;
    const VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, desc.size, usage};
    check(vkCreateBuffer(device, &info, nullptr, &buffer->handle), "vkCreateBuffer", buffer->ctx.get());
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device, buffer->handle, &requirements);
    const VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, requirements.size,
        memoryType(*buffer->ctx, requirements.memoryTypeBits, flags)};
    check(vkAllocateMemory(device, &allocation, nullptr, &buffer->memory), "vkAllocateMemory", buffer->ctx.get());
    check(vkBindBufferMemory(device, buffer->handle, buffer->memory, 0), "vkBindBufferMemory", buffer->ctx.get());
    return buffer;
}

struct ShaderModule {
    Context& ctx;
    VkShaderModule handle{};
    std::span<const uint32_t> code;

    ShaderModule(Context& context, std::string_view wgsl) : ctx(context), code(shaders::vulkanSpirv(wgsl)) {
        require(!code.empty(), "Vulkan shader must be compiled into the application", ErrorCode::Unsupported);
        const VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0,
            code.size_bytes(), code.data()};
        check(vkCreateShaderModule(ctx.device, &info, nullptr, &handle), "vkCreateShaderModule", &ctx);
    }
    ~ShaderModule() { vkDestroyShaderModule(ctx.device, handle, nullptr); }
    ShaderModule(const ShaderModule&) = delete;
    ShaderModule& operator=(const ShaderModule&) = delete;

    void requireEntry(std::string_view name, uint32_t executionModel) const {
        for (size_t offset = 5; offset < code.size();) {
            const auto words = code[offset] >> 16;
            if ((code[offset] & 0xffff) == 15 && code[offset + 1] == executionModel) { // OpEntryPoint
                const auto* first = reinterpret_cast<const char*>(code.data() + offset + 3);
                const auto* end = static_cast<const char*>(std::memchr(first, 0, (words - 3) * sizeof(uint32_t)));
                if (end && std::string_view(first, end) == name) return;
            }
            offset += words;
        }
        throw Error{ErrorCode::InvalidArgument, "Vulkan shader entry point does not exist for this stage"};
    }
};

void imageBarrier(VkCommandBuffer command, VkImage image, VkImageLayout before, VkImageLayout after,
                  VkAccessFlags source, VkAccessFlags destination) {
    const VkImageMemoryBarrier transition{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, source, destination,
        before, after, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image,
        {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        0, 0, nullptr, 0, nullptr, 1, &transition);
}

constexpr VkMemoryPropertyFlags hostMemory =
    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

struct VulkanDevice final : Device {
    std::shared_ptr<Context> ctx;
    std::deque<std::shared_ptr<Submission>> pending;

    explicit VulkanDevice(std::shared_ptr<Context> context) : ctx(std::move(context)) {}
    ~VulkanDevice() override {
        vkDeviceWaitIdle(ctx->device);
    }

    const Capabilities& capabilities() const noexcept override { return ctx->capabilities; }
    Result<void> health() const override {
        if (ctx->lost) return Error{ErrorCode::DeviceLost, "Vulkan device lost"};
        return {};
    }

    void reap() {
        require(!ctx->lost, "Vulkan device lost", ErrorCode::DeviceLost);
        while (!pending.empty() && pending.front()->complete(false)) pending.pop_front();
    }

    std::shared_ptr<Submission> enqueue(std::unique_ptr<CommandBuffer> owner, VkCommandBuffer command,
                                        VkSemaphore wait = {}, VkSemaphore signal = {}) {
        reap();
        auto result = std::make_shared<Submission>();
        result->ctx = ctx;
        result->commands = std::move(owner);
        const VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, 0};
        check(vkCreateFence(ctx->device, &fence, nullptr, &result->fence), "vkCreateFence", ctx.get());
        const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        const VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, wait ? 1u : 0u, &wait, &stage,
            1, &command, signal ? 1u : 0u, &signal};
        pending.push_back(result);
        const auto submitted = vkQueueSubmit(ctx->queue, 1, &info, result->fence);
        if (submitted != VK_SUCCESS) pending.pop_back();
        check(submitted, "vkQueueSubmit", ctx.get());
        result->submitted = true;
        return result;
    }

    std::shared_ptr<Submission> finishInternal(std::unique_ptr<Commands> commands,
                                               VkSemaphore wait = {}, VkSemaphore signal = {}) {
        const auto handle = commands->handle;
        check(vkEndCommandBuffer(handle), "vkEndCommandBuffer", ctx.get());
        return enqueue(std::move(commands), handle, wait, signal);
    }

    void upload(const std::shared_ptr<BufferData>& destination, uint64_t offset, std::span<const std::byte> data) {
        auto staging = allocateBuffer(ctx, {data.size(), BufferUsage::CopySource},
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT, hostMemory);
        void* mapped{};
        check(vkMapMemory(ctx->device, staging->memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory", ctx.get());
        std::memcpy(mapped, data.data(), data.size());
        vkUnmapMemory(ctx->device, staging->memory);
        auto commands = beginCommands(ctx);
        commands->resources = {destination, staging};
        const VkBufferCopy region{0, offset, data.size()};
        vkCmdCopyBuffer(commands->handle, staging->handle, destination->handle, 1, &region);
        finishInternal(std::move(commands));
    }

    Result<std::unique_ptr<Buffer>> createBuffer(BufferDesc desc, std::span<const std::byte> data) override {
        return attempt([&]() -> std::unique_ptr<Buffer> {
            reap();
            require(desc.size && desc.size <= capabilities().maxBufferSize && desc.size % 4 == 0 &&
                data.size() <= desc.size && data.size() % 4 == 0, "Invalid Vulkan buffer size or initial data");
            VkBufferUsageFlags usage = 0;
            if (hasUsage(desc.usage, BufferUsage::Vertex)) usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
            if (hasUsage(desc.usage, BufferUsage::Storage)) usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
            if (hasUsage(desc.usage, BufferUsage::CopySource)) usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            if (hasUsage(desc.usage, BufferUsage::CopyDestination) || !data.empty())
                usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            const bool readable = hasUsage(desc.usage, BufferUsage::MapRead);
            require(usage && (!readable || desc.usage == (BufferUsage::MapRead | BufferUsage::CopyDestination)),
                "Invalid Vulkan buffer usage");
            auto buffer = allocateBuffer(ctx, desc, usage, readable ? hostMemory : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (!data.empty()) upload(buffer, 0, data);
            return std::make_unique<VulkanBuffer>(std::move(buffer));
        });
    }

    Result<void> writeBuffer(const Buffer& value, uint64_t offset, std::span<const std::byte> data) override {
        return attempt([&] {
            reap();
            const auto buffer = owned<VulkanBuffer>(value, *ctx).data;
            require(hasUsage(buffer->desc.usage, BufferUsage::CopyDestination) &&
                (offset | data.size()) % 4 == 0 && contains(buffer->desc.size, offset, data.size()),
                "Invalid Vulkan buffer write");
            upload(buffer, offset, data);
        });
    }

    Result<std::unique_ptr<Texture>> createTexture(TextureDesc desc) override {
        return attempt([&]() -> std::unique_ptr<Texture> {
            reap();
            const auto [width, height] = desc.extent;
            const auto limit = capabilities().maxTextureDimension2D;
            require(width && height && width <= limit && height <= limit, "Invalid Vulkan texture extent");
            VkImageUsageFlags usage = 0;
            if (hasUsage(desc.usage, TextureUsage::CopySource)) usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            if (hasUsage(desc.usage, TextureUsage::CopyDestination)) usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            if (hasUsage(desc.usage, TextureUsage::Storage)) usage |= VK_IMAGE_USAGE_STORAGE_BIT;
            if (hasUsage(desc.usage, TextureUsage::Sampled)) usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
            if (hasUsage(desc.usage, TextureUsage::RenderAttachment)) usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            require(usage != 0, "Invalid Vulkan texture usage");
            const auto format = nativeFormat(desc.format);
            VkImageFormatProperties properties{};
            require(vkGetPhysicalDeviceImageFormatProperties(ctx->physical, format, VK_IMAGE_TYPE_2D,
                VK_IMAGE_TILING_OPTIMAL, usage, 0, &properties) == VK_SUCCESS,
                "Vulkan texture format does not support the requested usage", ErrorCode::Unsupported);
            auto image = std::make_shared<ImageData>();
            image->ctx = ctx;
            image->desc = desc;
            const VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0, VK_IMAGE_TYPE_2D,
                format, {width, height, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, usage,
                VK_SHARING_MODE_EXCLUSIVE, 0, nullptr, VK_IMAGE_LAYOUT_UNDEFINED};
            check(vkCreateImage(ctx->device, &info, nullptr, &image->handle), "vkCreateImage", ctx.get());
            VkMemoryRequirements requirements{};
            vkGetImageMemoryRequirements(ctx->device, image->handle, &requirements);
            const VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr,
                requirements.size, memoryType(*ctx, requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
            check(vkAllocateMemory(ctx->device, &allocation, nullptr, &image->memory), "vkAllocateMemory", ctx.get());
            check(vkBindImageMemory(ctx->device, image->handle, image->memory, 0), "vkBindImageMemory", ctx.get());
            if (usage & (VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
                const VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0,
                    image->handle, VK_IMAGE_VIEW_TYPE_2D, format, {}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
                check(vkCreateImageView(ctx->device, &view, nullptr, &image->view), "vkCreateImageView", ctx.get());
            }
            auto commands = beginCommands(ctx);
            commands->resources.push_back(image);
            imageBarrier(commands->handle, image->handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                0, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
            finishInternal(std::move(commands));
            return std::make_unique<VulkanTexture>(std::move(image));
        });
    }

    Result<std::unique_ptr<GraphicsPipeline>> createGraphicsPipeline(const GraphicsPipelineDesc& desc) override;
    Result<std::unique_ptr<ComputePipeline>> createComputePipeline(const ComputePipelineDesc& desc) override;
    Result<std::unique_ptr<ResourceSet>> createResourceSet(const ComputePipeline& pipeline,
        std::span<const BufferBinding> bindings, std::span<const TextureBinding> textures) override;

    Result<std::unique_ptr<CommandEncoder>> createCommandEncoder() override {
        return attempt([&]() -> std::unique_ptr<CommandEncoder> {
            reap();
            return std::make_unique<Encoder>(beginCommands(ctx));
        });
    }

    Result<std::unique_ptr<SubmissionToken>> submit(std::unique_ptr<CommandBuffer> commands) override {
        return attempt([&]() -> std::unique_ptr<SubmissionToken> {
            auto* recorded = dynamic_cast<Recorded*>(commands.get());
            require(recorded && recorded->commands->ctx == ctx, "Vulkan command buffer belongs to another device");
            const auto& frames = recorded->commands->frames;
            require(std::ranges::all_of(frames, [](const auto& frame) { return frame->active; }),
                "Vulkan command buffer references an expired surface frame", ErrorCode::InvalidState);
            const auto handle = recorded->commands->handle;
            auto submitted = enqueue(std::move(commands), handle);
            for (const auto& frame : frames) frame->submitted = true;
            return std::make_unique<Token>(std::move(submitted));
        });
    }

    Result<std::unique_ptr<ReadbackTicket>> beginReadBuffer(Buffer& value, uint64_t offset, uint64_t size) override {
        return attempt([&]() -> std::unique_ptr<ReadbackTicket> {
            reap();
            const auto buffer = owned<VulkanBuffer>(value, *ctx).data;
            require(hasUsage(buffer->desc.usage, BufferUsage::MapRead) && offset % 8 == 0 && size % 4 == 0 &&
                contains(buffer->desc.size, offset, size), "Invalid Vulkan readback range");
            return std::make_unique<Readback>(buffer, pending.empty() ? nullptr : pending.back(), offset, size);
        });
    }
};

void createLayout(PipelineData& data, const std::vector<VkDescriptorSetLayoutBinding>& bindings) {
    auto& ctx = *data.ctx;
    if (!bindings.empty()) {
        const VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0,
            uint32_t(bindings.size()), bindings.data()};
        check(vkCreateDescriptorSetLayout(ctx.device, &set, nullptr, &data.setLayout),
            "vkCreateDescriptorSetLayout", &ctx);
    }
    const VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0,
        data.setLayout ? 1u : 0u, &data.setLayout, 0, nullptr};
    check(vkCreatePipelineLayout(ctx.device, &layout, nullptr, &data.layout), "vkCreatePipelineLayout", &ctx);
}

Result<std::unique_ptr<ComputePipeline>> VulkanDevice::createComputePipeline(const ComputePipelineDesc& desc) {
    return attempt([&]() -> std::unique_ptr<ComputePipeline> {
        reap();
        auto data = std::make_shared<PipelineData>();
        data->ctx = ctx;
        data->compute = desc;
        std::vector<VkDescriptorSetLayoutBinding> bindings;
        std::set<uint32_t> slots;
        const auto add = [&](uint32_t binding, VkDescriptorType type) {
            require(slots.insert(binding).second, "Duplicate Vulkan compute binding");
            bindings.push_back({binding, type, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
        };
        for (const auto& binding : desc.storageBindings) {
            require(binding.minBindingSize && binding.minBindingSize <= capabilities().maxStorageBufferBindingSize,
                "Invalid Vulkan minimum storage binding size");
            add(binding.binding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
        }
        for (const auto& binding : desc.storageTextures) add(binding.binding, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
        for (const auto& binding : desc.sampledTextures) add(binding.binding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
        require(desc.storageBindings.size() <= capabilities().maxStorageBuffersPerShaderStage &&
            desc.storageTextures.size() <= capabilities().maxStorageTexturesPerShaderStage &&
            desc.sampledTextures.size() <= capabilities().maxSampledTexturesPerShaderStage,
            "Compute bindings exceed Vulkan device limits", ErrorCode::Unsupported);
        createLayout(*data, bindings);
        const ShaderModule shader(*ctx, desc.wgsl);
        shader.requireEntry(desc.entry, 5); // GLCompute
        const VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
            VK_SHADER_STAGE_COMPUTE_BIT, shader.handle, desc.entry.c_str(), nullptr};
        const VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, nullptr, 0,
            stage, data->layout, VK_NULL_HANDLE, -1};
        check(vkCreateComputePipelines(ctx->device, VK_NULL_HANDLE, 1, &info, nullptr, &data->handle),
            "vkCreateComputePipelines", ctx.get());
        return std::make_unique<VulkanComputePipeline>(std::move(data));
    });
}

Result<std::unique_ptr<GraphicsPipeline>> VulkanDevice::createGraphicsPipeline(const GraphicsPipelineDesc& desc) {
    return attempt([&]() -> std::unique_ptr<GraphicsPipeline> {
        reap();
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(ctx->physical, &properties);
        const auto& limits = properties.limits;
        require(desc.vertexStride && desc.vertexStride <= limits.maxVertexInputBindingStride &&
            desc.attributes.size() <= limits.maxVertexInputAttributes, "Invalid Vulkan vertex layout");
        auto data = std::make_shared<PipelineData>();
        data->ctx = ctx;
        data->colorFormat = desc.colorFormat;
        data->vertexStride = desc.vertexStride;
        createLayout(*data, {});
        data->renderPass = renderPass(*ctx, desc.colorFormat);
        const ShaderModule shader(*ctx, desc.wgsl);
        shader.requireEntry(desc.vertexEntry, 0); // Vertex
        shader.requireEntry(desc.fragmentEntry, 4); // Fragment
        const VkPipelineShaderStageCreateInfo stages[] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT,
                shader.handle, desc.vertexEntry.c_str(), nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
                shader.handle, desc.fragmentEntry.c_str(), nullptr}};
        const VkVertexInputBindingDescription vertexBinding{0, uint32_t(desc.vertexStride), VK_VERTEX_INPUT_RATE_VERTEX};
        std::vector<VkVertexInputAttributeDescription> attributes;
        std::set<uint32_t> locations;
        for (const auto& attr : desc.attributes) {
            VkFormat format = VK_FORMAT_UNDEFINED;
            uint32_t bytes = 0;
            switch (attr.format) {
            case VertexFormat::Float32x2: format = VK_FORMAT_R32G32_SFLOAT; bytes = 8; break;
            case VertexFormat::Float32x3: format = VK_FORMAT_R32G32B32_SFLOAT; bytes = 12; break;
            case VertexFormat::Float32x4: format = VK_FORMAT_R32G32B32A32_SFLOAT; bytes = 16; break;
            }
            require(locations.insert(attr.location).second && attr.location < limits.maxVertexInputAttributes &&
                attr.offset <= limits.maxVertexInputAttributeOffset && contains(desc.vertexStride, attr.offset, bytes),
                "Invalid Vulkan vertex attribute");
            attributes.push_back({attr.location, 0, format, uint32_t(attr.offset)});
        }
        const VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            nullptr, 0, 1, &vertexBinding, uint32_t(attributes.size()), attributes.data()};
        const VkPipelineInputAssemblyStateCreateInfo topology{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
        const VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            nullptr, 0, 1, nullptr, 1, nullptr};
        VkPipelineRasterizationStateCreateInfo raster{};
        raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.lineWidth = 1.0f;
        const VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            nullptr, 0, VK_SAMPLE_COUNT_1_BIT};
        VkPipelineColorBlendAttachmentState color{};
        color.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        const VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &color, {}};
        const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        const VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
            nullptr, 0, 2, dynamicStates};
        const VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, nullptr, 0,
            2, stages, &vertex, &topology, nullptr, &viewport, &raster, &multisample, nullptr, &blend,
            &dynamic, data->layout, data->renderPass, 0, VK_NULL_HANDLE, -1};
        check(vkCreateGraphicsPipelines(ctx->device, VK_NULL_HANDLE, 1, &info, nullptr, &data->handle),
            "vkCreateGraphicsPipelines", ctx.get());
        return std::make_unique<VulkanGraphicsPipeline>(std::move(data));
    });
}

Result<std::unique_ptr<ResourceSet>> VulkanDevice::createResourceSet(const ComputePipeline& pipeline,
    std::span<const BufferBinding> bindings, std::span<const TextureBinding> textures) {
    return attempt([&]() -> std::unique_ptr<ResourceSet> {
        reap();
        auto data = std::make_shared<SetData>();
        data->pipeline = owned<VulkanComputePipeline>(pipeline, *ctx).data;
        const auto& layout = data->pipeline->compute;
        require(data->pipeline->setLayout && bindings.size() == layout.storageBindings.size() &&
            textures.size() == layout.storageTextures.size() + layout.sampledTextures.size(),
            "Vulkan compute bindings do not match pipeline layout");
        std::vector<VkDescriptorPoolSize> sizes;
        if (!bindings.empty()) sizes.push_back({VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, uint32_t(bindings.size())});
        if (!layout.storageTextures.empty())
            sizes.push_back({VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, uint32_t(layout.storageTextures.size())});
        if (!layout.sampledTextures.empty())
            sizes.push_back({VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, uint32_t(layout.sampledTextures.size())});
        const VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0,
            1, uint32_t(sizes.size()), sizes.data()};
        check(vkCreateDescriptorPool(ctx->device, &pool, nullptr, &data->pool), "vkCreateDescriptorPool", ctx.get());
        const VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr,
            data->pool, 1, &data->pipeline->setLayout};
        check(vkAllocateDescriptorSets(ctx->device, &alloc, &data->set), "vkAllocateDescriptorSets", ctx.get());
        std::set<uint32_t> slots;
        for (const auto& binding : bindings) {
            const auto match = std::ranges::find(layout.storageBindings, binding.binding, &StorageBindingLayout::binding);
            require(match != layout.storageBindings.end() && slots.insert(binding.binding).second && binding.buffer,
                "Unexpected Vulkan buffer binding");
            auto buffer = owned<VulkanBuffer>(*binding.buffer, *ctx).data;
            require(hasUsage(buffer->desc.usage, BufferUsage::Storage) &&
                binding.offset % capabilities().minStorageBufferOffsetAlignment == 0 && binding.size % 4 == 0 &&
                binding.size >= match->minBindingSize && binding.size <= capabilities().maxStorageBufferBindingSize &&
                contains(buffer->desc.size, binding.offset, binding.size), "Invalid Vulkan storage buffer range");
            for (const auto& previous : bindings.first(&binding - bindings.data())) {
                if (previous.buffer != binding.buffer || previous.offset + previous.size <= binding.offset ||
                    binding.offset + binding.size <= previous.offset) continue;
                const auto previousLayout = std::ranges::find(layout.storageBindings, previous.binding,
                    &StorageBindingLayout::binding);
                require(match->access == StorageAccess::ReadOnly && previousLayout->access == StorageAccess::ReadOnly,
                    "Overlapping writable Vulkan storage buffer bindings");
            }
            const VkDescriptorBufferInfo info{buffer->handle, binding.offset, binding.size};
            const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, data->set,
                binding.binding, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &info, nullptr};
            vkUpdateDescriptorSets(ctx->device, 1, &write, 0, nullptr);
            data->resources.push_back(std::move(buffer));
        }
        for (const auto& binding : textures) {
            const auto storage = std::ranges::find(layout.storageTextures, binding.binding, &StorageTextureBindingLayout::binding);
            const auto sampled = std::ranges::find(layout.sampledTextures, binding.binding, &SampledTextureBindingLayout::binding);
            const bool writable = storage != layout.storageTextures.end();
            require((writable || sampled != layout.sampledTextures.end()) &&
                slots.insert(binding.binding).second && binding.texture, "Unexpected Vulkan texture binding");
            auto image = owned<VulkanTexture>(*binding.texture, *ctx).data;
            for (const auto& previous : textures.first(&binding - textures.data())) {
                if (owned<VulkanTexture>(*previous.texture, *ctx).data != image) continue;
                require(!writable && std::ranges::find(layout.storageTextures, previous.binding,
                    &StorageTextureBindingLayout::binding) == layout.storageTextures.end(),
                    "Texture aliases a writable Vulkan binding");
            }
            require(image->desc.format == (writable ? storage->format : sampled->format) &&
                hasUsage(image->desc.usage, writable ? TextureUsage::Storage : TextureUsage::Sampled),
                "Invalid Vulkan compute texture usage or format");
            const VkDescriptorImageInfo info{VK_NULL_HANDLE, image->view, VK_IMAGE_LAYOUT_GENERAL};
            const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, data->set,
                binding.binding, 0, 1, writable ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                &info, nullptr, nullptr};
            vkUpdateDescriptorSets(ctx->device, 1, &write, 0, nullptr);
            data->resources.push_back(std::move(image));
        }
        return std::make_unique<VulkanResourceSet>(std::move(data));
    });
}

struct OffscreenSurface : Surface {
    VulkanDevice& device;
    std::shared_ptr<ImageData> image;
    Extent2D size{};
    TextureFormat pixelFormat = TextureFormat::RGBA8Unorm;
    std::shared_ptr<SurfaceFrame> acquired;

    explicit OffscreenSurface(VulkanDevice& backend) : device(backend) {}
    ~OffscreenSurface() override { endFrame(); }
    Extent2D extent() const noexcept override { return size; }
    TextureFormat format() const noexcept override { return pixelFormat; }

    void endFrame() {
        if (acquired) acquired->active = false;
        acquired.reset();
    }

    Result<void> resize(Extent2D extent) override {
        return attempt([&] {
            require(!acquired, "Cannot resize an acquired Vulkan surface", ErrorCode::InvalidState);
            require(extent.width && extent.height, "Invalid Vulkan surface extent");
            if (extent.width == size.width && extent.height == size.height && image) return;
            auto target = device.createTexture({extent, pixelFormat, TextureUsage::RenderAttachment |
                TextureUsage::CopySource | TextureUsage::CopyDestination});
            if (!target) throw target.error();
            image = owned<VulkanTexture>(*target.value(), *device.ctx).data;
            size = extent;
        });
    }

    Result<std::unique_ptr<Texture>> acquire() override {
        return attempt([&]() -> std::unique_ptr<Texture> {
            require(image && !acquired, "Vulkan surface is suspended or already acquired", ErrorCode::InvalidState);
            auto frame = std::make_shared<SurfaceFrame>();
            auto texture = std::make_unique<VulkanTexture>(image, frame);
            acquired = std::move(frame);
            return texture;
        });
    }

    Result<void> present() override {
        return attempt([&] {
            require(acquired && acquired->submitted, "Vulkan presentation requires a submitted frame", ErrorCode::InvalidState);
            endFrame();
        });
    }
    Result<void> discard() override {
        return attempt([&] {
            require(bool(acquired), "No Vulkan frame has been acquired", ErrorCode::InvalidState);
            endFrame();
        });
    }
};

#ifdef _WIN32
struct Swapchain {
    Context& ctx;
    VkSwapchainKHR handle{};
    std::vector<VkImage> images;
    std::vector<VkSemaphore> ready;
    std::vector<bool> presented;
    struct Slot {
        VkSemaphore available{};
        std::shared_ptr<Submission> copy;
    };
    std::array<Slot, 3> slots{};

    explicit Swapchain(Context& context) : ctx(context) {}
    ~Swapchain() {
        if (handle) vkQueueWaitIdle(ctx.queue);
        for (auto semaphore : ready) vkDestroySemaphore(ctx.device, semaphore, nullptr);
        for (auto& slot : slots) vkDestroySemaphore(ctx.device, slot.available, nullptr);
        vkDestroySwapchainKHR(ctx.device, handle, nullptr);
    }
};

struct WindowSurface final : OffscreenSurface {
    std::unique_ptr<Swapchain> swap;
    bool rebuild{};
    uint32_t nextSlot{};
    uint32_t index{};

    explicit WindowSurface(VulkanDevice& backend) : OffscreenSurface(backend) {}

    void recreate(Extent2D requested) {
        require(!acquired, "Cannot rebuild an acquired Vulkan swapchain", ErrorCode::InvalidState);
        auto& ctx = *device.ctx;
        if (!requested.width || !requested.height) {
            swap.reset();
            image.reset();
            size = {};
            return;
        }
        VkSurfaceCapabilitiesKHR capabilities{};
        check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx.physical, ctx.window, &capabilities),
            "vkGetPhysicalDeviceSurfaceCapabilitiesKHR", &ctx);
        require((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0,
            "Vulkan swapchain images cannot receive transfers", ErrorCode::Unsupported);
        uint32_t count = 0;
        check(vkGetPhysicalDeviceSurfaceFormatsKHR(ctx.physical, ctx.window, &count, nullptr),
            "vkGetPhysicalDeviceSurfaceFormatsKHR", &ctx);
        std::vector<VkSurfaceFormatKHR> formats(count);
        check(vkGetPhysicalDeviceSurfaceFormatsKHR(ctx.physical, ctx.window, &count, formats.data()),
            "vkGetPhysicalDeviceSurfaceFormatsKHR", &ctx);
        const auto supported = [](const VkSurfaceFormatKHR& candidate) {
            return candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
                (candidate.format == VK_FORMAT_B8G8R8A8_UNORM || candidate.format == VK_FORMAT_R8G8B8A8_UNORM);
        };
        const auto format = std::ranges::find_if(formats, supported);
        require(format != formats.end(), "Vulkan surface has no compatible SDR UNORM format", ErrorCode::Unsupported);
        const VkExtent2D extent = capabilities.currentExtent.width != UINT32_MAX ? capabilities.currentExtent :
            VkExtent2D{std::clamp(requested.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width),
                       std::clamp(requested.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height)};
        require(extent.width && extent.height, "Vulkan window is minimized", ErrorCode::Busy);
        count = capabilities.minImageCount + 1;
        if (capabilities.maxImageCount) count = std::min(count, capabilities.maxImageCount);
        const auto alpha = static_cast<VkCompositeAlphaFlagBitsKHR>(
            capabilities.supportedCompositeAlpha & (~capabilities.supportedCompositeAlpha + 1));
        auto next = std::make_unique<Swapchain>(ctx);
        const VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, nullptr, 0,
            ctx.window, count, format->format, format->colorSpace, extent, 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            VK_SHARING_MODE_EXCLUSIVE, 0, nullptr, capabilities.currentTransform, alpha, VK_PRESENT_MODE_FIFO_KHR,
            VK_TRUE, swap ? swap->handle : VK_NULL_HANDLE};
        const auto created = vkCreateSwapchainKHR(ctx.device, &info, nullptr, &next->handle);
        // Passing oldSwapchain retires it even if creation fails.
        swap.reset();
        check(created, "vkCreateSwapchainKHR", &ctx);
        check(vkGetSwapchainImagesKHR(ctx.device, next->handle, &count, nullptr), "vkGetSwapchainImagesKHR", &ctx);
        next->images.resize(count);
        check(vkGetSwapchainImagesKHR(ctx.device, next->handle, &count, next->images.data()), "vkGetSwapchainImagesKHR", &ctx);
        next->ready.resize(count);
        next->presented.resize(count);
        const VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (auto& ready : next->ready)
            check(vkCreateSemaphore(ctx.device, &semaphore, nullptr, &ready), "vkCreateSemaphore", &ctx);
        for (auto& slot : next->slots)
            check(vkCreateSemaphore(ctx.device, &semaphore, nullptr, &slot.available), "vkCreateSemaphore", &ctx);
        const auto nextFormat = format->format == VK_FORMAT_B8G8R8A8_UNORM ?
            TextureFormat::BGRA8Unorm : TextureFormat::RGBA8Unorm;
        // Engine binds its GPU conversion pipeline to the surface format.
        require(!image || pixelFormat == nextFormat, "Vulkan surface format changed", ErrorCode::Unsupported);
        pixelFormat = nextFormat;
        auto resized = OffscreenSurface::resize({extent.width, extent.height});
        if (!resized) throw resized.error();
        swap = std::move(next);
        rebuild = false;
        nextSlot = 0;
    }

    Result<void> resize(Extent2D extent) override { return attempt([&] { recreate(extent); }); }

    Result<std::unique_ptr<Texture>> acquire() override {
        return attempt([&]() -> std::unique_ptr<Texture> {
            require(!acquired && image, "Vulkan window is suspended or already acquired", ErrorCode::InvalidState);
            if (rebuild || !swap) recreate(size);
            auto& slot = swap->slots[nextSlot];
            if (slot.copy && !slot.copy->complete(false))
                throw Error{ErrorCode::Busy, "Vulkan presentation is still in flight"};
            auto frame = std::make_shared<SurfaceFrame>();
            auto texture = std::make_unique<VulkanTexture>(image, frame);
            const auto result = vkAcquireNextImageKHR(device.ctx->device, swap->handle, 0,
                slot.available, VK_NULL_HANDLE, &index);
            if (result == VK_ERROR_OUT_OF_DATE_KHR) {
                rebuild = true;
                throw Error{ErrorCode::Busy, "Vulkan swapchain must be recreated"};
            }
            if (result == VK_NOT_READY || result == VK_TIMEOUT)
                throw Error{ErrorCode::Busy, "No Vulkan swapchain image is ready"};
            if (result == VK_SUBOPTIMAL_KHR) rebuild = true;
            else check(result, "vkAcquireNextImageKHR", device.ctx.get());
            acquired = std::move(frame);
            return texture;
        });
    }

    Result<void> release(bool copyFrame) {
        return attempt([&] {
            require(bool(acquired), "No Vulkan window frame has been acquired", ErrorCode::InvalidState);
            require(!copyFrame || acquired->submitted,
                "Vulkan presentation requires a submitted frame", ErrorCode::InvalidState);
            auto& ctx = *device.ctx;
            auto commands = beginCommands(device.ctx);
            const auto oldLayout = swap->presented[index] ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_UNDEFINED;
            const auto destination = swap->images[index];
            if (copyFrame) {
                commands->resources.push_back(image);
                imageBarrier(commands->handle, destination, oldLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    0, VK_ACCESS_TRANSFER_WRITE_BIT);
                const VkImageCopy region{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0},
                    {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {size.width, size.height, 1}};
                vkCmdCopyImage(commands->handle, image->handle, VK_IMAGE_LAYOUT_GENERAL,
                    destination, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                imageBarrier(commands->handle, destination, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_WRITE_BIT, 0);
            } else if (oldLayout != VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
                imageBarrier(commands->handle, destination, oldLayout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, 0, 0);
            }
            auto& slot = swap->slots[nextSlot];
            const auto ready = swap->ready[index];
            slot.copy = device.finishInternal(std::move(commands), slot.available, ready);
            endFrame();
            nextSlot = (nextSlot + 1) % uint32_t(swap->slots.size());
            const VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &ready,
                1, &swap->handle, &index, nullptr};
            const auto result = vkQueuePresentKHR(ctx.queue, &info);
            swap->presented[index] = true;
            if (result == VK_SUBOPTIMAL_KHR || result == VK_ERROR_OUT_OF_DATE_KHR) rebuild = true;
            else check(result, "vkQueuePresentKHR", &ctx);
        });
    }

    Result<void> present() override { return release(true); }
    Result<void> discard() override { return release(false); }
};
#endif

std::shared_ptr<Context> createContext(void* nativeWindow = nullptr) {
    auto ctx = std::make_shared<Context>();
    const VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "HRender", 0,
        "HRender", 0, VK_API_VERSION_1_2};
    std::vector<const char*> extensions;
#ifdef _WIN32
    if (nativeWindow) extensions = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
#else
    require(!nativeWindow, "Vulkan native windows require Windows", ErrorCode::Unsupported);
#endif
    const VkInstanceCreateInfo instance{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &application,
        0, nullptr, uint32_t(extensions.size()), extensions.data()};
    check(vkCreateInstance(&instance, nullptr, &ctx->instance), "vkCreateInstance");
#ifdef _WIN32
    if (nativeWindow) {
        auto hwnd = static_cast<HWND>(nativeWindow);
        const VkWin32SurfaceCreateInfoKHR surface{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
            nullptr, 0, reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE)), hwnd};
        check(vkCreateWin32SurfaceKHR(ctx->instance, &surface, nullptr, &ctx->window), "vkCreateWin32SurfaceKHR");
    }
#endif
    uint32_t count = 0;
    check(vkEnumeratePhysicalDevices(ctx->instance, &count, nullptr), "vkEnumeratePhysicalDevices");
    std::vector<VkPhysicalDevice> devices(count);
    check(vkEnumeratePhysicalDevices(ctx->instance, &count, devices.data()), "vkEnumeratePhysicalDevices");
    int best = -1;
    VkPhysicalDeviceProperties selected{};
    for (auto device : devices) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(device, &properties);
        if (properties.apiVersion < VK_API_VERSION_1_2 || properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) continue;
        uint32_t families = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(device, &families, nullptr);
        std::vector<VkQueueFamilyProperties> queues(families);
        vkGetPhysicalDeviceQueueFamilyProperties(device, &families, queues.data());
        for (uint32_t i = 0; i < families; ++i) {
            constexpr auto flags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
            if (!queues[i].queueCount || (queues[i].queueFlags & flags) != flags) continue;
            if (ctx->window) {
                VkBool32 present = VK_FALSE;
                if (vkGetPhysicalDeviceSurfaceSupportKHR(device, i, ctx->window, &present) != VK_SUCCESS || !present)
                    continue;
                uint32_t size = 0;
                if (vkEnumerateDeviceExtensionProperties(device, nullptr, &size, nullptr) != VK_SUCCESS) continue;
                std::vector<VkExtensionProperties> available(size);
                if (vkEnumerateDeviceExtensionProperties(device, nullptr, &size, available.data()) != VK_SUCCESS ||
                    std::ranges::none_of(available, [](const auto& entry) {
                        return std::strcmp(entry.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
                    })) continue;
            }
            const int score = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : 1;
            if (score > best) {
                best = score;
                ctx->physical = device;
                ctx->family = i;
                selected = properties;
            }
            break;
        }
    }
    require(ctx->physical, "No Vulkan 1.2 hardware graphics/compute queue", ErrorCode::BackendUnavailable);
    vkGetPhysicalDeviceMemoryProperties(ctx->physical, &ctx->memory);
    const float priority = 1.0f;
    const VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, ctx->family, 1, &priority};
    const char* swapchain = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    const VkDeviceCreateInfo device{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, nullptr, 0, 1, &queue,
        0, nullptr, ctx->window ? 1u : 0u, &swapchain};
    check(vkCreateDevice(ctx->physical, &device, nullptr, &ctx->device), "vkCreateDevice");
    vkGetDeviceQueue(ctx->device, ctx->family, 0, &ctx->queue);
    const auto& limits = selected.limits;
    VkPhysicalDeviceMaintenance3Properties maintenance{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES};
    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &maintenance};
    vkGetPhysicalDeviceProperties2(ctx->physical, &properties);
    ctx->capabilities = {Backend::Vulkan, maintenance.maxMemoryAllocationSize, limits.maxImageDimension2D,
        selected.deviceName, limits.maxStorageBufferRange, limits.maxPerStageDescriptorStorageBuffers,
        uint32_t(std::max<VkDeviceSize>(4, limits.minStorageBufferOffsetAlignment)),
        limits.maxComputeWorkGroupInvocations, limits.maxComputeWorkGroupSize[0], limits.maxComputeWorkGroupSize[1],
        limits.maxComputeWorkGroupSize[2], std::min({limits.maxComputeWorkGroupCount[0],
            limits.maxComputeWorkGroupCount[1], limits.maxComputeWorkGroupCount[2]}),
        limits.maxComputeSharedMemorySize, limits.maxPerStageDescriptorStorageImages,
        limits.maxPerStageDescriptorSampledImages};
    return ctx;
}

} // namespace

Result<std::unique_ptr<Device>> createDevice() {
    return attempt([]() -> std::unique_ptr<Device> { return std::make_unique<VulkanDevice>(createContext()); });
}

Result<std::unique_ptr<Surface>> createOffscreenSurface(Device& device, Extent2D extent) {
    return attempt([&]() -> std::unique_ptr<Surface> {
        auto* backend = dynamic_cast<VulkanDevice*>(&device);
        require(backend, "An offscreen Vulkan surface requires a Vulkan device");
        auto surface = std::make_unique<OffscreenSurface>(*backend);
        auto resized = surface->resize(extent);
        if (!resized) throw resized.error();
        return surface;
    });
}

Result<VulkanWindow> createWindow(void* nativeWindow, Extent2D extent) {
#ifdef _WIN32
    return attempt([&]() -> VulkanWindow {
        require(nativeWindow, "A Vulkan window requires a valid HWND");
        auto device = std::make_unique<VulkanDevice>(createContext(nativeWindow));
        auto surface = std::make_unique<WindowSurface>(*device);
        auto resized = surface->resize(extent);
        if (!resized) throw resized.error();
        return {std::move(device), std::move(surface)};
    });
#else
    (void)nativeWindow;
    (void)extent;
    return Error{ErrorCode::Unsupported, "Vulkan native windows require Windows"};
#endif
}

} // namespace hrender::rhi::vulkan
