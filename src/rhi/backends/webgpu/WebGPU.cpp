#include "WebGPU.hpp"

#include <emscripten.h>
#include <webgpu/webgpu_cpp.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <iostream>
#include <limits>
#include <optional>
#include <string_view>

namespace hrender::rhi::webgpu {
namespace {

constexpr auto waitMode = wgpu::CallbackMode::WaitAnyOnly;
constexpr auto infiniteTimeout = std::numeric_limits<uint64_t>::max();

EM_JS(int, browserHasWebGPU, (), { return typeof navigator !== 'undefined' && !!navigator.gpu; });

Error invalid(std::string message) { return {ErrorCode::InvalidArgument, std::move(message)}; }
Error invalidState(std::string message) { return {ErrorCode::InvalidState, std::move(message)}; }
Error backendError(std::string message) { return {ErrorCode::BackendError, std::move(message)}; }

std::string messageText(wgpu::StringView message) {
    return message.data ? std::string(static_cast<std::string_view>(message)) : std::string{};
}

wgpu::TextureFormat nativeFormat(TextureFormat format) {
    switch (format) {
    case TextureFormat::RGBA8Unorm: return wgpu::TextureFormat::RGBA8Unorm;
    case TextureFormat::BGRA8Unorm: return wgpu::TextureFormat::BGRA8Unorm;
    case TextureFormat::RGBA32Float: return wgpu::TextureFormat::RGBA32Float;
    }
    return wgpu::TextureFormat::Undefined;
}

wgpu::TextureUsage nativeUsage(TextureUsage usage) {
    wgpu::TextureUsage result = wgpu::TextureUsage::None;
    if (hasUsage(usage, TextureUsage::RenderAttachment)) result |= wgpu::TextureUsage::RenderAttachment;
    if (hasUsage(usage, TextureUsage::CopySource)) result |= wgpu::TextureUsage::CopySrc;
    if (hasUsage(usage, TextureUsage::CopyDestination)) result |= wgpu::TextureUsage::CopyDst;
    if (hasUsage(usage, TextureUsage::Storage)) result |= wgpu::TextureUsage::StorageBinding;
    if (hasUsage(usage, TextureUsage::Sampled)) result |= wgpu::TextureUsage::TextureBinding;
    return result;
}

struct Context {
    wgpu::Instance instance;
    wgpu::Adapter adapter;
    wgpu::Device device;
    wgpu::Queue queue;
    Capabilities capabilities{};
    wgpu::Limits limits{};
    std::optional<Error> lost;

    Result<void> check() const {
        if (lost) return *lost;
        return {};
    }

    Result<void> wait(wgpu::Future future) const {
        if (instance.WaitAny(future, infiniteTimeout) != wgpu::WaitStatus::Success) {
            return backendError("WebGPU asynchronous operation could not complete");
        }
        return check();
    }
};

struct ScopeResult {
    bool complete = false;
    std::optional<Error> error;
};

wgpu::Future popValidationScope(const Context& context, const std::shared_ptr<ScopeResult>& result,
                                wgpu::CallbackMode mode = waitMode) {
    return context.device.PopErrorScope(mode, [result](wgpu::PopErrorScopeStatus status,
                                      wgpu::ErrorType type, wgpu::StringView message) {
        if (status != wgpu::PopErrorScopeStatus::Success) {
            result->error = backendError("WebGPU error scope failed: " + messageText(message));
        } else if (type != wgpu::ErrorType::NoError) {
            result->error = Error{ErrorCode::Validation, messageText(message)};
        }
        result->complete = true;
    });
}

Result<void> finishValidationScope(const Context& context) {
    auto result = std::make_shared<ScopeResult>();
    if (auto waited = context.wait(popValidationScope(context, result)); !waited) return waited.error();
    if (result->error) return *result->error;
    return {};
}

Result<wgpu::ShaderModule> createShaderModule(const Context& context, std::string_view wgsl) {
    wgpu::ShaderSourceWGSL source{};
    source.code = wgsl;
    wgpu::ShaderModuleDescriptor desc{};
    desc.nextInChain = &source;
    context.device.PushErrorScope(wgpu::ErrorFilter::Validation);
    auto shader = context.device.CreateShaderModule(&desc);
    if (auto status = finishValidationScope(context); !status) return status.error();
    if (!shader) return backendError("WebGPU shader module creation failed");
    return shader;
}

bool validRange(uint64_t offset, uint64_t size, uint64_t capacity) {
    return size != 0 && offset <= capacity && size <= capacity - offset;
}

struct WebBuffer final : Buffer {
    std::shared_ptr<Context> context;
    BufferDesc desc;
    wgpu::Buffer buffer;
    WebBuffer(std::shared_ptr<Context> context, BufferDesc desc, wgpu::Buffer buffer)
        : context(std::move(context)), desc(desc), buffer(std::move(buffer)) {}
    const BufferDesc& descriptor() const noexcept override { return desc; }
};

struct WebPipeline final : GraphicsPipeline {
    std::shared_ptr<Context> context;
    TextureFormat format;
    uint64_t stride;
    wgpu::RenderPipeline pipeline;
    WebPipeline(std::shared_ptr<Context> context, TextureFormat format, uint64_t stride, wgpu::RenderPipeline pipeline)
        : context(std::move(context)), format(format), stride(stride), pipeline(std::move(pipeline)) {}
};

struct ComputeLayout {
    std::vector<StorageBindingLayout> bindings;
    std::vector<StorageTextureBindingLayout> storageTextures;
    std::vector<SampledTextureBindingLayout> sampledTextures;
    wgpu::BindGroupLayout bindGroupLayout;
    bool empty() const { return bindings.empty() && storageTextures.empty() && sampledTextures.empty(); }
};

struct WebComputePipeline final : ComputePipeline {
    std::shared_ptr<Context> context;
    std::shared_ptr<const ComputeLayout> layout;
    wgpu::ComputePipeline pipeline;
    WebComputePipeline(std::shared_ptr<Context> context, std::shared_ptr<const ComputeLayout> layout,
                       wgpu::ComputePipeline pipeline)
        : context(std::move(context)), layout(std::move(layout)), pipeline(std::move(pipeline)) {}
};

struct WebResourceSet final : ResourceSet {
    std::shared_ptr<Context> context;
    std::shared_ptr<const ComputeLayout> layout;
    wgpu::BindGroup group;
    WebResourceSet(std::shared_ptr<Context> context, std::shared_ptr<const ComputeLayout> layout,
                   wgpu::BindGroup group)
        : context(std::move(context)), layout(std::move(layout)), group(std::move(group)) {}
};

struct FrameState {
    bool active = true;
    bool submitted = false;
};

struct WebTexture final : Texture {
    std::shared_ptr<Context> context;
    std::shared_ptr<FrameState> frame;
    Extent2D size;
    TextureFormat colorFormat;
    TextureUsage textureUsage;
    wgpu::Texture texture;
    WebTexture(std::shared_ptr<Context> context, std::shared_ptr<FrameState> frame,
               Extent2D size, TextureFormat format, TextureUsage usage, wgpu::Texture texture)
        : context(std::move(context)), frame(std::move(frame)), size(size), colorFormat(format), textureUsage(usage), texture(std::move(texture)) {}
    Extent2D extent() const noexcept override { return size; }
    TextureFormat format() const noexcept override { return colorFormat; }
    TextureUsage usage() const noexcept override { return textureUsage; }
    bool active() const noexcept { return !frame || frame->active; }
};

constexpr auto canvasUsage = TextureUsage::RenderAttachment | TextureUsage::CopySource | TextureUsage::CopyDestination;

class WebSurface final : public Surface {
public:
    WebSurface(std::shared_ptr<Context> context, wgpu::Surface surface, TextureFormat format)
        : context_(std::move(context)), surface_(std::move(surface)), format_(format) {}
    ~WebSurface() override {
        if (frame_) frame_->active = false;
        if (configured_) surface_.Unconfigure();
    }

