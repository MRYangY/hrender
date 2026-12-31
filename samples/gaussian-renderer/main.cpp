#include <hrender/assets/GaussianFixture.hpp>
#include <hrender/platform/Browser.hpp>
#include <hrender/renderer/gaussian/GpuRenderer.hpp>
#include <hrender/renderer/gaussian/ShaderAbi.hpp>
#include "../common/ReferenceImage.hpp"

#include "../common/SampleBackend.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

using namespace hrender;
using namespace hrender::rhi;
using namespace hrender::compute;
using namespace hrender::gaussian;
using namespace hrender::gaussian::abi;

namespace {

// Keep the final GPU-presented canvas configured after validation completes.
std::unique_ptr<Device> visibleDevice;
std::unique_ptr<Surface> visibleSurface;

#ifdef __EMSCRIPTEN__
EM_JS(void, publishError, (const char* message), {
    const text = UTF8ToString(message);
    window.hrenderResult = {status: 'error', message: text};
    document.getElementById('status').textContent = text;
    console.error(text);
});

EM_JS(void, publishCase, (const char* name, int kind, uint32_t count, uint32_t refs, uint32_t capacity,
    uint32_t radixPasses, uint32_t tiles, uint32_t pixels, uint32_t flags,
    double rgbError, double transmittanceError, uint32_t displayError), {
    const item = {name: UTF8ToString(name), kind: kind ? 'radix' : 'render', count: count >>> 0, refs: refs >>> 0,
        capacity: capacity >>> 0, radixPasses: radixPasses >>> 0, tiles: tiles >>> 0, pixels: pixels >>> 0,
        flags: flags >>> 0, rgbError, transmittanceError, displayError: displayError >>> 0, status: 'pass'};
    window.hrenderCases.push(item);
    const row = document.createElement('tr');
    for (const value of [item.name, item.refs, item.radixPasses, item.pixels, item.flags ? '0x' + item.flags.toString(16) : '0', 'PASS']) {
        const cell = document.createElement('td');
        cell.textContent = value;
        row.appendChild(cell);
    }
    document.getElementById('results').appendChild(row);
});

EM_JS(void, publishResult, (const char* adapter), {
    window.hrenderResult = {status: 'pass', backend: 'WebGPU', adapter: UTF8ToString(adapter), cases: window.hrenderCases,
        fixtureRepeatIdentical: true};
    document.getElementById('status').textContent = 'PASS | ' + window.hrenderCases.length + ' cases | ' + UTF8ToString(adapter) + ' | GPU raster and CPU reference agree';
    console.log('HRender Gaussian Renderer:', JSON.stringify(window.hrenderResult));
});

#else
void publishError(const char* message) { std::cerr << message << '\n'; }
void publishCase(const char* name, int, uint32_t, uint32_t refs, uint32_t, uint32_t, uint32_t, uint32_t pixels,
                 uint32_t, double rgb, double transmission, uint32_t display) {
    std::cout << name << " passed, refs=" << refs << " pixels=" << pixels << " errors="
              << rgb << '/' << transmission << '/' << display << '\n';
}
void publishResult(const char* adapter) { std::cout << "PASS on " << adapter << '\n'; }
#endif

Error validation(std::string message) { return {ErrorCode::Validation, std::move(message)}; }

template<class T>
std::vector<T> decode(std::span<const std::byte> bytes, size_t& offset, const Buffer& buffer) {
    std::vector<T> result(static_cast<size_t>(buffer.descriptor().size) / sizeof(T));
    std::memcpy(result.data(), bytes.data() + offset, result.size() * sizeof(T));
    offset += result.size() * sizeof(T);
    return result;
}

bool zeroRecords(std::span<const GpuTileReference> refs) {
    return std::ranges::all_of(refs, [](const auto& ref) { return ref.keys == UInt4{}; });
}

std::vector<GpuTileReference> stableReference(std::span<const GpuTileReference> input) {
    std::vector<GpuTileReference> sorted(input.begin(), input.end());
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.keys[1] < b.keys[1]; });
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.keys[0] < b.keys[0]; });
    return sorted;
}

