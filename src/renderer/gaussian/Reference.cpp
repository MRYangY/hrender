#include <hrender/renderer/gaussian/Reference.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace hrender::gaussian {
namespace {

Error invalid(std::string message) { return {ErrorCode::InvalidArgument, std::move(message)}; }
Error capacity(std::string message) { return {ErrorCode::CapacityExceeded, std::move(message)}; }

bool unitInterval(float value) { return std::isfinite(value) && value >= 0.0f && value <= 1.0f; }
bool empty(PixelBounds bounds) { return bounds.minX >= bounds.maxX || bounds.minY >= bounds.maxY; }

} // namespace

Result<TileGrid> makeTileGrid(const ReferenceSettings& settings) {
    if (!settings.extent.width || !settings.extent.height || !settings.tileSize ||
        !std::isfinite(settings.sigmaCutoff) || settings.sigmaCutoff <= 0.0f ||
        !std::isfinite(settings.minVariance) || settings.minVariance < 0.0f ||
        !unitInterval(settings.alphaThreshold) || !unitInterval(settings.alphaCap) ||
        settings.alphaCap <= 0.0f || settings.alphaThreshold > settings.alphaCap ||
        !unitInterval(settings.transmittanceCutoff) || settings.transmittanceCutoff >= 1.0f ||
        !math::linearColor(settings.background)) return invalid("Invalid Gaussian reference settings");
    const uint64_t pixels = uint64_t{settings.extent.width} * settings.extent.height;
    if (pixels > settings.maxPixels || pixels > std::vector<ReferencePixel>().max_size())
        return capacity("Reference image exceeds pixel budget");
    const TileGrid grid{(settings.extent.width - 1) / settings.tileSize + 1,
        (settings.extent.height - 1) / settings.tileSize + 1, settings.tileSize};
    const uint64_t tiles = uint64_t{grid.columns} * grid.rows;
    if (tiles > std::numeric_limits<uint32_t>::max() || tiles > std::vector<TileRange>().max_size())
        return capacity("Reference tile grid exceeds 32-bit capacity");
    return grid;
}

