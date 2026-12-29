#include <hrender/renderer/gaussian/GpuRenderer.hpp>
#include <hrender/renderer/gaussian/ShaderAbi.hpp>
#include <hrender/core/Timing.hpp>

#include "../../compute/GpuPass.hpp"
#include "GpuShaders.hpp"

#include <array>
#include <bit>
#include <limits>

namespace hrender::gaussian {
using namespace rhi;
namespace {

using compute::detail::GpuPass;
using compute::GpuScanStatus;
constexpr uint32_t workgroupSize = 128;

struct Pipelines {
    std::unique_ptr<GpuPreprocess> preprocess;
    std::unique_ptr<compute::GpuRadixSort> sort;
    std::unique_ptr<ComputePipeline> ranges;
    std::unique_ptr<ComputePipeline> raster;
    std::unique_ptr<ComputePipeline> tiledRaster;
    std::unique_ptr<ComputePipeline> display;
};

} // namespace

struct GpuGaussianRenderer::State {
    Device* device;
    std::shared_ptr<Pipelines> pipelines;
};

struct GpuGaussianFrame::State {
    std::shared_ptr<Pipelines> pipelines;
    std::unique_ptr<GpuPreprocessFrame> preprocess;
    std::unique_ptr<compute::RadixSortPlan> sort;
    std::unique_ptr<Buffer> ranges;
    std::unique_ptr<Texture> linearImage;
    std::unique_ptr<Buffer> display;
    std::unique_ptr<Buffer> displayParams;
    uint32_t rowBytes = 0;
    TextureFormat presentationFormat;
    std::vector<GpuPass> passes;
};

GpuGaussianRenderer::GpuGaussianRenderer(std::unique_ptr<State> state) : state_(std::move(state)) {}
GpuGaussianRenderer::~GpuGaussianRenderer() = default;
GpuGaussianFrame::GpuGaussianFrame(std::unique_ptr<State> state) : state_(std::move(state)) {}
GpuGaussianFrame::~GpuGaussianFrame() = default;

Result<std::unique_ptr<GpuGaussianRenderer>> GpuGaussianRenderer::create(Device& device) {
    if (!device.capabilities().maxStorageTexturesPerShaderStage || !device.capabilities().maxSampledTexturesPerShaderStage)
        return Error{ErrorCode::Unsupported, "Gaussian raster requires storage and sampled textures"};
    auto pipelines = std::make_shared<Pipelines>();
    auto pre = GpuPreprocess::create(device);
    if (!pre) return pre.error();
    pipelines->preprocess = std::move(pre).value();
    auto sort = compute::GpuRadixSort::create(device);
    if (!sort) return sort.error();
    pipelines->sort = std::move(sort).value();
    constexpr auto read = StorageAccess::ReadOnly;
    constexpr auto write = StorageAccess::ReadWrite;
    auto ranges = device.createComputePipeline({shaders::gaussianTileRange, "csMain",
        {{0, read, sizeof(abi::GpuTileReference)}, {1, read, sizeof(abi::GpuRenderParams)}, {2, write, sizeof(abi::GpuTileRange)}, {3, write, sizeof(GpuScanStatus)}}});
    if (!ranges) return ranges.error();
    pipelines->ranges = std::move(ranges).value();
    auto raster = device.createComputePipeline({shaders::gaussianRaster, "csMain",
        {{0, read, sizeof(abi::GpuProjectedGaussian)}, {1, read, sizeof(abi::GpuTileReference)}, {2, read, sizeof(abi::GpuTileRange)},
            {3, read, sizeof(abi::GpuRenderParams)}, {4, write, sizeof(GpuScanStatus)}}, {{5, TextureFormat::RGBA32Float}}, {}});
    if (!raster) return raster.error();
    pipelines->raster = std::move(raster).value();
    auto tiledRaster = device.createComputePipeline({shaders::gaussianRaster, "tiledMain",
        {{0, read, sizeof(abi::GpuProjectedGaussian)}, {1, read, sizeof(abi::GpuTileReference)}, {2, read, sizeof(abi::GpuTileRange)},
            {3, read, sizeof(abi::GpuRenderParams)}, {4, write, sizeof(GpuScanStatus)}}, {{5, TextureFormat::RGBA32Float}}, {}});
    if (!tiledRaster) return tiledRaster.error();
    pipelines->tiledRaster = std::move(tiledRaster).value();
    auto display = device.createComputePipeline({shaders::gaussianPresent, "csMain",
        {{0, read, sizeof(abi::GpuRenderParams)}, {1, write, sizeof(GpuScanStatus)}, {2, read, 16}, {3, write, 4}}, {}, {{4, TextureFormat::RGBA32Float}}});
    if (!display) return display.error();
    pipelines->display = std::move(display).value();
    return std::unique_ptr<GpuGaussianRenderer>(new GpuGaussianRenderer(std::make_unique<State>(State{&device, std::move(pipelines)})));
}

Result<std::unique_ptr<GpuGaussianFrame>> GpuGaussianRenderer::prepare(const SceneSnapshot& scene, const Camera& camera,
    const ReferenceSettings& settings, TextureFormat presentationFormat) const {
    auto input = uploadScene(scene);
    if (!input) return input.error();
    return prepare(std::move(input).value(), camera, settings, presentationFormat);
}

Result<std::shared_ptr<const GpuSceneInput>> GpuGaussianRenderer::uploadScene(const SceneSnapshot& scene) const {
    return state_->pipelines->preprocess->uploadScene(scene);
}

Result<std::unique_ptr<GpuGaussianFrame>> GpuGaussianRenderer::prepare(std::shared_ptr<const GpuSceneInput> input, const Camera& camera,
    const ReferenceSettings& settings, TextureFormat presentationFormat) const {
    if (presentationFormat != TextureFormat::RGBA8Unorm && presentationFormat != TextureFormat::BGRA8Unorm)
        return Error{ErrorCode::InvalidArgument, "Unsupported Gaussian presentation format"};
    const bool hasPlyColor = input && input->hasSphericalHarmonics();
    auto preprocess = state_->pipelines->preprocess->prepare(std::move(input), camera, settings);
    if (!preprocess) return preprocess.error();
    const auto grid = preprocess.value()->grid();
    const uint32_t tileCount = grid.columns * grid.rows;
    const uint32_t tileKeyBits = hasPlyColor ? std::bit_width(tileCount - 1) : 32u;
    auto sort = state_->pipelines->sort->prepare(preprocess.value()->references(), preprocess.value()->status(),
        preprocess.value()->referenceCapacity(), tileKeyBits);
    if (!sort) return sort.error();
    auto frame = std::make_unique<GpuGaussianFrame::State>();
    frame->pipelines = state_->pipelines;
    frame->preprocess = std::move(preprocess).value();
    frame->sort = std::move(sort).value();
    frame->presentationFormat = presentationFormat;
    const uint64_t pixelCount = uint64_t{settings.extent.width} * settings.extent.height;
    const uint64_t rowBytes = (uint64_t{settings.extent.width} * 4 + 255) & ~uint64_t{255};
    const uint64_t displayBytes = rowBytes * settings.extent.height;
    const uint64_t rangeBytes = uint64_t{tileCount} * sizeof(abi::GpuTileRange);
    auto& device = *state_->device;
    const auto& limits = device.capabilities();
    if (pixelCount > std::numeric_limits<uint32_t>::max() || rowBytes > std::numeric_limits<uint32_t>::max() ||
        displayBytes > SIZE_MAX || displayBytes > limits.maxBufferSize || displayBytes > limits.maxStorageBufferBindingSize ||
        rangeBytes > limits.maxBufferSize || rangeBytes > limits.maxStorageBufferBindingSize)
        return Error{ErrorCode::CapacityExceeded, "Gaussian raster output or tile ranges exceed device limits"};
    frame->rowBytes = static_cast<uint32_t>(rowBytes);
    auto ranges = device.createBuffer({rangeBytes, BufferUsage::Storage | BufferUsage::CopySource});
    if (!ranges) return ranges.error();
    frame->ranges = std::move(ranges).value();
    auto image = device.createTexture({settings.extent, TextureFormat::RGBA32Float,
        TextureUsage::Storage | TextureUsage::Sampled | TextureUsage::CopySource});
    if (!image) return image.error();
    frame->linearImage = std::move(image).value();
    auto display = device.createBuffer({displayBytes, BufferUsage::Storage | BufferUsage::CopySource});
    if (!display) return display.error();
    frame->display = std::move(display).value();
    const std::array<uint32_t, 4> displayParams{frame->rowBytes / 4, presentationFormat == TextureFormat::BGRA8Unorm ? 1u : 0u, 0, 0};
    auto params = device.createBuffer({sizeof(displayParams), BufferUsage::Storage}, std::as_bytes(std::span(displayParams)));
    if (!params) return params.error();
    frame->displayParams = std::move(params).value();
    const auto* gaussianParams = &frame->preprocess->parameters();
    const auto* status = &frame->sort->status();
    const auto* sorted = &frame->sort->sorted();
    const std::array rangeBindings{BufferBinding{0, sorted, 0, sorted->descriptor().size}, BufferBinding{1, gaussianParams, 0, sizeof(abi::GpuRenderParams)},
        BufferBinding{2, frame->ranges.get(), 0, rangeBytes}, BufferBinding{3, status, 0, sizeof(GpuScanStatus)}};
    auto rangePass = compute::detail::preparePass(device, *frame->pipelines->ranges, rangeBindings, tileCount, workgroupSize);
    if (!rangePass) return rangePass.error();
    frame->passes.push_back(std::move(rangePass).value());
    const auto* projected = &frame->preprocess->projected();
    const std::array rasterBindings{BufferBinding{0, projected, 0, projected->descriptor().size}, BufferBinding{1, sorted, 0, sorted->descriptor().size},
        BufferBinding{2, frame->ranges.get(), 0, rangeBytes}, BufferBinding{3, gaussianParams, 0, sizeof(abi::GpuRenderParams)}, BufferBinding{4, status, 0, sizeof(GpuScanStatus)}};
    const std::array rasterTextures{TextureBinding{5, frame->linearImage.get()}};
    // One workgroup for each tile, rather than one lane for each tile.
    const auto& rasterPipeline = hasPlyColor && settings.tileSize <= 16 ? frame->pipelines->tiledRaster : frame->pipelines->raster;
    auto rasterPass = compute::detail::preparePass(device, *rasterPipeline, rasterBindings, tileCount, 1, rasterTextures);
    if (!rasterPass) return rasterPass.error();
    frame->passes.push_back(std::move(rasterPass).value());
    const std::array displayBindings{BufferBinding{0, gaussianParams, 0, sizeof(abi::GpuRenderParams)}, BufferBinding{1, status, 0, sizeof(GpuScanStatus)},
        BufferBinding{2, frame->displayParams.get(), 0, sizeof(displayParams)}, BufferBinding{3, frame->display.get(), 0, displayBytes}};
    const std::array displayTextures{TextureBinding{4, frame->linearImage.get()}};
    auto displayPass = compute::detail::preparePass(device, *frame->pipelines->display, displayBindings,
        static_cast<uint32_t>(pixelCount), workgroupSize, displayTextures);
    if (!displayPass) return displayPass.error();
    frame->passes.push_back(std::move(displayPass).value());
    return std::unique_ptr<GpuGaussianFrame>(new GpuGaussianFrame(std::move(frame)));
}

Result<void> GpuGaussianFrame::record(CommandEncoder& encoder, GpuFrameEncodingTimings* timings) const {
    if (auto status = state_->preprocess->record(encoder, timings ? &timings->preprocess : nullptr); !status) return status.error();
    if (auto status = measureCpu([&] { return state_->sort->record(encoder); }, timings ? &timings->sortMs : nullptr); !status) return status.error();
    const std::array<double*, 3> stages{timings ? &timings->rangeMs : nullptr, timings ? &timings->rasterMs : nullptr, timings ? &timings->displayMs : nullptr};
    for (size_t i = 0; i < state_->passes.size(); ++i) {
        if (auto status = measureCpu([&] { return state_->passes[i].record(encoder); }, stages[i]); !status) return status.error();
    }
    return {};
}

Result<void> GpuGaussianFrame::updateCamera(Device& device, const Camera& camera) const {
    return state_->preprocess->updateCamera(device, camera);
}

Result<void> GpuGaussianFrame::recordPresent(CommandEncoder& encoder, const Texture& target) const {
    const auto extent = state_->linearImage->extent();
    if (target.format() != state_->presentationFormat || target.extent().width != extent.width || target.extent().height != extent.height)
        return Error{ErrorCode::InvalidArgument, "Presentation target extent or format differs from Gaussian frame"};
    return encoder.copyBufferToTexture(*state_->display, target, state_->rowBytes);
}

const GpuPreprocessFrame& GpuGaussianFrame::preprocess() const noexcept { return *state_->preprocess; }
const Buffer& GpuGaussianFrame::sorted() const noexcept { return state_->sort->sorted(); }
const Buffer& GpuGaussianFrame::ranges() const noexcept { return *state_->ranges; }
const Buffer& GpuGaussianFrame::status() const noexcept { return state_->sort->status(); }
const Texture& GpuGaussianFrame::linearImage() const noexcept { return *state_->linearImage; }
uint32_t GpuGaussianFrame::radixPasses() const noexcept { return state_->sort->digitPasses(); }
uint32_t GpuGaussianFrame::displayRowBytes() const noexcept { return state_->rowBytes; }
uint64_t GpuGaussianFrame::allocatedBufferBytes() const noexcept {
    return state_->preprocess->allocatedBufferBytes() + state_->sort->allocatedBufferBytes() + state_->ranges->descriptor().size +
        state_->display->descriptor().size + state_->displayParams->descriptor().size;
}
uint64_t GpuGaussianFrame::allocatedTextureBytes() const noexcept {
    const auto extent = state_->linearImage->extent();
    return uint64_t{extent.width} * extent.height * texelBytes(state_->linearImage->format());
}

} // namespace hrender::gaussian
