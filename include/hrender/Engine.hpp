#pragma once

#include <hrender/diagnostics/Diagnostics.hpp>
#include <hrender/rhi/Surface.hpp>

#include <functional>

namespace hrender {

struct EngineOptions {
    gaussian::ReferenceSettings settings{};
    uint32_t maxFramesInFlight = 2;
    uint32_t maxPendingCaptures = 2; // Includes queued, GPU pending and completed untaken results.
    uint32_t maxCaptureRecords = 4096;
    uint64_t maxCaptureBytes = 1'048'576; // Per-request staging allocation, including GPU counters.
    uint32_t maxFrameHistory = 64;
    std::function<void(const Error&)> onError;
};

// Single-host-thread engine. Preparation, resize and disposal can yield on browser backends.
class Engine {
public:
    static Result<std::unique_ptr<Engine>> create(std::unique_ptr<rhi::Device> device,
        std::unique_ptr<rhi::Surface> surface, EngineOptions options = {});
    ~Engine();

    Result<void> setScene(SceneSnapshot scene);
    Result<void> setScene(const Scene& scene);
    Result<void> setCamera(Camera camera);
    // A zero dimension suspends rendering until a positive extent is restored.
    Result<void> resize(Extent2D extent);
    Result<void> prepare();
    // Returns the submitted frame ID. No completion wait or map on a normal frame.
    Result<uint64_t> renderFrame();
    // Nonblocking completion and readback polling; call from the host event/frame loop.
    Result<void> poll();
    Result<void> dispose();

    // Requests are assigned FIFO, at most one per submitted frame.
    Result<uint64_t> requestDebugCapture(DebugCaptureRequest request);
    Result<uint64_t> requestFrameStatistics();
    Result<void> cancelDebugCapture(uint64_t requestId);
    Result<std::optional<DebugCaptureResult>> takeDebugCapture(uint64_t requestId);

    std::optional<FrameStatistics> frameStatistics(uint64_t frameId) const;
    std::optional<FrameStatistics> latestFrameStatistics() const;
    const rhi::Capabilities& capabilities() const noexcept;
    Extent2D extent() const noexcept;
    size_t framesInFlight() const noexcept;
    size_t pendingCaptures() const noexcept;
    bool isDisposed() const noexcept;

private:
    struct State;
    explicit Engine(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace hrender