bool equalRecords(std::span<const GpuTileReference> actual, std::span<const GpuTileReference> expected) {
    return std::ranges::equal(actual, expected, [](const auto& a, const auto& b) { return a.keys == b.keys; });
}

Result<void> sortCase(Device& device, GpuRadixSort& sorter, const char* name, uint32_t count, uint32_t capacity,
                      bool equalKeys = false, bool invalidTotal = false) {
    const uint32_t allocated = std::max(capacity, 1u);
    const std::array<uint32_t, 9> keys{0u, 1u, 0xFu, 0x10u, 0x12345678u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFEu, 0xFFFFFFFFu};
    std::vector<GpuTileReference> input(allocated, GpuTileReference{UInt4{0xDEADBEEFu, 0xBAADF00Du, 0xAAAAAAAAu, 0xBBBBBBBBu}});
    for (uint32_t i = 0; i < std::min(count, capacity); ++i) {
        input[i].keys = {equalKeys ? 7u : keys[(i * 5u + i / 11u) % keys.size()],
            equalKeys ? 0x80000000u : keys[(i * 7u + i / 5u) % keys.size()], i, ~i};
    }
    auto buffer = device.createBuffer({uint64_t{allocated} * sizeof(GpuTileReference), BufferUsage::Storage}, std::as_bytes(std::span(input)));
    if (!buffer) return buffer.error();
    const GpuScanStatus initial{0, count, 0, 0};
    auto inputStatus = device.createBuffer({sizeof(initial), BufferUsage::CopySource}, std::as_bytes(std::span(&initial, 1)));
    if (!inputStatus) return inputStatus.error();
    auto plan = sorter.prepare(*buffer.value(), *inputStatus.value(), capacity);
    if (!plan) return plan.error();
    const auto bytes = plan.value()->sorted().descriptor().size;
    auto staging = device.createBuffer({bytes + sizeof(GpuScanStatus), BufferUsage::CopyDestination | BufferUsage::MapRead});
    if (!staging) return staging.error();
    auto encoder = device.createCommandEncoder();
    if (!encoder) return encoder.error();
    if (auto status = plan.value()->record(*encoder.value()); !status) return status.error();
    if (auto status = encoder.value()->copyBufferToBuffer(plan.value()->sorted(), 0, *staging.value(), 0, bytes); !status) return status.error();
    if (auto status = encoder.value()->copyBufferToBuffer(plan.value()->status(), 0, *staging.value(), bytes, sizeof(GpuScanStatus)); !status) return status.error();
    auto commands = encoder.value()->finish();
    if (!commands) return commands.error();
    auto submitted = device.submit(std::move(commands).value());
    if (!submitted) return submitted.error();
    if (auto status = submitted.value()->wait(); !status) return status.error();
    auto data = device.readBuffer(*staging.value());
    if (!data) return data.error();
    if (data.value().size() != bytes + sizeof(GpuScanStatus)) return validation("Invalid radix readback length");
    size_t offset = 0;
    const auto actual = decode<GpuTileReference>(data.value(), offset, plan.value()->sorted());
    const auto state = decode<GpuScanStatus>(data.value(), offset, plan.value()->status()).front();
    if (invalidTotal) {
        if (state.flags != radixSortInvalid || state.total != count || !zeroRecords(actual)) return validation("Invalid GPU sort total did not suppress writes");
    } else {
        const auto expected = stableReference(std::span(input).first(count));
        if (state.flags != 0 || state.total != count || !equalRecords(std::span(actual).first(count), expected) ||
            !zeroRecords(std::span(actual).subspan(count))) return validation("Stable radix sort mismatch: " + std::string(name));
    }
    publishCase(name, 1, count, invalidTotal ? 0u : count, capacity, plan.value()->digitPasses(), 0, 0, state.flags, 0, 0, 0);
    return {};
}

struct Capture {
    std::vector<std::byte> stages;
    std::vector<std::byte> linear;
    std::vector<std::byte> surface;
    uint32_t linearRow = 0;
};