    Extent2D extent() const noexcept override { return extent_; }
    TextureFormat format() const noexcept override { return format_; }

    Result<void> resize(Extent2D extent) override {
        if (auto status = context_->check(); !status) return status.error();
        if (frame_ && frame_->active) return invalidState("Cannot resize an acquired surface frame");
        if (!extent.width || !extent.height || extent.width > context_->capabilities.maxTextureDimension2D ||
            extent.height > context_->capabilities.maxTextureDimension2D) return invalid("Invalid surface extent");
        wgpu::SurfaceConfiguration config{};
        config.device = context_->device;
        config.format = nativeFormat(format_);
        config.usage = nativeUsage(canvasUsage);
        config.width = extent.width;
        config.height = extent.height;
        config.alphaMode = wgpu::CompositeAlphaMode::Opaque;
        config.presentMode = wgpu::PresentMode::Fifo;
        context_->device.PushErrorScope(wgpu::ErrorFilter::Validation);
        surface_.Configure(&config);
        if (auto status = finishValidationScope(*context_); !status) {
            surface_.Unconfigure();
            extent_ = {};
            configured_ = false;
            return status.error();
        }
        extent_ = extent;
        configured_ = true;
        return {};
    }

    Result<std::unique_ptr<Texture>> acquire() override {
        if (auto status = context_->check(); !status) return status.error();
        if (!configured_ || (frame_ && frame_->active)) return invalidState("Surface is not ready to acquire");
        wgpu::SurfaceTexture current{};
        surface_.GetCurrentTexture(&current);
        if (!current.texture || (current.status != wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal &&
                current.status != wgpu::SurfaceGetCurrentTextureStatus::SuccessSuboptimal)) {
            return backendError("Cannot acquire WebGPU canvas texture");
        }
        const auto usage = current.texture.GetUsage();
        if (!(usage & wgpu::TextureUsage::RenderAttachment) || !(usage & wgpu::TextureUsage::CopySrc) ||
            !(usage & wgpu::TextureUsage::CopyDst)) {
            return backendError("Acquired canvas texture lacks required render/copy usage");
        }
        frame_ = std::make_shared<FrameState>();
        return std::unique_ptr<Texture>(std::make_unique<WebTexture>(context_, frame_, extent_, format_, canvasUsage, std::move(current.texture)));
    }

    Result<void> present() override {
        if (auto status = context_->check(); !status) return status.error();
        if (!frame_ || !frame_->active || !frame_->submitted) return invalidState("No submitted surface frame to present");
        // The browser presents the canvas when execution returns to its event loop.
        frame_->active = false;
        return {};
    }

    Result<void> discard() override {
        if (!frame_ || !frame_->active) return invalidState("No acquired surface frame to discard");
        frame_->active = false;
        return {};
    }

private:
    std::shared_ptr<Context> context_;
    wgpu::Surface surface_;
    TextureFormat format_;
    Extent2D extent_{};
    std::shared_ptr<FrameState> frame_;
    bool configured_ = false;
};

struct EncoderState {
    std::shared_ptr<Context> context;
    wgpu::CommandEncoder encoder;
    std::vector<std::shared_ptr<FrameState>> frames;
    bool passOpen = false;
    bool finished = false;
    bool abandoned = false;
};

class WebRenderPass final : public RenderPassEncoder {
public:
    WebRenderPass(std::shared_ptr<EncoderState> state, wgpu::RenderPassEncoder pass, TextureFormat format)
        : state_(std::move(state)), pass_(std::move(pass)), format_(format) {}
    ~WebRenderPass() override {
        if (!ended_) {
            pass_.End();
            state_->passOpen = false;
            state_->abandoned = true;
        }
    }

    Result<void> setPipeline(const GraphicsPipeline& pipeline) override {
        if (auto status = check(); !status) return status.error();
        auto* web = dynamic_cast<const WebPipeline*>(&pipeline);
        if (!web || web->context != state_->context || web->format != format_) return invalid("Incompatible graphics pipeline");
        pass_.SetPipeline(web->pipeline);
        stride_ = web->stride;
        pipelineBound_ = true;
        return {};
    }

    Result<void> setVertexBuffer(const Buffer& buffer) override {
        if (auto status = check(); !status) return status.error();
        auto* web = dynamic_cast<const WebBuffer*>(&buffer);
        if (!web || web->context != state_->context || !hasUsage(web->desc.usage, BufferUsage::Vertex)) return invalid("Invalid vertex buffer");
        pass_.SetVertexBuffer(0, web->buffer, 0, web->desc.size);
        bufferSize_ = web->desc.size;
        return {};
    }

    Result<void> draw(uint32_t count) override {
        if (auto status = check(); !status) return status.error();
        if (!pipelineBound_ || count == 0 || (stride_ && count > bufferSize_ / stride_)) return invalid("Draw has no pipeline or sufficient vertex data");
        pass_.Draw(count);
        return {};
    }

    Result<void> end() override {
        if (auto status = check(); !status) return status.error();
        pass_.End();
        ended_ = true;
        state_->passOpen = false;
        return {};
    }

private:
    Result<void> check() const {
        if (ended_ || state_->abandoned) return invalidState("Render pass has ended");
        return state_->context->check();
    }

    std::shared_ptr<EncoderState> state_;
    wgpu::RenderPassEncoder pass_;
    TextureFormat format_;
    uint64_t stride_ = 0;
    uint64_t bufferSize_ = 0;
    bool pipelineBound_ = false;
    bool ended_ = false;
};

class WebComputePass final : public ComputePassEncoder {
public:
    WebComputePass(std::shared_ptr<EncoderState> state, wgpu::ComputePassEncoder pass)
        : state_(std::move(state)), pass_(std::move(pass)) {}
    ~WebComputePass() override {
        if (!ended_) {
            pass_.End();
            state_->passOpen = false;
            state_->abandoned = true;
        }
    }