namespace {

PixelBounds footprint(double x, double y, double xx, double yy, const ReferenceSettings& settings) {
    const double radiusX = settings.sigmaCutoff * std::sqrt(xx);
    const double radiusY = settings.sigmaCutoff * std::sqrt(yy);
    // Continuous image edges, conservative half-open bounds. Raster tests the exact ellipse at pixel centers.
    const auto clipped = [](double value, uint32_t extent) {
        return static_cast<uint32_t>(std::clamp(value, 0.0, double(extent)));
    };
    return {clipped(std::floor(x - radiusX), settings.extent.width),
        clipped(std::floor(y - radiusY), settings.extent.height),
        clipped(std::ceil(x + radiusX), settings.extent.width),
        clipped(std::ceil(y + radiusY), settings.extent.height)};
}

Result<ProjectedGaussian> project(const WorldGaussian& gaussian, uint32_t id,
                                const CameraMatrices& camera, const ReferenceSettings& settings) {
    ProjectedGaussian result;
    result.gaussianId = id;
    if (!validWorldGaussian(gaussian))
        return invalid("Invalid world Gaussian at index " + std::to_string(id));
    if (gaussian.opacity == 0.0f) return result;

    const glm::dmat4 view(camera.view);
    const glm::dvec3 position = glm::dvec3(view * glm::dvec4(gaussian.position, 1.0));
    const double depth = -position.z;
    if (depth < camera.nearPlane || depth > camera.farPlane) return result;

    const double fx = camera.intrinsics.x, fy = camera.intrinsics.y;
    const double centerX = camera.intrinsics.z + fx * position.x / depth;
    const double centerY = camera.intrinsics.w - fy * position.y / depth;
    const glm::dmat3 rotation(view);
    const glm::dmat3 covariance = rotation * glm::dmat3(gaussian.covariance) * glm::transpose(rotation);
    const glm::dvec3 jx(fx / depth, 0.0, fx * position.x / (depth * depth));
    const glm::dvec3 jy(0.0, -fy / depth, -fy * position.y / (depth * depth));
    const double xx = glm::dot(jx, covariance * jx) + settings.minVariance;
    const double xy = glm::dot(jx, covariance * jy);
    const double yy = glm::dot(jy, covariance * jy) + settings.minVariance;
    const double determinant = std::fma(xx, yy, -xy * xy);
    if (!std::isfinite(centerX) || !std::isfinite(centerY) || !std::isfinite(xx) || !std::isfinite(xy) ||
        !std::isfinite(yy) || !std::isfinite(determinant) || xx <= 0.0 || yy <= 0.0 || determinant <= 0.0)
        return Error{ErrorCode::Validation, "Singular or non-finite projected Gaussian at index " + std::to_string(id)};
    if (empty(footprint(centerX, centerY, xx, yy, settings))) return result;

    const math::Vec2 center{float(centerX), float(centerY)};
    const math::Vec3 screenCovariance{float(xx), float(xy), float(yy)};
    const math::Vec3 conic{float(yy / determinant), float(-xy / determinant), float(xx / determinant)};
    if (!math::finite(center) || !math::finite(screenCovariance) || !math::finite(conic) ||
        screenCovariance.x <= 0.0f || screenCovariance.z <= 0.0f ||
        double(screenCovariance.x) * screenCovariance.z <= double(screenCovariance.y) * screenCovariance.y || conic.x <= 0.0f || conic.z <= 0.0f ||
        double(conic.x) * conic.z <= double(conic.y) * conic.y)
        return Error{ErrorCode::Validation, "Projected Gaussian cannot be represented in f32"};
    const PixelBounds bounds = footprint(center.x, center.y, screenCovariance.x, screenCovariance.z, settings);
    if (empty(bounds)) return result;

    result.center = center;
    result.covariance = screenCovariance;
    result.conic = conic;
    result.color = gaussian.color;
    result.opacity = gaussian.opacity;
    result.depth = float(depth);
    result.depthKey = std::bit_cast<uint32_t>(result.depth); // Positive finite f32: bits preserve ascending numeric order.
    result.bounds = bounds;
    result.visible = true;
    return result;
}

PixelBounds tileBounds(PixelBounds pixels, uint32_t tileSize) {
    if (empty(pixels)) return {};
    return {pixels.minX / tileSize, pixels.minY / tileSize,
        (pixels.maxX - 1) / tileSize + 1, (pixels.maxY - 1) / tileSize + 1};
}

std::vector<uint32_t> countTiles(std::span<const ProjectedGaussian> projected, TileGrid grid) {
    std::vector<uint32_t> counts(projected.size());
    for (size_t i = 0; i < projected.size(); ++i) {
        if (!projected[i].visible) continue;
        const auto bounds = tileBounds(projected[i].bounds, grid.tileSize);
        counts[i] = (bounds.maxX - bounds.minX) * (bounds.maxY - bounds.minY);
    }
    return counts;
}

std::vector<TileReference> emitReferences(std::span<const ProjectedGaussian> projected,
                                          std::span<const uint32_t> offsets, TileGrid grid) {
    std::vector<TileReference> references(offsets.back());
    for (size_t i = 0; i < projected.size(); ++i) {
        const auto& gaussian = projected[i];
        if (!gaussian.visible) continue;
        const auto bounds = tileBounds(gaussian.bounds, grid.tileSize);
        uint32_t index = offsets[i];
        for (uint32_t y = bounds.minY; y < bounds.maxY; ++y) {
            for (uint32_t x = bounds.minX; x < bounds.maxX; ++x)
                references[index++] = {y * grid.columns + x, gaussian.depthKey, gaussian.gaussianId};
        }
    }
    return references;
}

std::vector<TileRange> buildRanges(std::span<const TileReference> sorted, TileGrid grid) {
    std::vector<TileRange> ranges(size_t{grid.columns} * grid.rows, TileRange{0, 0});
    for (size_t i = 0; i < sorted.size();) {
        const uint32_t tile = sorted[i].tileId;
        const size_t begin = i;
        while (i < sorted.size() && sorted[i].tileId == tile) ++i;
        ranges[tile] = {static_cast<uint32_t>(begin), static_cast<uint32_t>(i)};
    }
    return ranges;
}

ReferenceImage raster(const ReferenceFrame& frame, const ReferenceSettings& settings) {
    ReferenceImage image{settings.extent, std::vector<ReferencePixel>(size_t{settings.extent.width} * settings.extent.height)};
    const double sigmaSquared = double(settings.sigmaCutoff) * settings.sigmaCutoff;
    for (uint32_t y = 0; y < settings.extent.height; ++y) {
        for (uint32_t x = 0; x < settings.extent.width; ++x) {
            const auto range = frame.ranges[(y / frame.grid.tileSize) * frame.grid.columns + x / frame.grid.tileSize];
            glm::dvec3 color(0.0);
            double transmittance = 1.0;
            for (uint32_t i = range.begin; i < range.end; ++i) {
                const auto& gaussian = frame.projected[frame.sorted[i].gaussianId];
                const auto bounds = gaussian.bounds;
                if (x < bounds.minX || x >= bounds.maxX || y < bounds.minY || y >= bounds.maxY) continue;
                const double dx = double(x) + 0.5 - gaussian.center.x;
                const double dy = double(y) + 0.5 - gaussian.center.y;
                const double q = std::max(0.0, gaussian.conic.x * dx * dx + 2.0 * gaussian.conic.y * dx * dy + gaussian.conic.z * dy * dy);
                if (q > sigmaSquared) continue;
                const double alpha = std::min(double(settings.alphaCap), gaussian.opacity * std::exp(-0.5 * q));
                if (alpha < settings.alphaThreshold) continue;
                color += transmittance * alpha * glm::dvec3(gaussian.color);
                transmittance *= 1.0 - alpha;
                if (settings.transmittanceCutoff > 0.0f && transmittance <= settings.transmittanceCutoff) break;
            }
            color += transmittance * glm::dvec3(settings.background);
            image.pixels[size_t{y} * settings.extent.width + x] = {math::Vec3(color), float(transmittance)};
        }
    }
    return image;
}

} // namespace