Result<Capture> capture(Device& device, Surface& surface, const GpuGaussianFrame& frame) {
    const auto& pre = frame.preprocess();
    const std::array buffers{&pre.references(), &frame.sorted(), &frame.ranges(), &pre.status(), &frame.status()};
    uint64_t stageBytes = 0;
    for (const auto* buffer : buffers) stageBytes += buffer->descriptor().size;
    const auto extent = frame.linearImage().extent();
    const uint32_t linearRow = static_cast<uint32_t>((uint64_t{extent.width} * 16 + 255) & ~uint64_t{255});
    const uint64_t linearBytes = uint64_t{linearRow} * extent.height;
    const uint64_t surfaceBytes = uint64_t{frame.displayRowBytes()} * extent.height;
    if (stageBytes + linearBytes + surfaceBytes > 16 * 1024 * 1024)
        return Error{ErrorCode::CapacityExceeded, "Gaussian rendering diagnostic capture budget exceeded"};
    constexpr auto stagingUsage = BufferUsage::CopyDestination | BufferUsage::MapRead;
    auto stageBuffer = device.createBuffer({stageBytes, stagingUsage});
    if (!stageBuffer) return stageBuffer.error();
    auto linearBuffer = device.createBuffer({linearBytes, stagingUsage});
    if (!linearBuffer) return linearBuffer.error();
    auto surfaceBuffer = device.createBuffer({surfaceBytes, stagingUsage});
    if (!surfaceBuffer) return surfaceBuffer.error();
    if (surface.extent().width != extent.width || surface.extent().height != extent.height) {
        if (auto status = surface.resize(extent); !status) return status.error();
    }
    auto target = surface.acquire();
    if (!target) return target.error();
    auto encoder = device.createCommandEncoder();
    if (!encoder) { (void)surface.discard(); return encoder.error(); }
    const auto record = [&]() -> Result<void> {
        if (auto status = frame.record(*encoder.value()); !status) return status.error();
        if (auto status = frame.recordPresent(*encoder.value(), *target.value()); !status) return status.error();
        uint64_t offset = 0;
        for (const auto* source : buffers) {
            const auto size = source->descriptor().size;
            if (auto status = encoder.value()->copyBufferToBuffer(*source, 0, *stageBuffer.value(), offset, size); !status) return status.error();
            offset += size;
        }
        if (auto status = encoder.value()->copyTextureToBuffer(frame.linearImage(), *linearBuffer.value(), linearRow); !status) return status.error();
        return encoder.value()->copyTextureToBuffer(*target.value(), *surfaceBuffer.value(), frame.displayRowBytes());
    };
    if (auto status = record(); !status) { (void)surface.discard(); return status.error(); }
    auto commands = encoder.value()->finish();
    if (!commands) { (void)surface.discard(); return commands.error(); }
    auto submitted = device.submit(std::move(commands).value());
    if (!submitted) { (void)surface.discard(); return submitted.error(); }
    if (auto status = surface.present(); !status) return status.error();
    if (auto status = submitted.value()->wait(); !status) return status.error();
    auto stages = device.readBuffer(*stageBuffer.value());
    if (!stages) return stages.error();
    auto linear = device.readBuffer(*linearBuffer.value());
    if (!linear) return linear.error();
    auto display = device.readBuffer(*surfaceBuffer.value());
    if (!display) return display.error();
    if (stages.value().size() != stageBytes || linear.value().size() != linearBytes || display.value().size() != surfaceBytes)
        return validation("Unexpected Gaussian capture size");
    return Capture{std::move(stages).value(), std::move(linear).value(), std::move(display).value(), linearRow};
}

struct Errors { double rgb = 0; double transmittance = 0; uint32_t display = 0; };