    Result<void> setPipeline(const ComputePipeline& pipeline) override {
        if (auto status = check(); !status) return status.error();
        auto* web = dynamic_cast<const WebComputePipeline*>(&pipeline);
        if (!web || web->context != state_->context) return invalid("Incompatible compute pipeline");
        if (layout_ != web->layout) {
            if (resourcesBound_) pass_.SetBindGroup(0, nullptr);
            resourcesBound_ = false;
        }
        pass_.SetPipeline(web->pipeline);
        layout_ = web->layout;
        return {};
    }

    Result<void> setResourceSet(const ResourceSet& resources) override {
        if (auto status = check(); !status) return status.error();
        if (!layout_) return invalidState("Bind the compute pipeline before its resources");
        auto* web = dynamic_cast<const WebResourceSet*>(&resources);
        if (!web || web->context != state_->context || web->layout != layout_)
            return invalid("Resource set is incompatible with compute pipeline");
        pass_.SetBindGroup(0, web->group);
        resourcesBound_ = true;
        return {};
    }

    Result<void> dispatch(uint32_t x, uint32_t y, uint32_t z) override {
        if (auto status = check(); !status) return status.error();
        if (!layout_ || (!layout_->empty() && !resourcesBound_))
            return invalidState("Dispatch requires a compute pipeline and its resources");
        const auto limit = state_->context->capabilities.maxComputeWorkgroupsPerDimension;
        if (x > limit || y > limit || z > limit) return invalid("Dispatch exceeds device workgroup-count limit");
        pass_.DispatchWorkgroups(x, y, z);
        return {};
    }

    Result<void> end() override {
        if (auto status = check(); !status) return status.error();
        pass_.End();
        ended_ = true;
        state_->passOpen = false;
        return {};
    }

private:
    Result<void> check() const {
        if (ended_ || state_->abandoned) return invalidState("Compute pass has ended");
        return state_->context->check();
    }

    std::shared_ptr<EncoderState> state_;
    wgpu::ComputePassEncoder pass_;
    std::shared_ptr<const ComputeLayout> layout_;
    bool resourcesBound_ = false;
    bool ended_ = false;
};

struct WebCommands final : CommandBuffer {
    std::shared_ptr<Context> context;
    std::vector<std::shared_ptr<FrameState>> frames;
    wgpu::CommandBuffer commands;
    WebCommands(std::shared_ptr<Context> context, std::vector<std::shared_ptr<FrameState>> frames,
                wgpu::CommandBuffer commands)
        : context(std::move(context)), frames(std::move(frames)), commands(std::move(commands)) {}
};

class WebEncoder final : public CommandEncoder {
public:
    explicit WebEncoder(std::shared_ptr<EncoderState> state) : state_(std::move(state)) {}

    Result<std::unique_ptr<RenderPassEncoder>> beginRenderPass(const Texture& target, Color clear) override {
        if (auto status = check(); !status) return status.error();
        auto* web = dynamic_cast<const WebTexture*>(&target);
        if (!web || web->context != state_->context || !web->active() || !hasUsage(web->usage(), TextureUsage::RenderAttachment)) return invalid("Invalid render target");
        wgpu::RenderPassColorAttachment attachment{};
        attachment.view = web->texture.CreateView();
        attachment.loadOp = wgpu::LoadOp::Clear;
        attachment.storeOp = wgpu::StoreOp::Store;
        attachment.clearValue = {clear.r, clear.g, clear.b, clear.a};
        wgpu::RenderPassDescriptor desc{};
        desc.colorAttachmentCount = 1;
        desc.colorAttachments = &attachment;
        auto pass = state_->encoder.BeginRenderPass(&desc);
        if (web->frame) state_->frames.push_back(web->frame);
        state_->passOpen = true;
        return std::unique_ptr<RenderPassEncoder>(std::make_unique<WebRenderPass>(state_, std::move(pass), web->colorFormat));
    }

    Result<std::unique_ptr<ComputePassEncoder>> beginComputePass() override {
        if (auto status = check(); !status) return status.error();
        auto pass = state_->encoder.BeginComputePass();
        if (!pass) return backendError("WebGPU compute pass creation failed");
        state_->passOpen = true;
        return std::unique_ptr<ComputePassEncoder>(std::make_unique<WebComputePass>(state_, std::move(pass)));
    }

    Result<void> copyBufferToBuffer(const Buffer& source, uint64_t sourceOffset, const Buffer& destination,
                                    uint64_t destinationOffset, uint64_t size) override {
        if (auto status = check(); !status) return status.error();
        auto* from = dynamic_cast<const WebBuffer*>(&source);
        auto* to = dynamic_cast<const WebBuffer*>(&destination);
        if (!from || !to || from == to || from->context != state_->context || to->context != state_->context ||
            !hasUsage(from->desc.usage, BufferUsage::CopySource) || !hasUsage(to->desc.usage, BufferUsage::CopyDestination))
            return invalid("Invalid buffer copy resources");
        if (sourceOffset % 4 || destinationOffset % 4 || size % 4 ||
            !validRange(sourceOffset, size, from->desc.size) || !validRange(destinationOffset, size, to->desc.size))
            return invalid("Invalid buffer copy alignment or range");
        state_->encoder.CopyBufferToBuffer(from->buffer, sourceOffset, to->buffer, destinationOffset, size);
        return {};
    }

    Result<void> copyTextureToBuffer(const Texture& source, const Buffer& destination, uint32_t rowBytes) override {
        if (auto status = check(); !status) return status.error();
        auto* texture = dynamic_cast<const WebTexture*>(&source);
        auto* buffer = dynamic_cast<const WebBuffer*>(&destination);
        if (!texture || !buffer || texture->context != state_->context || buffer->context != state_->context ||
            !texture->active() || !hasUsage(texture->usage(), TextureUsage::CopySource) ||
            !hasUsage(buffer->desc.usage, BufferUsage::CopyDestination)) return invalid("Invalid copy resources");
        auto widthBytes = uint64_t{texture->size.width} * texelBytes(texture->format());
        auto requiredBytes = uint64_t{rowBytes} * (texture->size.height - 1) + widthBytes;
        if (rowBytes % 256 || rowBytes < widthBytes || requiredBytes > buffer->desc.size) return invalid("Invalid texture copy row stride or size");
        wgpu::TexelCopyTextureInfo from{};
        from.texture = texture->texture;
        from.aspect = wgpu::TextureAspect::All;
        wgpu::TexelCopyBufferInfo to{};
        to.buffer = buffer->buffer;
        to.layout.bytesPerRow = rowBytes;
        to.layout.rowsPerImage = texture->size.height;
        const wgpu::Extent3D extent{texture->size.width, texture->size.height, 1};
        state_->encoder.CopyTextureToBuffer(&from, &to, &extent);
        if (texture->frame) state_->frames.push_back(texture->frame);
        return {};
    }

