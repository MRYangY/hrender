#include <hrender/assets/GaussianFixture.hpp>
#include <hrender/renderer/gaussian/GpuPreprocess.hpp>
#include <hrender/renderer/gaussian/ShaderAbi.hpp>

#include <emscripten.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

using namespace hrender;
using namespace hrender::rhi;
using namespace hrender::gaussian;
using namespace hrender::gaussian::abi;
using namespace hrender::compute;

namespace {

EM_JS(void, publishError, (const char* message), {
    const text = UTF8ToString(message);
    window.hrenderResult = {status: 'error', message: text};
    document.getElementById('status').textContent = text;
    console.error(text);
});

EM_JS(void, publishCase, (const char* name, int isScan, uint32_t count, uint32_t visible,
    uint32_t capacity, uint32_t total, uint32_t flags, uint32_t levels, uint32_t recordsChecked,
    double centerError, double conicError, double covarianceError, uint32_t depthUlps, int runs), {
    const item = {name: UTF8ToString(name), kind: isScan ? 'scan' : 'preprocess', count: count >>> 0,
        visible: visible >>> 0, capacity: capacity >>> 0, total: total >>> 0, flags: flags >>> 0,
        levels: levels >>> 0, recordsChecked: recordsChecked >>> 0, centerError, conicError, covarianceError,
        depthUlps: depthUlps >>> 0, runs, status: 'pass'};
    window.hrenderCases.push(item);
    const row = document.createElement('tr');
    for (const value of [item.name, item.count, item.levels, item.total,
        item.flags ? '0x' + item.flags.toString(16) : '0', 'PASS']) {
        const cell = document.createElement('td');
        cell.textContent = value;
        row.appendChild(cell);
    }
    document.getElementById('results').appendChild(row);
});

EM_JS(void, publishResult, (const char* adapter), {
    window.hrenderResult = {status: 'pass', backend: 'WebGPU', adapter: UTF8ToString(adapter), cases: window.hrenderCases};
    document.getElementById('status').textContent = 'PASS | ' + window.hrenderCases.length +
        ' cases | ' + UTF8ToString(adapter) + ' | GPU output agrees with CPU reference';
    console.log('HRender Preprocess:', JSON.stringify(window.hrenderResult));
});

Error validation(std::string message) { return {ErrorCode::Validation, std::move(message)}; }

// Test-only bounded capture. All stage copies follow all recorded kernels in one submission.
template<class Record>
Result<std::vector<std::byte>> capture(Device& device, std::span<const Buffer* const> sources, Record record) {
    uint64_t size = 0;
    for (const auto* source : sources) size += source->descriptor().size;
    constexpr uint64_t captureBudget = 16 * 1024 * 1024;
    if (!size || size > captureBudget) return Error{ErrorCode::CapacityExceeded, "Diagnostic capture budget exceeded"};
    auto staging = device.createBuffer({size, BufferUsage::CopyDestination | BufferUsage::MapRead});
    if (!staging) return staging.error();
    auto encoder = device.createCommandEncoder();
    if (!encoder) return encoder.error();
    if (auto status = record(*encoder.value()); !status) return status.error();
    uint64_t offset = 0;
    for (const auto* source : sources) {
        const auto count = source->descriptor().size;
        if (auto status = encoder.value()->copyBufferToBuffer(*source, 0, *staging.value(), offset, count); !status) return status.error();
        offset += count;
    }
    auto commands = encoder.value()->finish();
    if (!commands) return commands.error();
    auto submitted = device.submit(std::move(commands).value());
    if (!submitted) return submitted.error();
    if (auto status = submitted.value()->wait(); !status) return status.error();
    return device.readBuffer(*staging.value());
}

template<class T>
std::vector<T> decode(std::span<const std::byte> bytes, size_t& offset, const Buffer& buffer) {
    std::vector<T> result(static_cast<size_t>(buffer.descriptor().size) / sizeof(T));
    std::memcpy(result.data(), bytes.data() + offset, result.size() * sizeof(T));
    offset += result.size() * sizeof(T);
    return result;
}

struct Capture {
    std::vector<GpuProjectedGaussian> projected;
    std::vector<uint32_t> counts;
    std::vector<uint32_t> offsets;
    std::vector<GpuTileReference> references;
    GpuScanStatus status;
};

Result<Capture> decodeFrame(const GpuPreprocessFrame& frame, std::span<const std::byte> bytes) {
    const uint64_t expected = frame.projected().descriptor().size + frame.counts().descriptor().size +
        frame.offsets().descriptor().size + frame.references().descriptor().size + frame.status().descriptor().size;
    if (bytes.size() != expected) return validation("Unexpected preprocess capture length");
    size_t offset = 0;
    Capture result;
    result.projected = decode<GpuProjectedGaussian>(bytes, offset, frame.projected());
    result.counts = decode<uint32_t>(bytes, offset, frame.counts());
    result.offsets = decode<uint32_t>(bytes, offset, frame.offsets());
    result.references = decode<GpuTileReference>(bytes, offset, frame.references());
    result.status = decode<GpuScanStatus>(bytes, offset, frame.status()).front();
    return result;
}

Result<std::vector<std::byte>> captureFrame(Device& device, const GpuPreprocessFrame& frame) {
    const std::array sources{&frame.projected(), &frame.counts(), &frame.offsets(), &frame.references(), &frame.status()};
    return capture(device, sources, [&](CommandEncoder& encoder) { return frame.record(encoder); });
}

struct Errors { double center = 0; double conic = 0; double covariance = 0; uint32_t depthUlps = 0; };

bool near(float actual, float expected, double absolute, double relative, double& maximum) {
    if (!std::isfinite(actual) || !std::isfinite(expected)) return false;
    const double difference = std::abs(double(actual) - expected);
    maximum = std::max(maximum, difference);
    return difference <= absolute + relative * std::max(std::abs(double(actual)), std::abs(double(expected)));
}

uint32_t ulps(uint32_t a, uint32_t b) { return a > b ? a - b : b - a; }

Result<void> compareProjection(const GpuProjectedGaussian& actual, const ProjectedGaussian& reference, Errors& errors) {
    const auto expected = packProjected(reference);
    const auto id = reference.gaussianId;
    if (actual.metadata[0] != expected.metadata[0] || actual.metadata[2] != id || actual.metadata[3] != 0 ||
        actual.bounds != expected.bounds || actual.color != expected.color || actual.centerDepthOpacity[3] != reference.opacity || actual.conic[3] != 0.0f)
        return validation("Projection discrete fields differ at Gaussian " + std::to_string(id) +
            " GPU bounds " + std::to_string(actual.bounds[0]) + "," + std::to_string(actual.bounds[1]) + "," + std::to_string(actual.bounds[2]) + "," + std::to_string(actual.bounds[3]) +
            " CPU bounds " + std::to_string(expected.bounds[0]) + "," + std::to_string(expected.bounds[1]) + "," + std::to_string(expected.bounds[2]) + "," + std::to_string(expected.bounds[3]));
    if (!reference.visible) {
        if (actual.centerDepthOpacity != expected.centerDepthOpacity || actual.conic != expected.conic || actual.metadata != expected.metadata)
            return validation("Culled Gaussian record was not cleared");
        return {};
    }
    for (size_t lane = 0; lane < 2; ++lane) {
        if (!near(actual.centerDepthOpacity[lane], expected.centerDepthOpacity[lane], 0.002, 2e-6, errors.center))
            return validation("Projection center differs at Gaussian " + std::to_string(id));
    }
    double ignored = 0;
    const uint32_t depthUlps = ulps(actual.metadata[1], expected.metadata[1]);
    errors.depthUlps = std::max(errors.depthUlps, depthUlps);
    if (actual.metadata[1] != std::bit_cast<uint32_t>(actual.centerDepthOpacity[2]) || depthUlps > 8 ||
        !near(actual.centerDepthOpacity[2], reference.depth, 1e-6, 2e-6, ignored)) return validation("Projection depth or depth key differs");
    for (size_t lane = 0; lane < 3; ++lane) {
        if (!near(actual.conic[lane], expected.conic[lane], 2e-6, 3e-4, errors.conic))
            return validation("Projection conic differs at Gaussian " + std::to_string(id));
    }
    const double a = actual.conic[0], b = actual.conic[1], c = actual.conic[2];
    const double determinant = a * c - b * b;
    if (determinant <= 0) return validation("GPU conic is not positive definite");
    const std::array recovered{float(c / determinant), float(-b / determinant), float(a / determinant)};
    for (size_t lane = 0; lane < 3; ++lane) {
        if (!near(recovered[lane], reference.covariance[static_cast<int>(lane)], 0.005, 4e-4, errors.covariance))
            return validation("Recovered GPU screen covariance differs at Gaussian " + std::to_string(id));
    }
    return {};
}

bool zeroReferences(const std::vector<GpuTileReference>& references) {
    return std::ranges::all_of(references, [](const auto& reference) { return reference.keys == UInt4{}; });
}

Result<void> preprocessCase(Device& device, GpuPreprocess& preprocess, const char* name, const SceneSnapshot& scene,
    const Camera& camera, const ReferenceSettings& settings, bool overflow = false, bool repeat = false) {
    auto expectedSettings = settings;
    if (overflow) expectedSettings.maxReferences = 4'194'304;
    auto reference = renderReference(scene, camera, expectedSettings);
    if (!reference) return reference.error();
    const auto& cpu = reference.value();
    if (overflow) {
        auto failed = renderReference(scene, camera, settings);
        if (failed || failed.error().code != ErrorCode::CapacityExceeded) return validation("CPU reference did not reject capacity overflow");
    }

    auto prepared = preprocess.prepare(scene, camera, settings);
    if (!prepared) return prepared.error();
    const auto& frame = *prepared.value();
    auto raw = captureFrame(device, frame);
    if (!raw) return raw.error();
    if (repeat) {
        auto second = captureFrame(device, frame);
        if (!second) return second.error();
        if (raw.value() != second.value()) return validation("Repeated prepared frame produced different GPU bytes");
    }
    auto capture = decodeFrame(frame, raw.value());
    if (!capture) return capture.error();
    const auto& gpu = capture.value();
    const uint32_t expectedFlags = overflow ? scanCapacityExceeded : 0u;
    const uint32_t expectedTotal = std::min(cpu.offsets.back(), frame.referenceCapacity());
    if (gpu.status.flags != expectedFlags || gpu.status.total != expectedTotal || gpu.status.reserved0 || gpu.status.reserved1 ||
        (!overflow && expectedTotal != cpu.offsets.back())) return validation("Preprocess status/total differs for " + std::string(name));
    if (frame.grid().columns != cpu.grid.columns || frame.grid().rows != cpu.grid.rows) return validation("Tile grid differs");

    Errors errors;
    uint32_t visible = 0;
    for (size_t i = 0; i < scene.gaussians.size(); ++i) {
        if (auto status = compareProjection(gpu.projected[i], cpu.projected[i], errors); !status) return status.error();
        visible += gpu.projected[i].metadata[0];
        if (gpu.counts[i] != cpu.tileCounts[i]) return validation("Tile count differs at Gaussian " + std::to_string(i));
    }
    for (size_t i = 0; i < cpu.offsets.size(); ++i) {
        if (gpu.offsets[i] != std::min(cpu.offsets[i], frame.referenceCapacity())) return validation("Exclusive scan differs at " + std::to_string(i));
    }
    if (overflow) {
        if (!zeroReferences(gpu.references)) return validation("Capacity overflow modified reference storage");
    } else {
        if (gpu.references.size() < cpu.emitted.size()) return validation("GPU reference array too small");
        for (size_t i = 0; i < cpu.emitted.size(); ++i) {
            const auto ref = gpu.references[i].keys;
            const auto expected = cpu.emitted[i];
            if (ref[0] != expected.tileId || ref[2] != expected.gaussianId || ref[3] ||
                ref[1] != gpu.projected[ref[2]].metadata[1] || ulps(ref[1], expected.depthKey) > 8)
                return validation("Emit record differs at index " + std::to_string(i));
        }
        for (size_t i = cpu.emitted.size(); i < gpu.references.size(); ++i)
            if (gpu.references[i].keys != UInt4{}) return validation("Emit modified unused reference capacity");
    }
    publishCase(name, 0, frame.gaussianCount(), visible, frame.referenceCapacity(), gpu.status.total, gpu.status.flags,
        frame.scanLevels(), static_cast<uint32_t>(overflow ? gpu.references.size() : cpu.emitted.size()),
        errors.center, errors.conic, errors.covariance, errors.depthUlps, repeat ? 2 : 1);
    return {};
}

WorldGaussian gaussianAt(math::Vec3 position, math::Vec3 variances = math::Vec3(0.04f), float opacity = 0.8f) {
    math::Mat3 covariance(0.0f);
    covariance[0][0] = variances.x;
    covariance[1][1] = variances.y;
    covariance[2][2] = variances.z;
    return {position, covariance, {0.2f, 0.7f, 0.4f}, opacity};
}

Result<void> numericFailure(Device& device, GpuPreprocess& preprocess) {
    SceneSnapshot scene{{gaussianAt({0, 0, -0.2f}, math::Vec3(1e35f))}};
    ReferenceSettings settings;
    Camera camera;
    auto reference = renderReference(scene, camera, settings);
    if (reference || reference.error().code != ErrorCode::Validation) return validation("CPU reference did not reject unrepresentable projection");
    auto frame = preprocess.prepare(scene, camera, settings);
    if (!frame) return frame.error();
    auto raw = captureFrame(device, *frame.value());
    if (!raw) return raw.error();
    auto capture = decodeFrame(*frame.value(), raw.value());
    if (!capture) return capture.error();
    if (capture.value().status.flags != preprocessProjectionInvalid || capture.value().status.total ||
        capture.value().projected[0].metadata != UInt4{} || capture.value().counts[0] ||
        capture.value().offsets[0] || capture.value().offsets[1] || !zeroReferences(capture.value().references))
        return validation("Non-finite GPU projection was not safely rejected");
    publishCase("numeric-error", 0, 1, 0, frame.value()->referenceCapacity(), 0, preprocessProjectionInvalid,
        frame.value()->scanLevels(), static_cast<uint32_t>(capture.value().references.size()), 0, 0, 0, 0, 1);
    return {};
}

Result<void> scanCase(Device& device, GpuExclusiveScan& scan, const char* name, std::span<const uint32_t> values, uint32_t capacity) {
    const auto n = static_cast<uint32_t>(values.size());
    const uint64_t inputBytes = uint64_t{std::max(n, 1u)} * 4;
    auto counts = device.createBuffer({inputBytes, BufferUsage::Storage}, std::as_bytes(values));
    if (!counts) return counts.error();
    auto offsets = device.createBuffer({(uint64_t{n} + 1) * 4, BufferUsage::Storage | BufferUsage::CopySource});
    if (!offsets) return offsets.error();
    const GpuScanStatus initial{};
    auto status = device.createBuffer({sizeof(initial), BufferUsage::Storage | BufferUsage::CopySource}, std::as_bytes(std::span(&initial, 1)));
    if (!status) return status.error();
    auto plan = scan.prepare(*counts.value(), *offsets.value(), *status.value(), n, capacity);
    if (!plan) return plan.error();
    const std::array sources{static_cast<const Buffer*>(offsets.value().get()), static_cast<const Buffer*>(status.value().get())};
    auto raw = capture(device, sources, [&](CommandEncoder& encoder) { return plan.value()->record(encoder); });
    if (!raw) return raw.error();
    if (raw.value().size() != offsets.value()->descriptor().size + sizeof(initial)) return validation("Invalid scan readback size");
    size_t offset = 0;
    const auto actual = decode<uint32_t>(raw.value(), offset, *offsets.value());
    const auto state = decode<GpuScanStatus>(raw.value(), offset, *status.value()).front();
    auto cpu = exclusiveScan(values, capacity);
    if (cpu) {
        if (actual != cpu.value() || state.flags != 0 || state.total != cpu.value().back()) return validation("GPU scan differs from CPU reference");
    } else {
        if (cpu.error().code != ErrorCode::CapacityExceeded || state.flags != scanCapacityExceeded || state.total != capacity)
            return validation("GPU scan overflow status differs");
        uint64_t total = 0;
        for (size_t i = 0; i <= values.size(); ++i) {
            if (actual[i] != std::min(total, uint64_t{capacity})) return validation("Saturated scan offset differs");
            if (i < values.size()) total += values[i];
        }
    }
    uint32_t levels = 0;
    for (uint32_t elements = n; elements; elements = (elements - 1) / scanWorkgroupSize + 1) {
        ++levels;
        if (elements <= scanWorkgroupSize) break;
    }
    if (state.reserved0 || state.reserved1 || levels != plan.value()->levels()) return validation("Scan metadata differs");
    publishCase(name, 1, n, 0, capacity, state.total, state.flags, levels, n + 1, 0, 0, 0, 0, 1);
    return {};
}

Result<void> run() {
    auto device = createDevice(Backend::WebGPU);
    if (!device) return device.error();
    auto preprocess = GpuPreprocess::create(*device.value());
    if (!preprocess) return preprocess.error();
    auto scan = GpuExclusiveScan::create(*device.value());
    if (!scan) return scan.error();
    auto fixture = assets::makeGaussianFixture();
    if (!fixture) return fixture.error();
    auto snapshot = fixture.value().scene.snapshot();
    if (!snapshot) return snapshot.error();
    ReferenceSettings settings;
    settings.extent = fixture.value().extent;
    settings.background = fixture.value().background;
    if (auto result = preprocessCase(*device.value(), *preprocess.value(), "fixture-repeat", snapshot.value(), fixture.value().camera, settings, false, true); !result)
        return result.error();

    Camera rotated = fixture.value().camera;
    rotated.position = {0.1f, -0.2f, 0.3f};
    rotated.orientation = glm::angleAxis(glm::radians(12.0f), math::Vec3(0, 1, 0));
    auto irregular = settings;
    irregular.extent = {101, 73};
    irregular.tileSize = 7;
    irregular.sigmaCutoff = 2.5f;
    irregular.minVariance = 0.45f;
    if (auto result = preprocessCase(*device.value(), *preprocess.value(), "rotated-irregular", snapshot.value(), rotated, irregular); !result) return result.error();

    Camera analyticCamera;
    analyticCamera.verticalFovRadians = glm::radians(90.0f);
    analyticCamera.farPlane = 10.0f;
    ReferenceSettings analytic;
    analytic.extent = {200, 100};
    analytic.minVariance = 0;
    SceneSnapshot edges{{gaussianAt({1, 1, -2}, {0.04f, 0.09f, 0.16f}), gaussianAt({0, 0, 1}), gaussianAt({0, 0, -0.05f}),
        gaussianAt({0, 0, -11}), gaussianAt({50, 0, -2}), gaussianAt({0, 0, -2}, math::Vec3(0.04f), 0),
        gaussianAt({-4.2f, 0, -2}), gaussianAt({0, 0, -0.1f}), gaussianAt({0, 0, -10})}};
    if (auto result = preprocessCase(*device.value(), *preprocess.value(), "analytic-culling", edges, analyticCamera, analytic); !result) return result.error();
    if (auto result = preprocessCase(*device.value(), *preprocess.value(), "empty", {}, rotated, irregular); !result) return result.error();
    SceneSnapshot allCulled{std::vector<WorldGaussian>(129, gaussianAt({0, 0, 1}))};
    if (auto result = preprocessCase(*device.value(), *preprocess.value(), "all-culled", allCulled, analyticCamera, irregular); !result) return result.error();

    SceneSnapshot large;
    large.gaussians.reserve(16385);
    for (uint32_t i = 0; i < 16385; ++i) {
        const float x = -0.65f + 0.31f * float(i % 5);
        const float y = -0.37f + 0.39f * float((i / 5) % 3);
        const float depth = 2.13f + 0.51f * float((i / 15) % 4);
        large.gaussians.push_back(gaussianAt({x, y, i % 11 == 0 ? 1.0f : -depth}, {0.037f, 0.051f, 0.023f}, i % 7 == 0 ? 0.0f : 0.8f));
    }
    ReferenceSettings smallViewport;
    smallViewport.extent = {17, 15};
    smallViewport.tileSize = 8;
    smallViewport.maxReferences = 100000;
    if (auto result = preprocessCase(*device.value(), *preprocess.value(), "multilevel-16385", large, analyticCamera, smallViewport); !result) return result.error();
    auto overflow = settings;
    overflow.maxReferences = 10;
    if (auto result = preprocessCase(*device.value(), *preprocess.value(), "capacity-10", snapshot.value(), fixture.value().camera, overflow, true); !result) return result.error();
    overflow.maxReferences = 0;
    if (auto result = preprocessCase(*device.value(), *preprocess.value(), "capacity-zero", snapshot.value(), fixture.value().camera, overflow, true); !result) return result.error();
    if (auto result = numericFailure(*device.value(), *preprocess.value()); !result) return result.error();
    auto invalid = edges;
    invalid.gaussians[0].opacity = 2.0f;
    auto invalidPrepared = preprocess.value()->prepare(invalid, analyticCamera, analytic);
    if (invalidPrepared || invalidPrepared.error().code != ErrorCode::InvalidArgument) return validation("Invalid world Gaussian accepted");

    constexpr uint32_t max = std::numeric_limits<uint32_t>::max();
    for (uint32_t n : {0u, 1u, 127u, 128u, 129u, 16385u}) {
        std::vector<uint32_t> counts(n);
        for (uint32_t i = 0; i < n; ++i) counts[i] = (i * 13u + 5u) % 17u;
        const auto name = "scan-" + std::to_string(n);
        if (auto result = scanCase(*device.value(), *scan.value(), name.c_str(), counts, max); !result) return result.error();
    }
    const std::array limitExact{max - 2, 2u};
    if (auto result = scanCase(*device.value(), *scan.value(), "scan-u32-exact", limitExact, max); !result) return result.error();
    std::vector<uint32_t> acrossBlocks(129, 0);
    acrossBlocks[127] = max - 10;
    acrossBlocks[128] = 20;
    if (auto result = scanCase(*device.value(), *scan.value(), "scan-u32-overflow", acrossBlocks, max); !result) return result.error();
    const std::array limited{0u, 3u, 0u, 5u};
    if (auto result = scanCase(*device.value(), *scan.value(), "scan-budget-overflow", limited, 6); !result) return result.error();
    publishResult(device.value()->capabilities().adapterDescription.c_str());
    return {};
}

} // namespace

int main() {
    if (auto status = run(); !status) { publishError(status.error().message.c_str()); return 1; }
    return 0;
}
