#include <hrender/assets/GaussianFixture.hpp>
#include <hrender/renderer/gaussian/ShaderAbi.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string_view>

using namespace hrender;
using namespace hrender::math;
using namespace hrender::gaussian;

namespace {

void require(bool condition, std::string_view message) {
    if (!condition) throw std::runtime_error(std::string(message));
}

template<class T>
T must(Result<T> result) {
    if (!result) throw std::runtime_error(result.error().message);
    return std::move(result).value();
}

void must(Result<void> result) {
    if (!result) throw std::runtime_error(result.error().message);
}

template<class T>
void rejected(const Result<T>& result, ErrorCode code) {
    require(!result && result.error().code == code, "Wrong error or unexpected success");
}

void near(double actual, double expected, double tolerance = 1e-5) {
    if (!std::isfinite(actual) || std::abs(actual - expected) > tolerance)
        throw std::runtime_error("Expected " + std::to_string(expected) + ", got " + std::to_string(actual));
}

void near(Vec3 actual, Vec3 expected, double tolerance = 1e-5) {
    near(actual.x, expected.x, tolerance);
    near(actual.y, expected.y, tolerance);
    near(actual.z, expected.z, tolerance);
}

Camera camera90() {
    Camera camera;
    camera.verticalFovRadians = glm::radians(90.0f);
    camera.farPlane = 10.0f;
    return camera;
}

WorldGaussian gaussianAt(Vec3 position, Vec3 variances = Vec3(0.04f), Vec3 color = Vec3(1), float opacity = 0.5f) {
    Mat3 covariance(0.0f);
    covariance[0][0] = variances.x;
    covariance[1][1] = variances.y;
    covariance[2][2] = variances.z;
    return {position, covariance, color, opacity};
}

void cameraContract() {
    auto camera = camera90();
    auto matrices = must(makeCameraMatrices(camera, {200, 100}));
    near(matrices.intrinsics.x, 50.0, 2e-5);
    near(matrices.intrinsics.y, 50.0, 2e-5);
    near(matrices.intrinsics.z, 100.0);
    near(matrices.intrinsics.w, 50.0);
    auto nearClip = matrices.projection * Vec4(0, 0, -camera.nearPlane, 1);
    auto farClip = matrices.projection * Vec4(0, 0, -camera.farPlane, 1);
    near(nearClip.z / nearClip.w, 0.0);
    near(farClip.z / farClip.w, 1.0);
    require(nearClip.w > 0 && farClip.w > 0, "Positive clip w in front of camera");
    camera.position = {1, 2, 3};
    camera.orientation = glm::angleAxis(glm::radians(90.0f), Vec3(0, 1, 0)) * 2.0f;
    matrices = must(makeCameraMatrices(camera, {200, 100}));
    near(Vec3(matrices.view * Vec4(-2, 2, 3, 1)), Vec3(0, 0, -3), 2e-5);
    near(Vec3(matrices.view * Vec4(camera.position, 1)), Vec3(0), 2e-5);
    rejected(makeCameraMatrices(camera, {0, 100}), ErrorCode::InvalidArgument);
    camera.orientation = Quat(0, 0, 0, 0);
    rejected(makeCameraMatrices(camera, {200, 100}), ErrorCode::InvalidArgument);
    camera = camera90();
    camera.nearPlane = camera.farPlane;
    rejected(makeCameraMatrices(camera, {200, 100}), ErrorCode::InvalidArgument);
}

void sceneContract() {
    Scene scene;
    Gaussian local{{1, 2, 3}, {2, 1, 0.5f}, glm::angleAxis(glm::radians(90.0f), Vec3(0, 0, 1)), {0.1f, 0.2f, 0.3f}, 0.4f};
    const auto asset = must(scene.addGaussianAsset({local}));
    must(scene.addGaussianInstance({asset, {{10, 20, 30}, glm::angleAxis(glm::radians(90.0f), Vec3(0, 0, 1)), {2, 3, 4}}}));
    must(scene.addGaussianInstance({asset, {}}));
    auto snapshot = must(scene.snapshot());
    require(snapshot.gaussians.size() == 2, "Stable asset instance expansion");
    const auto& world = snapshot.gaussians[0];
    near(world.position, {4, 22, 42}, 2e-5);
    near(world.covariance[0][0], 36, 2e-5);
    near(world.covariance[1][1], 4, 2e-5);
    near(world.covariance[2][2], 4, 2e-5);
    near(world.covariance[0][1], 0, 2e-5);
    near(world.color, local.color);
    near(world.opacity, local.opacity);
    near(snapshot.gaussians[1].position, local.position);
    near(snapshot.gaussians[1].covariance[0][0], 1, 1e-5);
    near(snapshot.gaussians[1].covariance[1][1], 4, 1e-5);
    local.rotation = glm::angleAxis(glm::radians(45.0f), Vec3(0, 0, 1));
    auto rotated = must(scene.addGaussianAsset({local}));
    must(scene.addGaussianInstance({rotated, {}}));
    const auto next = must(scene.snapshot());
    near(next.gaussians.back().covariance[0][0], 2.5);
    near(next.gaussians.back().covariance[0][1], 1.5);
    local.scale.x = 0;
    rejected(scene.addGaussianAsset({local}), ErrorCode::InvalidArgument);
    rejected(scene.addGaussianInstance({{999}, {}}), ErrorCode::InvalidArgument);
    require(must(scene.snapshot()).gaussians.size() == 3, "Rejected inserts must not mutate scene");
    require(must(Scene{}.snapshot()).gaussians.empty(), "Empty scene");
}

void projectionContract() {
    ReferenceSettings settings;
    settings.extent = {200, 100};
    settings.minVariance = 0;
    SceneSnapshot scene{{gaussianAt({1, 1, -2}, {0.04f, 0.09f, 0.16f}),
        gaussianAt({0, 0, 1}), gaussianAt({0, 0, -0.05f}), gaussianAt({0, 0, -11}),
        gaussianAt({50, 0, -2}), gaussianAt({0, 0, -2}, Vec3(0.04f), Vec3(1), 0),
        gaussianAt({-4.2f, 0, -2}), gaussianAt({0, 0, -0.1f}), gaussianAt({0, 0, -10})}};
    auto frame = must(renderReference(scene, camera90(), settings));
    const auto& projected = frame.projected[0];
    require(projected.visible, "Analytic Gaussian visible");
    near(projected.center.x, 125, 2e-5);
    near(projected.center.y, 25, 2e-5);
    near(projected.depth, 2);
    near(projected.covariance, {50, -25, 81.25f}, 2e-4);
    const double determinant = 50 * 81.25 - 25 * 25;
    near(projected.conic, {float(81.25 / determinant), float(25 / determinant), float(50 / determinant)}, 1e-6);
    require(projected.depthKey == std::bit_cast<uint32_t>(2.0f), "Depth key encodes positive f32 bits");
    for (size_t i = 1; i <= 5; ++i) require(!frame.projected[i].visible && frame.tileCounts[i] == 0, "Cull invalid depth/offscreen/transparent entries");
    require(frame.projected[6].visible && frame.projected[6].bounds.minX == 0, "Partially visible offscreen center is clipped");
    require(frame.projected[7].visible && frame.projected[8].visible, "Inclusive near and far plane center policy");
    require(frame.projected[7].depthKey < projected.depthKey && projected.depthKey < frame.projected[8].depthKey, "Depth key is monotonic");
    settings.minVariance = 0.3f;
    const auto filtered = must(renderReference(scene, camera90(), settings));
    near(filtered.projected[0].covariance.x, 50.3, 2e-4);
    near(filtered.projected[0].covariance.z, 81.55, 2e-4);
}

void scanAndCapacity() {
    const std::array<uint32_t, 4> counts{0, 2, 0, 5};
    require(must(exclusiveScan(counts, 7)) == std::vector<uint32_t>({0, 0, 2, 2, 7}), "Exclusive scan and terminal total");
    require(must(exclusiveScan({}, 0)) == std::vector<uint32_t>({0}), "Empty scan");
    rejected(exclusiveScan(counts, 6), ErrorCode::CapacityExceeded);
    const std::array<uint32_t, 2> overflow{std::numeric_limits<uint32_t>::max(), 1};
    rejected(exclusiveScan(overflow, std::numeric_limits<uint32_t>::max()), ErrorCode::CapacityExceeded);
    ReferenceSettings settings;
    settings.extent = {19, 17};
    settings.maxReferences = 0;
    SceneSnapshot scene{{gaussianAt({0, 0, -2})}};
    rejected(renderReference(scene, camera90(), settings), ErrorCode::CapacityExceeded);
    auto emptyFrame = must(renderReference({}, camera90(), settings));
    require(emptyFrame.sorted.empty() && emptyFrame.offsets == std::vector<uint32_t>{0}, "Empty frame capacity zero");
    for (const auto& pixel : emptyFrame.image.pixels) {
        near(pixel.linearColor, settings.background);
        near(pixel.transmittance, 1.0);
    }
    settings.maxPixels = 1;
    rejected(renderReference(scene, camera90(), settings), ErrorCode::CapacityExceeded);
    settings.maxPixels = 1000;
    settings.tileSize = 0;
    rejected(renderReference(scene, camera90(), settings), ErrorCode::InvalidArgument);
    settings.tileSize = 8;
    scene.gaussians[0].covariance[0][0] = -1;
    rejected(renderReference(scene, camera90(), settings), ErrorCode::InvalidArgument);
}

void tileAndSort() {
    ReferenceSettings settings;
    settings.extent = {19, 17};
    settings.tileSize = 8;
    SceneSnapshot scene{{gaussianAt({0, 0, -3}, Vec3(0.20f)), gaussianAt({0, 0, -2}, Vec3(0.20f)),
        gaussianAt({0, 0, -3}, Vec3(0.20f)), gaussianAt({0, 0, -4}, Vec3(0.20f)), gaussianAt({10, 0, -2})}};
    const auto frame = must(renderReference(scene, camera90(), settings));
    require(frame.grid.columns == 3 && frame.grid.rows == 3, "Ceiling tile grid");
    require(frame.offsets.size() == scene.gaussians.size() + 1 && frame.offsets.back() == frame.emitted.size(), "Scan/emit dimensions");
    for (size_t i = 0; i < frame.projected.size(); ++i) {
        const auto bounds = frame.projected[i].bounds;
        std::vector<uint32_t> expected;
        for (uint32_t y = 0; y < frame.grid.rows; ++y) {
            for (uint32_t x = 0; x < frame.grid.columns; ++x) {
                if (frame.projected[i].visible && bounds.maxX > x * settings.tileSize && bounds.minX < (x + 1) * settings.tileSize &&
                    bounds.maxY > y * settings.tileSize && bounds.minY < (y + 1) * settings.tileSize)
                    expected.push_back(y * frame.grid.columns + x);
            }
        }
        require(expected.size() == frame.tileCounts[i] && frame.offsets[i + 1] - frame.offsets[i] == expected.size(), "Independent tile coverage count");
        for (size_t j = 0; j < expected.size(); ++j) {
            const auto ref = frame.emitted[frame.offsets[i] + j];
            require(ref.tileId == expected[j] && ref.gaussianId == i && ref.depthKey == frame.projected[i].depthKey, "Deterministic row-major emit");
        }
    }
    const auto centerRange = frame.ranges[4];
    require(centerRange.end - centerRange.begin == 4, "Center tile includes all four splats");
    const std::array<uint32_t, 4> expectedIds{1, 0, 2, 3};
    for (size_t i = 0; i < expectedIds.size(); ++i)
        require(frame.sorted[centerRange.begin + i].gaussianId == expectedIds[i], "Stable equal-depth tie order");
    for (size_t tile = 0; tile < frame.ranges.size(); ++tile) {
        const auto range = frame.ranges[tile];
        size_t count = 0;
        for (const auto& ref : frame.sorted) if (ref.tileId == tile) ++count;
        require(range.end - range.begin == count, "Tile range count");
        for (uint32_t i = range.begin; i < range.end; ++i) {
            require(frame.sorted[i].tileId == tile, "Range tile ID");
            if (i > range.begin) require(frame.sorted[i - 1].depthKey <= frame.sorted[i].depthKey, "Ascending depth keys");
        }
    }
}

void compositing() {
    ReferenceSettings settings;
    settings.extent = {1, 1};
    settings.tileSize = 1;
    settings.background = {0.2f, 0.3f, 0.4f};
    settings.transmittanceCutoff = 0;
    SceneSnapshot scene{{gaussianAt({0, 0, -3}, Vec3(0.1f), {0, 1, 0}, 0.25f),
        gaussianAt({0, 0, -2}, Vec3(0.1f), {1, 0, 0}, 0.5f)}};
    auto result = must(renderReference(scene, camera90(), settings));
    near(result.image.pixels[0].transmittance, 0.375);
    near(result.image.pixels[0].linearColor, Vec3(0.5f, 0.125f, 0) + 0.375f * settings.background);
    scene.gaussians[0].position.z = -2;
    result = must(renderReference(scene, camera90(), settings));
    near(result.image.pixels[0].linearColor, Vec3(0.375f, 0.25f, 0) + 0.375f * settings.background);
    settings.alphaThreshold = 0.3f;
    result = must(renderReference(scene, camera90(), settings));
    near(result.image.pixels[0].transmittance, 0.5);
    near(result.image.pixels[0].linearColor, Vec3(0.5f, 0, 0) + 0.5f * settings.background);
    settings.alphaThreshold = 0;
    settings.alphaCap = 0.4f;
    result = must(renderReference(scene, camera90(), settings));
    near(result.image.pixels[0].transmittance, 0.45);
    settings.alphaCap = 0.99f;
    scene.gaussians[0].opacity = 0.8f;
    settings.transmittanceCutoff = 0.25f;
    result = must(renderReference(scene, camera90(), settings));
    near(result.image.pixels[0].transmittance, 0.2);
    near(result.image.pixels[0].linearColor, Vec3(0, 0.8f, 0) + 0.2f * settings.background);
    settings.transmittanceCutoff = 0;
    result = must(renderReference(scene, camera90(), settings));
    near(result.image.pixels[0].transmittance, 0.1);
}

ReferencePixel brutePixel(std::span<const ProjectedGaussian> projected, std::span<const uint32_t> depthOrder,
                          uint32_t x, uint32_t y, const ReferenceSettings& settings) {
    glm::dvec3 color(0.0);
    double transmittance = 1;
    for (auto id : depthOrder) {
        const auto& splat = projected[id];
        if (!splat.visible) continue;
        const double dx = double(x) + 0.5 - splat.center.x;
        const double dy = double(y) + 0.5 - splat.center.y;
        // Independent inverse of the projected covariance, without tile/bounds or stored conic.
        const double xx = splat.covariance.x, xy = splat.covariance.y, yy = splat.covariance.z;
        const double q = std::max(0.0, (yy * dx * dx - 2 * xy * dx * dy + xx * dy * dy) / (xx * yy - xy * xy));
        if (q > double(settings.sigmaCutoff) * settings.sigmaCutoff) continue;
        const double alpha = std::min(double(settings.alphaCap), double(splat.opacity) * std::exp(-q / 2));
        if (alpha < settings.alphaThreshold) continue;
        color += transmittance * alpha * glm::dvec3(splat.color);
        transmittance *= 1 - alpha;
        if (settings.transmittanceCutoff > 0 && transmittance <= settings.transmittanceCutoff) break;
    }
    return {Vec3(color + transmittance * glm::dvec3(settings.background)), float(transmittance)};
}

void fixtureAndBruteForce() {
    auto fixture = must(assets::makeGaussianFixture());
    auto snapshot = must(fixture.scene.snapshot());
    require(snapshot.gaussians.size() == 18, "Deterministic fixture size");
    ReferenceSettings settings;
    settings.extent = fixture.extent;
    settings.background = fixture.background;
    auto full = must(renderReference(snapshot, fixture.camera, settings));
    require(std::ranges::count_if(full.projected, [](const auto& entry) { return entry.visible; }) == 13, "Fixture visibility");
    require(full.projected[12].visible && full.projected[12].bounds.minX == 0, "Fixture clipped edge");
    settings.extent = {73, 51};
    settings.transmittanceCutoff = 0;
    for (uint32_t tileSize : {1u, 7u, 16u, 64u}) {
        settings.tileSize = tileSize;
        auto frame = must(renderReference(snapshot, fixture.camera, settings));
        std::vector<uint32_t> order(frame.projected.size());
        std::iota(order.begin(), order.end(), 0u);
        std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return frame.projected[a].depth < frame.projected[b].depth; });
        for (uint32_t y = 0; y < settings.extent.height; ++y) {
            for (uint32_t x = 0; x < settings.extent.width; ++x) {
                const auto expected = brutePixel(frame.projected, order, x, y, settings);
                const auto actual = frame.image.pixels[size_t{y} * settings.extent.width + x];
                near(actual.linearColor, expected.linearColor, 3e-6);
                near(actual.transmittance, expected.transmittance, 3e-6);
            }
        }
    }
}

