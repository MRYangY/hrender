#pragma once

#include <hrender/renderer/gaussian/GpuRenderer.hpp>

#include <optional>
#include <string_view>
#include <variant>

namespace hrender {

struct FrameStatistics {
    uint64_t frameId = 0;
    uint64_t resourceGeneration = 0;
    uint64_t sceneRevision = 0;
    uint64_t cameraRevision = 0;
    rhi::Backend backend = rhi::Backend::WebGPU;
    std::string profile = "Gaussian GPU Compute";
    Extent2D extent{};
    uint32_t inputGaussians = 0;
    uint32_t tileCount = 0;
    uint32_t referenceCapacity = 0;
    uint32_t radixPasses = 0;
    uint64_t sceneAssetBytes = 0;
    uint64_t allocatedBufferBytes = 0; // Logical allocation footprint of this prepared frame.
    uint64_t allocatedTextureBytes = 0;
    uint64_t referenceBufferBytes = 0;
    std::optional<uint32_t> visibleGaussians;
    std::optional<uint32_t> referenceCount;
    std::optional<uint32_t> gpuStatusFlags;
    std::optional<uint64_t> logicalReferenceBytes;
    gaussian::GpuFrameEncodingTimings stages{};
    double prepareWallMs = 0;
    double encodingMs = 0;
    double presentationEncodingMs = 0;
    double diagnosticsEncodingMs = 0;
    double submitCpuMs = 0;
    std::optional<double> submitToCompletionMs;
    std::optional<double> gpuTimeMs; // GPU timestamp queries are not enabled in this profile.
    bool complete = false;
    std::optional<Error> error;
};

enum class DebugPass { Statistics, Projection, TileCount, Scan, Emit, Sort, TileRange, Raster };
enum class DebugField {
    CenterX, CenterY, Depth, Opacity, ConicA, ConicB, ConicC, Red, Green, Blue,
    MinX, MinY, MaxX, MaxY, Visible, DepthKey, GaussianId, Count, Offset,
    TileId, Begin, End, Transmittance,
};

std::string_view debugPassName(DebugPass pass) noexcept;
std::string_view debugFieldName(DebugField field) noexcept;

struct DebugCaptureRequest {
    DebugPass pass = DebugPass::Sort;
    std::vector<DebugField> fields; // Empty selects every supported field for the pass.
    uint32_t maxRecords = 4096;
};

struct DebugFieldData {
    DebugField field;
    std::variant<std::vector<uint32_t>, std::vector<float>> values;
};

struct DebugCaptureResult {
    uint64_t requestId = 0;
    uint64_t frameId = 0; // 0 if cancelled before assignment to a frame.
    DebugPass pass = DebugPass::Statistics;
    uint32_t totalRecords = 0;
    uint32_t recordCount = 0;
    bool truncated = false;
    std::optional<Error> error;
    std::optional<FrameStatistics> statistics;
    std::vector<DebugFieldData> fields;
};

} // namespace hrender
