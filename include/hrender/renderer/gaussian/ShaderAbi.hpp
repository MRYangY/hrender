#pragma once

#include <hrender/renderer/gaussian/Reference.hpp>

#include <array>
#include <cstddef>
#include <limits>
#include <type_traits>

namespace hrender::gaussian::abi {

inline constexpr uint32_t version = 2;
using Float4 = std::array<float, 4>;
using UInt4 = std::array<uint32_t, 4>;

struct alignas(16) GpuGaussian {
    Float4 positionOpacity;   // world xyz, opacity
    Float4 covariance0;       // xx, xy, xz, 0
    Float4 covariance1;       // yy, yz, zz, 0
    Float4 color;             // linear rgb, 0
};

struct alignas(16) GpuCamera {
    std::array<float, 16> view;       // Column-major mat4x4<f32>.
    std::array<float, 16> projection;
    Float4 intrinsics;               // fx, fy, cx, cy
    Float4 clipping;                 // near, far, 0, 0
    UInt4 viewport;                  // width, height, 0, 0
};

struct alignas(16) GpuRenderParams {
    UInt4 grid;                // width, height, tileSize, tileColumns
    UInt4 limits;              // tileRows, gaussianCount, maxReferences, ABI version
    Float4 thresholds;         // sigmaCutoff, minVariance, alphaThreshold, alphaCap
    Float4 background;         // linear rgb, transmittanceCutoff
};

struct alignas(16) GpuProjectedGaussian {
    Float4 centerDepthOpacity; // x, y, positive depth, opacity
    Float4 conic;              // a, b, c, 0
    Float4 color;              // linear rgb, 0
    UInt4 bounds;              // minX, minY, maxX, maxY (half-open)
    UInt4 metadata;            // valid (0/1), depthKey, gaussianId, 0
};

struct alignas(16) GpuTileReference { UInt4 keys; }; // tileId, depthKey, gaussianId, 0
struct alignas(8) GpuTileRange { std::array<uint32_t, 2> range; }; // begin, end

static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
static_assert(sizeof(uint32_t) == 4);
static_assert(std::is_standard_layout_v<GpuGaussian> && std::is_trivially_copyable_v<GpuGaussian>);
static_assert(sizeof(GpuGaussian) == 64 && alignof(GpuGaussian) == 16);
static_assert(offsetof(GpuGaussian, positionOpacity) == 0 && offsetof(GpuGaussian, covariance0) == 16 &&
    offsetof(GpuGaussian, covariance1) == 32 && offsetof(GpuGaussian, color) == 48);
static_assert(std::is_standard_layout_v<GpuCamera> && std::is_trivially_copyable_v<GpuCamera>);
static_assert(sizeof(GpuCamera) == 176 && alignof(GpuCamera) == 16);
static_assert(offsetof(GpuCamera, view) == 0 && offsetof(GpuCamera, projection) == 64 &&
    offsetof(GpuCamera, intrinsics) == 128 && offsetof(GpuCamera, clipping) == 144 && offsetof(GpuCamera, viewport) == 160);
static_assert(std::is_standard_layout_v<GpuRenderParams> && std::is_trivially_copyable_v<GpuRenderParams>);
static_assert(sizeof(GpuRenderParams) == 64 && alignof(GpuRenderParams) == 16);
static_assert(offsetof(GpuRenderParams, grid) == 0 && offsetof(GpuRenderParams, limits) == 16 &&
    offsetof(GpuRenderParams, thresholds) == 32 && offsetof(GpuRenderParams, background) == 48);
static_assert(std::is_standard_layout_v<GpuProjectedGaussian> && std::is_trivially_copyable_v<GpuProjectedGaussian>);
static_assert(sizeof(GpuProjectedGaussian) == 80 && alignof(GpuProjectedGaussian) == 16);
static_assert(offsetof(GpuProjectedGaussian, centerDepthOpacity) == 0 && offsetof(GpuProjectedGaussian, conic) == 16 &&
    offsetof(GpuProjectedGaussian, color) == 32 && offsetof(GpuProjectedGaussian, bounds) == 48 && offsetof(GpuProjectedGaussian, metadata) == 64);
static_assert(std::is_standard_layout_v<GpuTileReference> && std::is_trivially_copyable_v<GpuTileReference>);
static_assert(sizeof(GpuTileReference) == 16 && alignof(GpuTileReference) == 16 && offsetof(GpuTileReference, keys) == 0);
static_assert(std::is_standard_layout_v<GpuTileRange> && std::is_trivially_copyable_v<GpuTileRange>);
static_assert(sizeof(GpuTileRange) == 8 && alignof(GpuTileRange) == 8 && offsetof(GpuTileRange, range) == 0);

GpuGaussian packGaussian(const WorldGaussian& gaussian) noexcept;
GpuCamera packCamera(const CameraMatrices& camera) noexcept;
GpuRenderParams packRenderParams(const ReferenceSettings& settings, TileGrid grid, uint32_t gaussianCount) noexcept;
GpuProjectedGaussian packProjected(const ProjectedGaussian& gaussian) noexcept;
GpuTileReference packReference(TileReference reference) noexcept;
GpuTileRange packRange(TileRange range) noexcept;

} // namespace hrender::gaussian::abi