Result<Errors> comparePixels(const GpuGaussianFrame& frame, const Capture& captured, const ReferenceImage& expected, TextureFormat format) {
    Errors errors;
    const auto bytes = samples::toSrgbRgb8(expected);
    const auto extent = expected.extent;
    for (uint32_t y = 0; y < extent.height; ++y) {
        for (uint32_t x = 0; x < extent.width; ++x) {
            const size_t index = size_t{y} * extent.width + x;
            std::array<float, 4> pixel{};
            std::memcpy(pixel.data(), captured.linear.data() + size_t{y} * captured.linearRow + size_t{x} * 16, sizeof(pixel));
            const auto& target = expected.pixels[index];
            for (int channel = 0; channel < 4; ++channel) {
                const double value = channel < 3 ? target.linearColor[channel] : target.transmittance;
                const double error = std::abs(double(pixel[channel]) - value);
                if (channel < 3) errors.rgb = std::max(errors.rgb, error);
                else errors.transmittance = std::max(errors.transmittance, error);
                if (!std::isfinite(pixel[channel]) || error > 3e-4 + 5e-4 * std::abs(value))
                    return validation("Raster pixel differs at " + std::to_string(x) + "," + std::to_string(y) + " channel " + std::to_string(channel) +
                        " GPU=" + std::to_string(pixel[channel]) + " CPU=" + std::to_string(value));
            }
            const auto* surface = captured.surface.data() + size_t{y} * frame.displayRowBytes() + size_t{x} * 4;
            for (size_t channel = 0; channel < 3; ++channel) {
                const auto physical = format == TextureFormat::BGRA8Unorm ? 2 - channel : channel;
                const auto delta = static_cast<uint32_t>(std::abs(int(std::to_integer<uint8_t>(surface[physical])) - int(bytes[index * 3 + channel])));
                errors.display = std::max(errors.display, delta);
                if (delta > 2) return validation("GPU-presented sRGB pixel differs from CPU display reference");
            }
            if (std::to_integer<uint8_t>(surface[3]) != 255) return validation("GPU presentation alpha is not opaque");
        }
    }
    return errors;
}

struct Validation { Errors errors; uint32_t refs; uint32_t flags; };

Result<Validation> compareFrame(const GpuGaussianFrame& frame, const Capture& captured, const ReferenceFrame* cpu,
    const ReferenceSettings& settings, TextureFormat format, bool overflow) {
    const auto& pre = frame.preprocess();
    size_t offset = 0;
    const auto emitted = decode<GpuTileReference>(captured.stages, offset, pre.references());
    const auto sorted = decode<GpuTileReference>(captured.stages, offset, frame.sorted());
    const auto ranges = decode<GpuTileRange>(captured.stages, offset, frame.ranges());
    const auto preStatus = decode<GpuScanStatus>(captured.stages, offset, pre.status()).front();
    const auto status = decode<GpuScanStatus>(captured.stages, offset, frame.status()).front();
    if (overflow) {
        if (preStatus.flags != scanCapacityExceeded || status.flags != scanCapacityExceeded || status.total != pre.referenceCapacity() ||
            !zeroRecords(sorted) || !std::ranges::all_of(ranges, [](auto range) { return range.range == std::array<uint32_t, 2>{0, 0}; }))
            return validation("Overflowed frame was not rejected by sort/range");
        ReferenceImage background{settings.extent, std::vector<ReferencePixel>(size_t{settings.extent.width} * settings.extent.height,
            ReferencePixel{settings.background, 1.0f})};
        auto errors = comparePixels(frame, captured, background, format);
        if (!errors) return errors.error();
        return Validation{errors.value(), 0, status.flags};
    }
    if (!cpu || status.flags || preStatus.flags || status.total != cpu->emitted.size() || preStatus.total != status.total ||
        sorted.size() < status.total || emitted.size() < status.total || ranges.size() != cpu->ranges.size())
        return validation("GPU frame status or data sizes differ from CPU reference");
    const auto expectedFromGpu = stableReference(std::span(emitted).first(status.total));
    if (!equalRecords(std::span(sorted).first(status.total), expectedFromGpu)) return validation("GPU sort is not stable on GPU-generated keys");
    for (uint32_t i = 0; i < status.total; ++i) {
        const auto compareRef = [](const UInt4& gpu, TileReference reference) {
            const auto ulps = gpu[1] > reference.depthKey ? gpu[1] - reference.depthKey : reference.depthKey - gpu[1];
            return gpu[0] == reference.tileId && gpu[2] == reference.gaussianId && gpu[3] == 0 && ulps <= 8;
        };
        if (!compareRef(emitted[i].keys, cpu->emitted[i]) || !compareRef(sorted[i].keys, cpu->sorted[i]))
            return validation("GPU emitted/sorted record differs from CPU reference at " + std::to_string(i));
    }
    if (!zeroRecords(std::span(sorted).subspan(status.total))) return validation("GPU sort wrote beyond active prefix");
    for (size_t i = 0; i < ranges.size(); ++i) {
        if (ranges[i].range != packRange(cpu->ranges[i]).range) return validation("GPU tile range differs from CPU at tile " + std::to_string(i));
    }
    auto errors = comparePixels(frame, captured, cpu->image, format);
    if (!errors) return errors.error();
    return Validation{errors.value(), status.total, status.flags};
}

