#pragma once

#include <hrender/Camera.hpp>
#include <hrender/Scene.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace hrender::gaussian {

struct ReferenceSettings {
    Extent2D extent{320, 240};
    uint32_t tileSize = 16;
    float sigmaCutoff = 3.0f;
    float minVariance = 0.3f; // Added to each screen covariance diagonal, px^2.
    float alphaThreshold = 1.0f / 255.0f;
    float alphaCap = 0.99f;
    float transmittanceCutoff = 0.0001f; // 0 disables early termination.
    math::Vec3 background{0.0f};
    uint32_t maxReferences = 4'194'304;
    uint64_t maxPixels = 16'777'216;
};

struct TileGrid { uint32_t columns; uint32_t rows; uint32_t tileSize; };
struct PixelBounds { uint32_t minX; uint32_t minY; uint32_t maxX; uint32_t maxY; }; // Half-open.

struct ProjectedGaussian {
    math::Vec2 center{0.0f};
    math::Vec3 covariance{0.0f}; // xx, xy, yy
    math::Vec3 conic{0.0f}; // a, b, c; q = a dx^2 + 2 b dx dy + c dy^2
    math::Vec3 color{0.0f};
    float opacity = 0.0f;
    float depth = 0.0f;
    PixelBounds bounds{};
    uint32_t gaussianId = 0;
    uint32_t depthKey = 0;
    bool visible = false;
};

struct TileReference { uint32_t tileId; uint32_t depthKey; uint32_t gaussianId; };
struct TileRange { uint32_t begin; uint32_t end; };
struct ReferencePixel { math::Vec3 linearColor; float transmittance; };
struct ReferenceImage { Extent2D extent; std::vector<ReferencePixel> pixels; };

struct ReferenceFrame {
    CameraMatrices camera;
    TileGrid grid{};
    std::vector<ProjectedGaussian> projected;
    std::vector<uint32_t> tileCounts;
    // N+1 offsets; the terminal element is the total number of references.
    std::vector<uint32_t> offsets;
    std::vector<TileReference> emitted;
    std::vector<TileReference> sorted;
    std::vector<TileRange> ranges;
    ReferenceImage image;
};

// Exclusive scan with a checked explicit reference-capacity budget.
Result<std::vector<uint32_t>> exclusiveScan(std::span<const uint32_t> counts, uint32_t capacity);

// Shared validation and tile-grid construction for CPU and GPU preprocessing.
Result<TileGrid> makeTileGrid(const ReferenceSettings& settings);

Result<ReferenceFrame> renderReference(const SceneSnapshot& scene, const Camera& camera,
                                      const ReferenceSettings& settings = {});

} // namespace hrender::gaussian