Result<std::vector<uint32_t>> exclusiveScan(std::span<const uint32_t> counts, uint32_t budget) {
    std::vector<uint32_t> offsets;
    if (counts.size() >= offsets.max_size()) return capacity("Scan offsets exceed addressable capacity");
    offsets.reserve(counts.size() + 1);
    offsets.push_back(0);
    uint64_t total = 0;
    for (const uint32_t count : counts) {
        total += count;
        if (total > budget) return capacity("Gaussian tile references exceed capacity");
        offsets.push_back(static_cast<uint32_t>(total));
    }
    return offsets;
}

Result<ReferenceFrame> renderReference(const SceneSnapshot& scene, const Camera& camera, const ReferenceSettings& settings) {
    if (scene.shStride != 0)
        return Error{ErrorCode::Unsupported, "PLY spherical harmonics require the GPU renderer"};
    if (scene.gaussians.size() > std::numeric_limits<uint32_t>::max() || scene.gaussians.size() > std::vector<ProjectedGaussian>().max_size())
        return capacity("Gaussian input exceeds reference capacity");
    auto grid = makeTileGrid(settings);
    if (!grid) return grid.error();
    auto matrices = makeCameraMatrices(camera, settings.extent);
    if (!matrices) return matrices.error();
    ReferenceFrame frame{};
    frame.camera = std::move(matrices).value();
    frame.grid = grid.value();
    frame.projected.reserve(scene.gaussians.size());
    for (size_t i = 0; i < scene.gaussians.size(); ++i) {
        auto projected = project(scene.gaussians[i], static_cast<uint32_t>(i), frame.camera, settings);
        if (!projected) return projected.error();
        frame.projected.push_back(std::move(projected).value());
    }
    frame.tileCounts = countTiles(frame.projected, frame.grid);
    auto scanned = exclusiveScan(frame.tileCounts, settings.maxReferences);
    if (!scanned) return scanned.error();
    frame.offsets = std::move(scanned).value();
    if (frame.offsets.back() > frame.emitted.max_size()) return capacity("Reference allocation exceeds addressable capacity");
    frame.emitted = emitReferences(frame.projected, frame.offsets, frame.grid);
    frame.sorted = frame.emitted;
    std::stable_sort(frame.sorted.begin(), frame.sorted.end(), [](const auto& a, const auto& b) {
        return a.depthKey < b.depthKey;
    });
    std::stable_sort(frame.sorted.begin(), frame.sorted.end(), [](const auto& a, const auto& b) {
        return a.tileId < b.tileId;
    });
    frame.ranges = buildRanges(frame.sorted, frame.grid);
    frame.image = raster(frame, settings);
    return frame;
}

} // namespace hrender::gaussian