    Result<void> copyBufferToTexture(const Buffer& source, const Texture& destination, uint32_t rowBytes) override {
        if (auto status = check(); !status) return status.error();
        auto* buffer = dynamic_cast<const WebBuffer*>(&source);
        auto* texture = dynamic_cast<const WebTexture*>(&destination);
        if (!buffer || !texture || buffer->context != state_->context || texture->context != state_->context || !texture->active() ||
            !hasUsage(buffer->desc.usage, BufferUsage::CopySource) || !hasUsage(texture->usage(), TextureUsage::CopyDestination))
            return invalid("Invalid buffer-to-texture copy resources");
        const auto widthBytes = uint64_t{texture->size.width} * texelBytes(texture->format());
        const auto requiredBytes = uint64_t{rowBytes} * (texture->size.height - 1) + widthBytes;
        if (rowBytes % 256 || rowBytes < widthBytes || requiredBytes > buffer->desc.size)
            return invalid("Invalid buffer-to-texture row stride or size");
        wgpu::TexelCopyBufferInfo from{};
        from.buffer = buffer->buffer;
        from.layout.bytesPerRow = rowBytes;
        from.layout.rowsPerImage = texture->size.height;
        wgpu::TexelCopyTextureInfo to{};
        to.texture = texture->texture;
        to.aspect = wgpu::TextureAspect::All;
        const wgpu::Extent3D extent{texture->size.width, texture->size.height, 1};
        state_->encoder.CopyBufferToTexture(&from, &to, &extent);
        if (texture->frame) state_->frames.push_back(texture->frame);
        return {};
    }

    Result<std::unique_ptr<CommandBuffer>> finish() override {
        if (auto status = check(); !status) return status.error();
        state_->finished = true;
        auto commands = state_->encoder.Finish();
        return std::unique_ptr<CommandBuffer>(std::make_unique<WebCommands>(state_->context, std::move(state_->frames), std::move(commands)));
    }

private:
    Result<void> check() const {
        if (state_->finished || state_->passOpen || state_->abandoned) return invalidState("Command encoder cannot record in its current state");
        return state_->context->check();
    }
    std::shared_ptr<EncoderState> state_;
};

struct Completion {
    bool complete = false;
    std::optional<Error> error;
    std::optional<double> latencyMs;
    std::vector<std::shared_ptr<void>> retained;
};

class WebSubmission final : public SubmissionToken {
public:
    WebSubmission(std::shared_ptr<Context> context, std::shared_ptr<ScopeResult> scope, wgpu::Future scopeFuture,
                  std::shared_ptr<Completion> completion, wgpu::Future future)
        : context_(std::move(context)), scope_(std::move(scope)), scopeFuture_(scopeFuture),
          completion_(std::move(completion)), future_(future) {}

    Result<bool> poll() const override {
        if (auto status = context_->check(); !status) return status.error();
        if (!scope_->complete || !completion_->complete) return false;
        if (scope_->error) return *scope_->error;
        if (completion_->error) return *completion_->error;
        return true;
    }

    std::optional<double> completionLatencyMs() const noexcept override { return completion_->latencyMs; }

    void retainUntilComplete(std::shared_ptr<void> resource) override {
        if (!completion_->complete && resource) completion_->retained.push_back(std::move(resource));
    }

    Result<void> wait() override {
        if (!scope_->complete) {
            if (auto status = context_->wait(scopeFuture_); !status) return status.error();
        }
        if (!completion_->complete) {
            if (auto status = context_->wait(future_); !status) return status.error();
        }
        auto status = poll();
        if (!status) return status.error();
        if (!status.value()) return backendError("WebGPU submission wait completed without both callbacks");
        return {};
    }

private:
    std::shared_ptr<Context> context_;
    std::shared_ptr<ScopeResult> scope_;
    wgpu::Future scopeFuture_;
    std::shared_ptr<Completion> completion_;
    wgpu::Future future_;
};

class WebReadback final : public ReadbackTicket {
public:
    WebReadback(std::shared_ptr<Context> context, wgpu::Buffer buffer, size_t offset, size_t size,
                std::shared_ptr<Completion> completion, wgpu::Future future)
        : context_(std::move(context)), buffer_(std::move(buffer)), offset_(offset), size_(size),
          completion_(std::move(completion)), future_(future) {}
    ~WebReadback() override { cancel(); }

    Result<std::optional<std::vector<std::byte>>> poll() override {
        if (finished_) return invalidState("Readback ticket already consumed or cancelled");
        if (auto status = context_->check(); !status) { cancel(); return status.error(); }
        if (!completion_->complete) return std::optional<std::vector<std::byte>>{};
        if (completion_->error) { finished_ = true; return *completion_->error; }
        const auto* mapped = static_cast<const std::byte*>(buffer_.GetConstMappedRange(offset_, size_));
        if (!mapped) { cancel(); return backendError("WebGPU mapped range unavailable"); }
        std::vector<std::byte> data(mapped, mapped + size_);
        buffer_.Unmap();
        finished_ = true;
        return std::optional<std::vector<std::byte>>(std::move(data));
    }

    Result<std::vector<std::byte>> wait() override {
        if (finished_) return invalidState("Readback ticket already consumed or cancelled");
        if (!completion_->complete) {
            if (auto status = context_->wait(future_); !status) { cancel(); return status.error(); }
        }
        auto data = poll();
        if (!data) return data.error();
        if (!data.value()) { cancel(); return backendError("WebGPU mapping did not complete after wait"); }
        return std::move(*data.value());
    }

    void cancel() noexcept override {
        if (finished_) return;
        finished_ = true;
        if (context_->check() && buffer_.GetMapState() != wgpu::BufferMapState::Unmapped) buffer_.Unmap();
    }

private:
    std::shared_ptr<Context> context_;
    wgpu::Buffer buffer_;
    size_t offset_;
    size_t size_;
    std::shared_ptr<Completion> completion_;
    wgpu::Future future_;
    bool finished_ = false;
};

wgpu::BufferUsage nativeUsage(BufferUsage usage) {
    wgpu::BufferUsage result = wgpu::BufferUsage::None;
    if (hasUsage(usage, BufferUsage::Vertex)) result |= wgpu::BufferUsage::Vertex;
    if (hasUsage(usage, BufferUsage::CopySource)) result |= wgpu::BufferUsage::CopySrc;
    if (hasUsage(usage, BufferUsage::CopyDestination)) result |= wgpu::BufferUsage::CopyDst;
    if (hasUsage(usage, BufferUsage::MapRead)) result |= wgpu::BufferUsage::MapRead;
    if (hasUsage(usage, BufferUsage::Storage)) result |= wgpu::BufferUsage::Storage;
    return result;
}

std::optional<wgpu::VertexFormat> vertexFormat(VertexFormat format) {
    switch (format) {
    case VertexFormat::Float32x2: return wgpu::VertexFormat::Float32x2;
    case VertexFormat::Float32x3: return wgpu::VertexFormat::Float32x3;
    case VertexFormat::Float32x4: return wgpu::VertexFormat::Float32x4;
    }
    return std::nullopt;
}

class WebDevice final : public Device {
public:
    explicit WebDevice(std::shared_ptr<Context> context) : context(std::move(context)) {}
    const Capabilities& capabilities() const noexcept override { return context->capabilities; }
    Result<void> health() const override { return context->check(); }

