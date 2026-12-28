#include <hrender/renderer/gaussian/ShaderAbi.hpp>

namespace hrender::gaussian::abi {
namespace {

Float4 rgb(math::Vec3 value, float fourth = 0.0f) { return {value.x, value.y, value.z, fourth}; }

std::array<float, 16> columns(const math::Mat4& matrix) {
    std::array<float, 16> result{};
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) result[4 * column + row] = matrix[column][row];
    }
    return result;
}

} // namespace

GpuGaussian packGaussian(const WorldGaussian& gaussian) noexcept {
    const auto& covariance = gaussian.covariance;
    return {rgb(gaussian.position, gaussian.opacity), {covariance[0][0], covariance[0][1], covariance[0][2], 0.0f},
        {covariance[1][1], covariance[1][2], covariance[2][2], 0.0f}, rgb(gaussian.color)};
}

GpuCamera packCamera(const CameraMatrices& camera) noexcept {
    const auto intrinsics = camera.intrinsics;
    return {columns(camera.view), columns(camera.projection), {intrinsics.x, intrinsics.y, intrinsics.z, intrinsics.w},
        {camera.nearPlane, camera.farPlane, 0.0f, 0.0f}, {camera.extent.width, camera.extent.height, 0, 0}};
}

GpuRenderParams packRenderParams(const ReferenceSettings& settings, TileGrid grid, uint32_t gaussianCount) noexcept {
    return {{settings.extent.width, settings.extent.height, grid.tileSize, grid.columns},
        {grid.rows, gaussianCount, settings.maxReferences, version},
        {settings.sigmaCutoff, settings.minVariance, settings.alphaThreshold, settings.alphaCap},
        rgb(settings.background, settings.transmittanceCutoff)};
}

GpuProjectedGaussian packProjected(const ProjectedGaussian& gaussian) noexcept {
    const auto bounds = gaussian.bounds;
    return {{gaussian.center.x, gaussian.center.y, gaussian.depth, gaussian.opacity}, rgb(gaussian.conic), rgb(gaussian.color),
        {bounds.minX, bounds.minY, bounds.maxX, bounds.maxY}, {gaussian.visible ? 1u : 0u, gaussian.depthKey, gaussian.gaussianId, 0}};
}

GpuTileReference packReference(TileReference reference) noexcept {
    return {{reference.tileId, reference.depthKey, reference.gaussianId, 0}};
}

GpuTileRange packRange(TileRange range) noexcept { return {{range.begin, range.end}}; }

} // namespace hrender::gaussian::abi