void reportFrame(const char* name, const GpuGaussianFrame& frame, const Validation& result) {
    const auto grid = frame.preprocess().grid();
    const auto extent = frame.linearImage().extent();
    publishCase(name, 0, frame.preprocess().gaussianCount(), result.refs, frame.preprocess().referenceCapacity(), frame.radixPasses(),
        grid.columns * grid.rows, extent.width * extent.height, result.flags, result.errors.rgb, result.errors.transmittance, result.errors.display);
}

Result<void> renderCase(Device& device, Surface& surface, GpuGaussianRenderer& renderer, const char* name,
    const SceneSnapshot& scene, const Camera& camera, const ReferenceSettings& settings, bool overflow = false) {
    auto reference = renderReference(scene, camera, settings);
    if (overflow) {
        if (reference || reference.error().code != ErrorCode::CapacityExceeded) return validation("CPU did not reject reference overflow");
    } else if (!reference) return reference.error();
    auto frame = renderer.prepare(scene, camera, settings, surface.format());
    if (!frame) return frame.error();
    auto captured = capture(device, surface, *frame.value());
    if (!captured) return captured.error();
    auto result = compareFrame(*frame.value(), captured.value(), overflow ? nullptr : &reference.value(), settings, surface.format(), overflow);
    if (!result) return Error{result.error().code, std::string(name) + ": " + result.error().message};
    reportFrame(name, *frame.value(), result.value());
    return {};
}

WorldGaussian gaussianAt(math::Vec3 position, math::Vec3 color, float opacity = 0.5f, math::Vec3 variance = math::Vec3(0.04f)) {
    math::Mat3 covariance(0.0f);
    covariance[0][0] = variance.x; covariance[1][1] = variance.y; covariance[2][2] = variance.z;
    return {position, covariance, color, opacity};
}