    Result<std::unique_ptr<Buffer>> createBuffer(BufferDesc desc, std::span<const std::byte> data) override {
        if (auto status = context->check(); !status) return status.error();
        constexpr auto all = BufferUsage::Vertex | BufferUsage::CopySource | BufferUsage::CopyDestination |
            BufferUsage::MapRead | BufferUsage::Storage;
        if (!desc.size || desc.size % 4 || desc.size > capabilities().maxBufferSize || desc.size > SIZE_MAX ||
            data.size() > desc.size || (static_cast<uint32_t>(desc.usage) & ~static_cast<uint32_t>(all)) || !static_cast<uint32_t>(desc.usage)) return invalid("Invalid buffer descriptor");
        if (hasUsage(desc.usage, BufferUsage::MapRead) &&
            (hasUsage(desc.usage, BufferUsage::Vertex) || hasUsage(desc.usage, BufferUsage::CopySource) ||
            hasUsage(desc.usage, BufferUsage::Storage))) return invalid("MapRead buffer may only be combined with CopyDestination");
        wgpu::BufferDescriptor native{};
        native.size = desc.size;
        native.usage = nativeUsage(desc.usage);
        native.mappedAtCreation = !data.empty();
        context->device.PushErrorScope(wgpu::ErrorFilter::Validation);
        auto buffer = context->device.CreateBuffer(&native);
        if (auto status = finishValidationScope(*context); !status) return status.error();
        if (!buffer) return backendError("WebGPU buffer allocation failed");
        if (!data.empty()) {
            auto* mapped = static_cast<std::byte*>(buffer.GetMappedRange(0, static_cast<size_t>(desc.size)));
            if (!mapped) return backendError("WebGPU buffer mapping failed");
            std::memcpy(mapped, data.data(), data.size());
            buffer.Unmap();
        }
        return std::unique_ptr<Buffer>(std::make_unique<WebBuffer>(context, desc, std::move(buffer)));
    }

    Result<std::unique_ptr<Texture>> createTexture(TextureDesc desc) override {
        if (auto status = context->check(); !status) return status.error();
        constexpr auto all = TextureUsage::RenderAttachment | TextureUsage::CopySource | TextureUsage::CopyDestination |
            TextureUsage::Storage | TextureUsage::Sampled;
        if (!desc.extent.width || !desc.extent.height || desc.extent.width > capabilities().maxTextureDimension2D ||
            desc.extent.height > capabilities().maxTextureDimension2D || !texelBytes(desc.format) ||
            !static_cast<uint32_t>(desc.usage) || (static_cast<uint32_t>(desc.usage) & ~static_cast<uint32_t>(all)))
            return invalid("Invalid texture descriptor");
        if (hasUsage(desc.usage, TextureUsage::Storage) && desc.format != TextureFormat::RGBA32Float)
            return Error{ErrorCode::Unsupported, "Only RGBA32Float storage textures are implemented"};
        wgpu::TextureDescriptor native{};
        native.dimension = wgpu::TextureDimension::e2D;
        native.size = {desc.extent.width, desc.extent.height, 1};
        native.format = nativeFormat(desc.format);
        native.usage = nativeUsage(desc.usage);
        context->device.PushErrorScope(wgpu::ErrorFilter::Validation);
        auto texture = context->device.CreateTexture(&native);
        if (auto status = finishValidationScope(*context); !status) return status.error();
        if (!texture) return backendError("WebGPU texture creation failed");
        return std::unique_ptr<Texture>(std::make_unique<WebTexture>(context, nullptr, desc.extent, desc.format, desc.usage, std::move(texture)));
    }

    Result<void> writeBuffer(const Buffer& buffer, uint64_t offset, std::span<const std::byte> data) override {
        if (auto status = context->check(); !status) return status.error();
        const auto* web = dynamic_cast<const WebBuffer*>(&buffer);
        if (!web || web->context != context || !hasUsage(web->desc.usage, BufferUsage::CopyDestination) ||
            offset % 4 || data.size() % 4 || !validRange(offset, data.size(), web->desc.size) ||
            web->buffer.GetMapState() != wgpu::BufferMapState::Unmapped)
            return invalid("Invalid queue write buffer range or usage");
        context->device.PushErrorScope(wgpu::ErrorFilter::Validation);
        context->queue.WriteBuffer(web->buffer, offset, data.data(), data.size());
        return finishValidationScope(*context);
    }

    Result<std::unique_ptr<GraphicsPipeline>> createGraphicsPipeline(const GraphicsPipelineDesc& desc) override {
        if (auto status = context->check(); !status) return status.error();
        if (desc.wgsl.empty() || desc.vertexEntry.empty() || desc.fragmentEntry.empty() ||
            desc.vertexStride % 4 || desc.vertexStride > context->limits.maxVertexBufferArrayStride ||
            desc.attributes.size() > context->limits.maxVertexAttributes || (desc.attributes.empty() != (desc.vertexStride == 0))) return invalid("Invalid graphics pipeline descriptor");

        std::vector<wgpu::VertexAttribute> attributes;
        for (const auto& attribute : desc.attributes) {
            const auto format = vertexFormat(attribute.format);
            if (!format) return invalid("Unsupported vertex attribute format");
            wgpu::VertexAttribute native{};
            native.shaderLocation = attribute.location;
            native.offset = attribute.offset;
            native.format = *format;
            attributes.push_back(native);
        }
        auto shader = createShaderModule(*context, desc.wgsl);
        if (!shader) return shader.error();

        wgpu::VertexBufferLayout layout{};
        layout.arrayStride = desc.vertexStride;
        layout.stepMode = wgpu::VertexStepMode::Vertex;
        layout.attributeCount = attributes.size();
        layout.attributes = attributes.data();
        wgpu::ColorTargetState target{};
        target.format = nativeFormat(desc.colorFormat);
        wgpu::FragmentState fragment{};
        fragment.module = shader.value();
        fragment.entryPoint = std::string_view(desc.fragmentEntry);
        fragment.targetCount = 1;
        fragment.targets = &target;
        wgpu::RenderPipelineDescriptor pipelineDesc{};
        pipelineDesc.vertex.module = shader.value();
        pipelineDesc.vertex.entryPoint = std::string_view(desc.vertexEntry);
        pipelineDesc.vertex.bufferCount = attributes.empty() ? 0 : 1;
        pipelineDesc.vertex.buffers = attributes.empty() ? nullptr : &layout;
        pipelineDesc.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        pipelineDesc.fragment = &fragment;

        struct PipelineResult { wgpu::RenderPipeline pipeline; std::string message; };
        auto result = std::make_shared<PipelineResult>();
        auto future = context->device.CreateRenderPipelineAsync(&pipelineDesc, waitMode,
            [result](wgpu::CreatePipelineAsyncStatus status, wgpu::RenderPipeline pipeline, wgpu::StringView message) {
                if (status == wgpu::CreatePipelineAsyncStatus::Success) result->pipeline = std::move(pipeline);
                else result->message = messageText(message);
            });
        if (auto status = context->wait(future); !status) return status.error();
        if (!result->pipeline) return Error{ErrorCode::Validation, "Pipeline creation failed: " + result->message};
        return std::unique_ptr<GraphicsPipeline>(std::make_unique<WebPipeline>(context, desc.colorFormat, desc.vertexStride, std::move(result->pipeline)));
    }

