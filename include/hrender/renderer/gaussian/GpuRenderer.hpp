#pragma once

#include <hrender/compute/RadixSort.hpp>
#include <hrender/renderer/gaussian/GpuPreprocess.hpp>

namespace hrender::gaussian {

inline constexpr uint32_t tileRangeInvalid = 32u;
inline constexpr uint32_t tileRasterInvalid = 64u;

struct GpuFrameEncodingTimings {
    PreprocessEncodingTimings preprocess;
    double sortMs = 0;
    double rangeMs = 0;
    double rasterMs = 0;
    double displayMs = 0;
};

class GpuGaussianFrame {
public:
    ~GpuGaussianFrame();
    // Record all stages, including GPU-only conversion to presentation RGB8.
    Result<void> record(rhi::CommandEncoder& encoder, GpuFrameEncodingTimings* timings = nullptr) const;
    Result<void> updateCamera(rhi::Device& device, const Camera& camera) const;
    Result<void> recordPresent(rhi::CommandEncoder& encoder, const rhi::Texture& target) const;
    const GpuPreprocessFrame& preprocess() const noexcept;
    const rhi::Buffer& sorted() const noexcept;
    const rhi::Buffer& ranges() const noexcept;
    const rhi::Buffer& status() const noexcept;
    const rhi::Texture& linearImage() const noexcept;
    uint32_t radixPasses() const noexcept;
    uint32_t displayRowBytes() const noexcept;
    uint64_t allocatedBufferBytes() const noexcept;
    uint64_t allocatedTextureBytes() const noexcept;

private:
    struct State;
    explicit GpuGaussianFrame(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
    friend class GpuGaussianRenderer;
};

class GpuGaussianRenderer {
public:
    ~GpuGaussianRenderer();
    static Result<std::unique_ptr<GpuGaussianRenderer>> create(rhi::Device& device);
    Result<std::shared_ptr<const GpuSceneInput>> uploadScene(const SceneSnapshot& scene) const;
    Result<std::unique_ptr<GpuGaussianFrame>> prepare(const SceneSnapshot& scene, const Camera& camera,
        const ReferenceSettings& settings = {}, rhi::TextureFormat presentationFormat = rhi::TextureFormat::RGBA8Unorm) const;
    Result<std::unique_ptr<GpuGaussianFrame>> prepare(std::shared_ptr<const GpuSceneInput> input, const Camera& camera,
        const ReferenceSettings& settings = {}, rhi::TextureFormat presentationFormat = rhi::TextureFormat::RGBA8Unorm) const;

private:
    struct State;
    explicit GpuGaussianRenderer(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace hrender::gaussian