Result<void> run() {
    auto deviceResult = createDevice(samples::backend);
    if (!deviceResult) return deviceResult.error();
    auto& device = *deviceResult.value();
    auto surfaceResult = samples::createSurface(device, {320, 240});
    if (!surfaceResult) return surfaceResult.error();
    auto& surface = *surfaceResult.value();
    auto renderer = GpuGaussianRenderer::create(device);
    if (!renderer) return renderer.error();
    auto sorter = GpuRadixSort::create(device);
    if (!sorter) return sorter.error();
    if (auto result = sortCase(device, *sorter.value(), "radix-mixed-u32", 1025, 1299); !result) return result.error();
    if (auto result = sortCase(device, *sorter.value(), "radix-equal-keys", 257, 385, true); !result) return result.error();
    if (auto result = sortCase(device, *sorter.value(), "radix-empty-prefix", 0, 129); !result) return result.error();
    if (auto result = sortCase(device, *sorter.value(), "radix-invalid-total", 130, 129, false, true); !result) return result.error();
    if (auto result = sortCase(device, *sorter.value(), "radix-invalid-zero-capacity", 1, 0, false, true); !result) return result.error();

    auto fixture = assets::makeGaussianFixture();
    if (!fixture) return fixture.error();
    auto scene = fixture.value().scene.snapshot();
    if (!scene) return scene.error();
    ReferenceSettings fixtureSettings;
    fixtureSettings.extent = fixture.value().extent;
    fixtureSettings.background = fixture.value().background;
    auto reference = renderReference(scene.value(), fixture.value().camera, fixtureSettings);
    if (!reference) return reference.error();
    auto fixtureFrame = renderer.value()->prepare(scene.value(), fixture.value().camera, fixtureSettings, surface.format());
    if (!fixtureFrame) return fixtureFrame.error();
    auto first = capture(device, surface, *fixtureFrame.value());
    if (!first) return first.error();
    auto fixtureResult = compareFrame(*fixtureFrame.value(), first.value(), &reference.value(), fixtureSettings, surface.format(), false);
    if (!fixtureResult) return fixtureResult.error();
    reportFrame("fixture-first", *fixtureFrame.value(), fixtureResult.value());

    Camera rotated = fixture.value().camera;
    rotated.position = {0.1f, -0.2f, 0.3f};
    rotated.orientation = glm::angleAxis(glm::radians(12.0f), math::Vec3(0, 1, 0));
    auto irregular = fixtureSettings;
    irregular.extent = {101, 73};
    irregular.tileSize = 7;
    irregular.sigmaCutoff = 2.5f;
    irregular.minVariance = 0.45f;
    irregular.transmittanceCutoff = 0.0f;
    if (auto result = renderCase(device, surface, *renderer.value(), "rotated-irregular", scene.value(), rotated, irregular); !result) return result.error();

    Camera analyticCamera;
    analyticCamera.verticalFovRadians = glm::radians(90.0f);
    ReferenceSettings analytic;
    analytic.extent = {1, 1};
    analytic.tileSize = 1;
    analytic.background = {0.2f, 0.3f, 0.4f};
    analytic.transmittanceCutoff = 0.25f;
    SceneSnapshot overlap{{gaussianAt({0, 0, -2}, {1, 0, 0}, 0.5f), gaussianAt({0, 0, -2}, {0, 1, 0}, 0.5f),
        gaussianAt({0, 0, -3}, {0, 0, 1}, 0.8f)}};
    if (auto result = renderCase(device, surface, *renderer.value(), "equal-depth-early-stop", overlap, analyticCamera, analytic); !result) return result.error();
    analytic.transmittanceCutoff = 0;
    analytic.alphaCap = 0.4f;
    if (auto result = renderCase(device, surface, *renderer.value(), "alpha-cap-no-cutoff", overlap, analyticCamera, analytic); !result) return result.error();

    auto small = fixtureSettings;
    small.extent = {17, 15};
    small.tileSize = 8;
    if (auto result = renderCase(device, surface, *renderer.value(), "empty", {}, analyticCamera, small); !result) return result.error();
    SceneSnapshot culled{std::vector<WorldGaussian>(129, gaussianAt({0, 0, 2}, {1, 0, 0}))};
    if (auto result = renderCase(device, surface, *renderer.value(), "all-culled", culled, analyticCamera, small); !result) return result.error();
    SceneSnapshot large;
    large.gaussians.reserve(16385);
    for (uint32_t i = 0; i < 16385; ++i) {
        const float x = -0.65f + 0.31f * float(i % 5);
        const float y = -0.37f + 0.39f * float((i / 5) % 3);
        const float depth = 2.13f + 0.51f * float((i / 15) % 4);
        large.gaussians.push_back(gaussianAt({x, y, i % 11 == 0 ? 1.0f : -depth}, {0.2f, 0.7f, 0.4f},
            i % 7 == 0 ? 0.0f : 0.8f, {0.037f, 0.051f, 0.023f}));
    }
    small.maxReferences = 100000;
    if (auto result = renderCase(device, surface, *renderer.value(), "multilevel-16385", large, analyticCamera, small); !result) return result.error();
    auto overflow = fixtureSettings;
    overflow.maxReferences = 10;
    if (auto result = renderCase(device, surface, *renderer.value(), "capacity-overflow", scene.value(), fixture.value().camera, overflow, true); !result) return result.error();

    // Reuse the first prepared frame and leave its genuine GPU-presented fixture on the visible canvas.
    auto repeat = capture(device, surface, *fixtureFrame.value());
    if (!repeat) return repeat.error();
    if (first.value().stages != repeat.value().stages || first.value().linear != repeat.value().linear || first.value().surface != repeat.value().surface)
        return validation("Repeated full GPU frame was not byte-identical");
    reportFrame("fixture-repeat", *fixtureFrame.value(), fixtureResult.value());
    publishResult(device.capabilities().adapterDescription.c_str());
    visibleDevice = std::move(deviceResult).value();
    visibleSurface = std::move(surfaceResult).value();
    return {};
}

} // namespace

int main() {
    if (auto status = run(); !status) { publishError(status.error().message.c_str()); return 1; }
    return 0;
}