    Result<std::unique_ptr<ComputePipeline>> createComputePipeline(const ComputePipelineDesc& desc) override {
        if (auto status = context->check(); !status) return status.error();
        const auto& limits = context->limits;
        if (desc.wgsl.empty() || desc.entry.empty() || desc.storageBindings.size() > limits.maxStorageBuffersPerShaderStage ||
            desc.storageTextures.size() > limits.maxStorageTexturesPerShaderStage || desc.sampledTextures.size() > limits.maxSampledTexturesPerShaderStage ||
            desc.storageBindings.size() + desc.storageTextures.size() + desc.sampledTextures.size() > limits.maxBindingsPerBindGroup)
            return invalid("Invalid compute pipeline descriptor");

        std::vector<wgpu::BindGroupLayoutEntry> entries;
        for (const auto& binding : desc.storageBindings) {
            if (binding.binding >= limits.maxBindingsPerBindGroup || !binding.minBindingSize || binding.minBindingSize % 4 ||
                binding.minBindingSize > limits.maxStorageBufferBindingSize ||
                (binding.access != StorageAccess::ReadOnly && binding.access != StorageAccess::ReadWrite) ||
                std::ranges::any_of(entries, [&](const auto& entry) { return entry.binding == binding.binding; }))
                return invalid("Invalid or duplicate compute storage binding layout");
            wgpu::BindGroupLayoutEntry entry{};
            entry.binding = binding.binding;
            entry.visibility = wgpu::ShaderStage::Compute;
            entry.buffer.type = binding.access == StorageAccess::ReadOnly ? wgpu::BufferBindingType::ReadOnlyStorage : wgpu::BufferBindingType::Storage;
            entry.buffer.minBindingSize = binding.minBindingSize;
            entries.push_back(entry);
        }
        const auto bindingAvailable = [&](uint32_t binding) {
            return binding < limits.maxBindingsPerBindGroup && std::ranges::none_of(entries, [&](const auto& entry) { return entry.binding == binding; });
        };
        for (const auto& binding : desc.storageTextures) {
            if (!bindingAvailable(binding.binding) || binding.format != TextureFormat::RGBA32Float)
                return invalid("Invalid or duplicate storage texture binding layout");
            wgpu::BindGroupLayoutEntry entry{};
            entry.binding = binding.binding;
            entry.visibility = wgpu::ShaderStage::Compute;
            entry.storageTexture.access = wgpu::StorageTextureAccess::WriteOnly;
            entry.storageTexture.format = nativeFormat(binding.format);
            entry.storageTexture.viewDimension = wgpu::TextureViewDimension::e2D;
            entries.push_back(entry);
        }
        for (const auto& binding : desc.sampledTextures) {
            if (!bindingAvailable(binding.binding) || !texelBytes(binding.format)) return invalid("Invalid or duplicate sampled texture binding layout");
            wgpu::BindGroupLayoutEntry entry{};
            entry.binding = binding.binding;
            entry.visibility = wgpu::ShaderStage::Compute;
            entry.texture.sampleType = wgpu::TextureSampleType::UnfilterableFloat;
            entry.texture.viewDimension = wgpu::TextureViewDimension::e2D;
            entries.push_back(entry);
        }
        auto shader = createShaderModule(*context, desc.wgsl);
        if (!shader) return shader.error();

        auto layout = std::make_shared<ComputeLayout>();
        layout->bindings = desc.storageBindings;
        layout->storageTextures = desc.storageTextures;
        layout->sampledTextures = desc.sampledTextures;
        wgpu::BindGroupLayoutDescriptor groupDesc{};
        groupDesc.entryCount = entries.size();
        groupDesc.entries = entries.empty() ? nullptr : entries.data();
        context->device.PushErrorScope(wgpu::ErrorFilter::Validation);
        layout->bindGroupLayout = context->device.CreateBindGroupLayout(&groupDesc);
        if (auto status = finishValidationScope(*context); !status) return status.error();
        if (!layout->bindGroupLayout) return backendError("WebGPU compute binding layout creation failed");

        wgpu::PipelineLayoutDescriptor layoutDesc{};
        layoutDesc.bindGroupLayoutCount = entries.empty() ? 0 : 1;
        layoutDesc.bindGroupLayouts = entries.empty() ? nullptr : &layout->bindGroupLayout;
        context->device.PushErrorScope(wgpu::ErrorFilter::Validation);
        auto pipelineLayout = context->device.CreatePipelineLayout(&layoutDesc);
        if (auto status = finishValidationScope(*context); !status) return status.error();
        if (!pipelineLayout) return backendError("WebGPU compute pipeline layout creation failed");

        wgpu::ComputePipelineDescriptor native{};
        native.layout = pipelineLayout;
        native.compute.module = shader.value();
        native.compute.entryPoint = std::string_view(desc.entry);
        struct PipelineResult { wgpu::ComputePipeline pipeline; std::string message; };
        auto result = std::make_shared<PipelineResult>();
        auto future = context->device.CreateComputePipelineAsync(&native, waitMode,
            [result](wgpu::CreatePipelineAsyncStatus status, wgpu::ComputePipeline pipeline, wgpu::StringView message) {
                if (status == wgpu::CreatePipelineAsyncStatus::Success) result->pipeline = std::move(pipeline);
                else result->message = messageText(message);
            });
        if (auto status = context->wait(future); !status) return status.error();
        if (!result->pipeline) return Error{ErrorCode::Validation, "Compute pipeline creation failed: " + result->message};
        return std::unique_ptr<ComputePipeline>(std::make_unique<WebComputePipeline>(context, std::move(layout), std::move(result->pipeline)));
    }