void abiContract() {
    using namespace hrender::gaussian::abi;
    auto gaussian = gaussianAt({1, 2, 3}, {4, 5, 6}, {0.1f, 0.2f, 0.3f}, 0.4f);
    gaussian.covariance[0][1] = gaussian.covariance[1][0] = 0.2f;
    gaussian.covariance[0][2] = gaussian.covariance[2][0] = 0.3f;
    gaussian.covariance[1][2] = gaussian.covariance[2][1] = 0.4f;
    auto packed = packGaussian(gaussian);
    require(packed.positionOpacity == Float4{1, 2, 3, 0.4f}, "Gaussian position/opacity lanes");
    require(packed.covariance0 == Float4{4, 0.2f, 0.3f, 0} && packed.covariance1 == Float4{5, 0.4f, 6, 0}, "Gaussian covariance lanes/padding");
    require(packed.color == Float4{0.1f, 0.2f, 0.3f, 0}, "Gaussian color padding");
    auto camera = camera90();
    camera.position = {1, 2, 3};
    const auto matrices = must(makeCameraMatrices(camera, {19, 17}));
    const auto packedCamera = packCamera(matrices);
    require(packedCamera.viewport == UInt4{19, 17, 0, 0}, "Viewport layout");
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            near(packedCamera.view[column * 4 + row], matrices.view[column][row], 0);
            near(packedCamera.projection[column * 4 + row], matrices.projection[column][row], 0);
        }
    }
    require(packedCamera.view[12] == -1 && packedCamera.view[13] == -2 && packedCamera.view[14] == -3, "Column-major translation");
    ReferenceSettings settings;
    settings.extent = {19, 17};
    settings.tileSize = 8;
    const auto params = packRenderParams(settings, {3, 3, 8}, 42);
    require(params.grid == UInt4{19, 17, 8, 3} && params.limits == UInt4{3, 42, settings.maxReferences, version}, "Render parameters ABI");
    ProjectedGaussian projected;
    projected.gaussianId = 5;
    require(packProjected(projected).metadata == UInt4{0, 0, 5, 0}, "Culled record metadata");
    projected.visible = true;
    projected.depthKey = 123;
    projected.bounds = {1, 2, 3, 4};
    require(packProjected(projected).metadata == UInt4{1, 123, 5, 0} && packProjected(projected).bounds == UInt4{1, 2, 3, 4}, "Projected flags/bounds ABI");
    require(packReference({3, 12, 5}).keys == UInt4{3, 12, 5, 0}, "Tile reference ABI");
    require(packRange({4, 8}).range == std::array<uint32_t, 2>{4, 8}, "Tile range ABI");
}

} // namespace

int main(int argc, char** argv) {
    struct Test { const char* name; void (*function)(); };
    const std::array<Test, 8> tests{{
        {"camera", cameraContract}, {"scene", sceneContract}, {"projection", projectionContract},
        {"scan_capacity", scanAndCapacity}, {"tiles_sort", tileAndSort}, {"compositing", compositing},
        {"fixture_brute_force", fixtureAndBruteForce}, {"shader_abi", abiContract},
    }};
    bool selected = argc == 1;
    for (const auto& [name, test] : tests) {
        if (argc > 1 && std::string_view(argv[1]) != name) continue;
        selected = true;
        try { test(); std::cout << "PASS " << name << '\n'; }
        catch (const std::exception& error) { std::cerr << "FAIL " << name << ": " << error.what() << '\n'; return 1; }
    }
    return selected ? 0 : 1;
}
