#pragma once

#include <hrender/compute/ExclusiveScan.hpp>
#include <hrender/renderer/gaussian/Reference.hpp>

namespace hrender::gaussian {

inline constexpr uint32_t preprocessProjectionInvalid = 2u;
inline constexpr uint32_t preprocessCountInvalid = 4u;
inline constexpr uint32_t preprocessEmitInvalid = 8u;

struct PreprocessEncodingTimings {
    double resetMs = 0;
    double projectionMs = 0;
    double countMs = 0;
    double scanMs = 0;
    double emitMs = 0;
};

// Immutable packed scene input, shareable by multiple prepared frame generations.
class GpuSceneInput {
public:
    uint32_t gaussianCount() const noexcept { return count_; }
    const rhi::Buffer& buffer() const noexcept { return *buffer_; }
    const rhi::Buffer& shBuffer() const noexcept { return *sh_; }
    uint64_t allocatedBytes() const noexcept { return buffer_->descriptor().size + sh_->descriptor().size; }
    bool hasSphericalHarmonics() const noexcept { return sh_->descriptor().size > sizeof(float); }
    uint64_t sceneBytes() const noexcept {
        return buffer_->descriptor().size + (hasSphericalHarmonics() ? sh_->descriptor().size : 0);
    }

private:
    GpuSceneInput(uint32_t count, std::unique_ptr<rhi::Buffer> buffer, std::unique_ptr<rhi::Buffer> sh)
        : count_(count), buffer_(std::move(buffer)), sh_(std::move(sh)) {}
    uint32_t count_;
    std::unique_ptr<rhi::Buffer> buffer_;
    std::unique_ptr<rhi::Buffer> sh_;
    friend class GpuPreprocess;
};

// Status layout is compute::GpuScanStatus. Any nonzero flags invalidate the output.
// Only references [0, status.total) are meaningful when flags == 0.
class GpuPreprocessFrame {
public:
    ~GpuPreprocessFrame();
    Result<void> record(rhi::CommandEncoder& encoder, PreprocessEncodingTimings* timings = nullptr) const;
    Result<void> updateCamera(rhi::Device& device, const Camera& camera) const;
    uint32_t gaussianCount() const noexcept;
    uint32_t referenceCapacity() const noexcept;
    TileGrid grid() const noexcept;
    uint32_t scanLevels() const noexcept;
    const rhi::Buffer& projected() const noexcept;
    const rhi::Buffer& counts() const noexcept;
    const rhi::Buffer& offsets() const noexcept;
    const rhi::Buffer& references() const noexcept;
    const rhi::Buffer& status() const noexcept;
    const rhi::Buffer& parameters() const noexcept;
    uint64_t allocatedBufferBytes() const noexcept;

private:
    struct State;
    explicit GpuPreprocessFrame(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
    friend class GpuPreprocess;
};

class GpuPreprocess {
public:
    ~GpuPreprocess();
    static Result<std::unique_ptr<GpuPreprocess>> create(rhi::Device& device);
    Result<std::shared_ptr<const GpuSceneInput>> uploadScene(const SceneSnapshot& scene) const;

    // Validate and upload the input snapshot, prepare resources and an explicit capacity budget.
    // The prepared frame can be recorded repeatedly for the same inputs. Recording never reads back GPU data.
    Result<std::unique_ptr<GpuPreprocessFrame>> prepare(const SceneSnapshot& scene, const Camera& camera,
        const ReferenceSettings& settings = {}) const;
    Result<std::unique_ptr<GpuPreprocessFrame>> prepare(std::shared_ptr<const GpuSceneInput> input, const Camera& camera,
        const ReferenceSettings& settings = {}) const;

private:
    struct State;
    explicit GpuPreprocess(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace hrender::gaussian