    Result<std::unique_ptr<ResourceSet>> createResourceSet(const ComputePipeline& pipeline,
                                                         std::span<const BufferBinding> bindings,
                                                         std::span<const TextureBinding> textures) override {
        if (auto status = context->check(); !status) return status.error();
        const auto* web = dynamic_cast<const WebComputePipeline*>(&pipeline);
        if (!web || web->context != context || web->layout->bindings.size() != bindings.size() ||
            web->layout->storageTextures.size() + web->layout->sampledTextures.size() != textures.size() || web->layout->empty())
            return invalid("Invalid compute resource set layout or binding count");

        std::vector<wgpu::BindGroupEntry> entries;
        entries.reserve(bindings.size() + textures.size());
        for (const auto& layoutBinding : web->layout->bindings) {
            const auto binding = std::ranges::find_if(bindings, [&](const auto& entry) { return entry.binding == layoutBinding.binding; });
            if (binding == bindings.end()) return invalid("Missing compute resource binding");
            const auto* buffer = dynamic_cast<const WebBuffer*>(binding->buffer);
            if (!buffer || buffer->context != context || !hasUsage(buffer->desc.usage, BufferUsage::Storage))
                return invalid("Invalid storage buffer resource");
            if (binding->offset % context->limits.minStorageBufferOffsetAlignment || binding->size % 4 ||
                binding->size < layoutBinding.minBindingSize || binding->size > context->limits.maxStorageBufferBindingSize ||
                !validRange(binding->offset, binding->size, buffer->desc.size))
                return invalid("Invalid storage buffer binding alignment or range");

            // Compatible read-only aliases are permitted; overlapping writable ranges are rejected.
            for (const auto& previous : entries) {
                if (previous.buffer.Get() != buffer->buffer.Get() || previous.offset + previous.size <= binding->offset ||
                    binding->offset + binding->size <= previous.offset) continue;
                const auto previousLayout = std::ranges::find_if(web->layout->bindings,
                    [&](const auto& entry) { return entry.binding == previous.binding; });
                if (layoutBinding.access == StorageAccess::ReadWrite || previousLayout->access == StorageAccess::ReadWrite)
                    return invalid("Overlapping writable storage buffer bindings");
            }
            wgpu::BindGroupEntry entry{};
            entry.binding = binding->binding;
            entry.buffer = buffer->buffer;
            entry.offset = binding->offset;
            entry.size = binding->size;
            entries.push_back(entry);
        }
        std::vector<const WebTexture*> writtenTextures;
        const auto addTexture = [&](uint32_t index, TextureFormat format, TextureUsage usage) -> Result<void> {
            const auto binding = std::ranges::find_if(textures, [&](const auto& entry) { return entry.binding == index; });
            if (binding == textures.end()) return invalid("Missing texture resource binding");
            const auto* texture = dynamic_cast<const WebTexture*>(binding->texture);
            if (!texture || texture->context != context || texture->frame || !texture->active() || texture->format() != format ||
                !hasUsage(texture->usage(), usage)) return invalid("Invalid texture resource binding");
            if (std::ranges::find(writtenTextures, texture) != writtenTextures.end()) return invalid("Texture aliases a writable binding");
            if (usage == TextureUsage::Storage) writtenTextures.push_back(texture);
            wgpu::BindGroupEntry entry{};
            entry.binding = index;
            entry.textureView = texture->texture.CreateView();
            entries.push_back(entry);
            return {};
        };
        for (const auto& binding : web->layout->storageTextures) {
            if (auto status = addTexture(binding.binding, binding.format, TextureUsage::Storage); !status) return status.error();
        }
        for (const auto& binding : web->layout->sampledTextures) {
            if (auto status = addTexture(binding.binding, binding.format, TextureUsage::Sampled); !status) return status.error();
        }
        wgpu::BindGroupDescriptor native{};
        native.layout = web->layout->bindGroupLayout;
        native.entryCount = entries.size();
        native.entries = entries.data();
        context->device.PushErrorScope(wgpu::ErrorFilter::Validation);
        auto group = context->device.CreateBindGroup(&native);
        if (auto status = finishValidationScope(*context); !status) return status.error();
        if (!group) return backendError("WebGPU compute resource set creation failed");
        return std::unique_ptr<ResourceSet>(std::make_unique<WebResourceSet>(context, web->layout, std::move(group)));
    }

    Result<std::unique_ptr<CommandEncoder>> createCommandEncoder() override {
        if (auto status = context->check(); !status) return status.error();
        auto state = std::make_shared<EncoderState>();
        state->context = context;
        state->encoder = context->device.CreateCommandEncoder();
        return std::unique_ptr<CommandEncoder>(std::make_unique<WebEncoder>(std::move(state)));
    }

    Result<std::unique_ptr<SubmissionToken>> submit(std::unique_ptr<CommandBuffer> commands) override {
        if (auto status = context->check(); !status) return status.error();
        auto* web = dynamic_cast<WebCommands*>(commands.get());
        if (!web || web->context != context) return invalid("Invalid command buffer");
        if (std::ranges::any_of(web->frames, [](const auto& frame) { return !frame->active; })) return invalidState("Command buffer references an expired surface frame");
        context->device.PushErrorScope(wgpu::ErrorFilter::Validation);
        const auto submittedAt = std::chrono::steady_clock::now();
        context->queue.Submit(1, &web->commands);
        for (auto& frame : web->frames) frame->submitted = true;
        auto scope = std::make_shared<ScopeResult>();
        const auto scopeFuture = popValidationScope(*context, scope, wgpu::CallbackMode::AllowSpontaneous);
        auto completion = std::make_shared<Completion>();
        const auto future = context->queue.OnSubmittedWorkDone(wgpu::CallbackMode::AllowSpontaneous,
            [completion, submittedAt](wgpu::QueueWorkDoneStatus status, wgpu::StringView message) {
                if (status != wgpu::QueueWorkDoneStatus::Success) completion->error = backendError(messageText(message));
                completion->latencyMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - submittedAt).count();
                completion->complete = true;
                completion->retained.clear();
            });
        return std::unique_ptr<SubmissionToken>(std::make_unique<WebSubmission>(context, scope, scopeFuture, completion, future));
    }

    Result<std::unique_ptr<ReadbackTicket>> beginReadBuffer(Buffer& buffer, uint64_t offset, uint64_t byteCount) override {
        if (auto status = context->check(); !status) return status.error();
        auto* web = dynamic_cast<WebBuffer*>(&buffer);
        if (!web || web->context != context || !hasUsage(web->desc.usage, BufferUsage::MapRead)) return invalid("Buffer does not support readback");
        if (offset % 8 || byteCount % 4 || !validRange(offset, byteCount, web->desc.size))
            return invalid("Invalid mapped readback alignment or range");
        if (web->buffer.GetMapState() != wgpu::BufferMapState::Unmapped) return invalidState("Buffer already has a mapping or pending readback");
        auto completion = std::make_shared<Completion>();
        const size_t start = static_cast<size_t>(offset);
        const size_t size = static_cast<size_t>(byteCount);
        auto future = web->buffer.MapAsync(wgpu::MapMode::Read, start, size, wgpu::CallbackMode::AllowSpontaneous,
            [completion](wgpu::MapAsyncStatus status, wgpu::StringView message) {
                if (status != wgpu::MapAsyncStatus::Success) completion->error = backendError(messageText(message));
                completion->complete = true;
            });
        return std::unique_ptr<ReadbackTicket>(std::make_unique<WebReadback>(context, web->buffer, start, size, std::move(completion), future));
    }

    std::shared_ptr<Context> context;
};

} // namespace

Result<std::unique_ptr<Device>> createDevice() {
    if (!browserHasWebGPU()) return Error{ErrorCode::BackendUnavailable, "WebGPU requires a supported browser and secure origin"};
    auto context = std::make_shared<Context>();
    const auto timedWait = wgpu::InstanceFeatureName::TimedWaitAny;
    wgpu::InstanceDescriptor instanceDesc{};
    instanceDesc.requiredFeatureCount = 1;
    instanceDesc.requiredFeatures = &timedWait;
    context->instance = wgpu::CreateInstance(&instanceDesc);
    if (!context->instance) return Error{ErrorCode::BackendUnavailable, "WebGPU instance unavailable"};

    auto adapterError = std::make_shared<std::string>();
    wgpu::RequestAdapterOptions options{};
    options.powerPreference = wgpu::PowerPreference::HighPerformance;
    auto adapterFuture = context->instance.RequestAdapter(&options, waitMode,
        [context, adapterError](wgpu::RequestAdapterStatus status, wgpu::Adapter adapter, wgpu::StringView message) {
            if (status == wgpu::RequestAdapterStatus::Success) context->adapter = std::move(adapter);
            else *adapterError = messageText(message);
        });
    if (auto status = context->wait(adapterFuture); !status) return status.error();
    if (!context->adapter) return Error{ErrorCode::BackendUnavailable, "WebGPU adapter unavailable: " + *adapterError};

    wgpu::DeviceDescriptor deviceDesc{};
    deviceDesc.SetDeviceLostCallback(wgpu::CallbackMode::AllowSpontaneous,
        [weak = std::weak_ptr<Context>(context)](const wgpu::Device&, wgpu::DeviceLostReason, wgpu::StringView message) {
            if (auto state = weak.lock()) state->lost = Error{ErrorCode::DeviceLost, "WebGPU device lost: " + messageText(message)};
        });
    deviceDesc.SetUncapturedErrorCallback([](const wgpu::Device&, wgpu::ErrorType, wgpu::StringView message) {
        std::cerr << "Uncaptured WebGPU error: " << messageText(message) << '\n';
    });
    auto deviceError = std::make_shared<std::string>();
    auto deviceFuture = context->adapter.RequestDevice(&deviceDesc, waitMode,
        [context, deviceError](wgpu::RequestDeviceStatus status, wgpu::Device device, wgpu::StringView message) {
            if (status == wgpu::RequestDeviceStatus::Success) context->device = std::move(device);
            else *deviceError = messageText(message);
        });
    if (auto status = context->wait(deviceFuture); !status) return status.error();
    if (!context->device) return Error{ErrorCode::BackendUnavailable, "WebGPU device unavailable: " + *deviceError};
    context->queue = context->device.GetQueue();
    if (context->device.GetLimits(&context->limits) != wgpu::Status::Success) return backendError("Cannot query WebGPU device limits");

    wgpu::AdapterInfo info;
    std::string description;
    if (context->adapter.GetInfo(&info) == wgpu::Status::Success) {
        description = messageText(info.vendor) + " " + messageText(info.architecture) + " " + messageText(info.description);
    }
    const auto& limits = context->limits;
    context->capabilities = {Backend::WebGPU, limits.maxBufferSize, limits.maxTextureDimension2D, std::move(description),
        limits.maxStorageBufferBindingSize, limits.maxStorageBuffersPerShaderStage, limits.minStorageBufferOffsetAlignment,
        limits.maxComputeInvocationsPerWorkgroup, limits.maxComputeWorkgroupSizeX, limits.maxComputeWorkgroupSizeY,
        limits.maxComputeWorkgroupSizeZ, limits.maxComputeWorkgroupsPerDimension, limits.maxComputeWorkgroupStorageSize,
        limits.maxStorageTexturesPerShaderStage, limits.maxSampledTexturesPerShaderStage};
    return std::unique_ptr<Device>(std::make_unique<WebDevice>(std::move(context)));
}

Result<std::unique_ptr<Surface>> createCanvasSurface(Device& device, const platform::CanvasDesc& desc) {
    auto* web = dynamic_cast<WebDevice*>(&device);
    if (!web || desc.selector.empty()) return invalid("Invalid WebGPU canvas descriptor");
    if (auto status = web->context->check(); !status) return status.error();
    wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector source{};
    source.selector = std::string_view(desc.selector);
    wgpu::SurfaceDescriptor native{};
    native.nextInChain = &source;
    auto surface = web->context->instance.CreateSurface(&native);
    if (!surface) return backendError("Cannot create WebGPU canvas surface: " + desc.selector);
    wgpu::SurfaceCapabilities capabilities;
    // The pinned Emdawnwebgpu port reports formats, but leaves usages unset.
    // Configure the actual canvas and check the usage on its acquired texture.
    if (surface.GetCapabilities(web->context->adapter, &capabilities) != wgpu::Status::Success || !capabilities.formatCount)
        return backendError("Cannot query WebGPU canvas formats");
    auto preferred = capabilities.formats[0];
    if (preferred != wgpu::TextureFormat::RGBA8Unorm && preferred != wgpu::TextureFormat::BGRA8Unorm) return Error{ErrorCode::Unsupported, "Canvas format unsupported"};
    auto format = preferred == wgpu::TextureFormat::RGBA8Unorm ? TextureFormat::RGBA8Unorm : TextureFormat::BGRA8Unorm;
    auto result = std::make_unique<WebSurface>(web->context, std::move(surface), format);
    if (auto status = result->resize(desc.extent); !status) return status.error();
    return std::unique_ptr<Surface>(std::move(result));
}

} // namespace hrender::rhi::webgpu
