#include <hrender/Engine.hpp>
#include <hrender/assets/GaussianFixture.hpp>
#include <hrender/assets/GaussianPly.hpp>
#include <hrender/core/Timing.hpp>
#include <hrender/platform/Browser.hpp>

#include "../common/SampleBackend.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>

using namespace hrender;
using namespace hrender::gaussian;

namespace {

std::unique_ptr<Engine> visibleEngine;
std::vector<Error> notifications;
#ifdef __EMSCRIPTEN__
uint64_t lossRequest = 0;
size_t lossNotificationStart = 0;

EM_JS(void, mark, (const char* name), {
    window.hrenderMarkers.push({name: UTF8ToString(name), callIndex: (window.hrenderGpuCalls || []).length});
});

EM_JS(void, publishError, (const char* message), {
    const text = UTF8ToString(message);
    window.hrenderResult = {status: 'error', message: text};
    document.getElementById('status').textContent = text;
    console.error(text);
});

EM_JS(void, publishCase, (const char* name, uint32_t frame, uint32_t generation, uint32_t sceneRev, uint32_t cameraRev,
    uint32_t width, uint32_t height, uint32_t input, int visible, int references, int flags, uint32_t capacity,
    double assetBytes, double bufferBytes, double textureBytes, double prepareMs, double encodingMs, double submitMs,
    double completionMs, double sortMs, double rasterMs, double diagnosticMs, int records, int total, int truncated), {
    const item = {name: UTF8ToString(name), frame, generation, sceneRev, cameraRev, width, height, input,
        visible: visible < 0 ? null : visible, references: references < 0 ? null : references, gpuStatusFlags: flags < 0 ? null : flags, capacity,
        assetBytes, bufferBytes, textureBytes, prepareMs, encodingMs, submitMs, completionMs, sortMs, rasterMs,
        diagnosticMs, gpuTimeMs: null, records: records < 0 ? null : records, total: total < 0 ? null : total,
        truncated: truncated < 0 ? null : !!truncated, status: 'pass'};
    window.hrenderCases.push(item);
    const row = document.createElement('tr');
    for (const value of [item.name, frame || '-', generation || '-', visible < 0 ? 'N/A' : visible + ' / ' + references,
        records < 0 ? '-' : records + ' / ' + total, 'PASS']) {
        const cell = document.createElement('td');
        cell.textContent = value;
        row.appendChild(cell);
    }
    document.getElementById('results').appendChild(row);
});

EM_JS(void, publishResult, (const char* adapter), {
    window.hrenderResult = {status: 'pass', backend: 'WebGPU', adapter: UTF8ToString(adapter), cases: window.hrenderCases, markers: window.hrenderMarkers};
    document.getElementById('status').textContent = 'PASS | ' + window.hrenderCases.length + ' lifecycle and capture checks | ' + UTF8ToString(adapter);
});

EM_JS(void, publishLoss, (int callbacks), {
    window.hrenderDeviceLoss = {status:'pass', callbacks, cancelledCapture:true, rejectedRender:true, disposed:true};
});

#else
void mark(const char*) {}
void publishError(const char* message) { std::cerr << message << '\n'; }
void publishCase(const char* name, uint32_t frame, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                 int, int, int, uint32_t, double, double, double, double, double, double, double, double, double,
                 double, int records, int, int) {
    std::cout << name << " passed, frame=" << frame << " records=" << records << '\n';
}
void publishResult(const char* adapter) { std::cout << "PASS on " << adapter << '\n'; }
#endif

Error validation(std::string message) { return {ErrorCode::Validation, std::move(message)}; }
template<class T> bool rejected(const Result<T>& result, ErrorCode code) { return !result && result.error().code == code; }

void report(const char* name, const FrameStatistics* frame = nullptr, const DebugCaptureResult* capture = nullptr) {
    const FrameStatistics empty{};
    const auto& stats = frame ? *frame : empty;
    publishCase(name, static_cast<uint32_t>(stats.frameId), static_cast<uint32_t>(stats.resourceGeneration),
        static_cast<uint32_t>(stats.sceneRevision), static_cast<uint32_t>(stats.cameraRevision), stats.extent.width, stats.extent.height,
        stats.inputGaussians, stats.visibleGaussians ? int(*stats.visibleGaussians) : -1, stats.referenceCount ? int(*stats.referenceCount) : -1,
        stats.gpuStatusFlags ? int(*stats.gpuStatusFlags) : -1,
        stats.referenceCapacity, double(stats.sceneAssetBytes), double(stats.allocatedBufferBytes), double(stats.allocatedTextureBytes),
        stats.prepareWallMs, stats.encodingMs, stats.submitCpuMs, stats.submitToCompletionMs.value_or(-1), stats.stages.sortMs,
        stats.stages.rasterMs, stats.diagnosticsEncodingMs, capture ? int(capture->recordCount) : -1,
        capture ? int(capture->totalRecords) : -1, capture ? int(capture->truncated) : -1);
}

Result<std::unique_ptr<Engine>> createEngine(const SceneSnapshot& scene, const Camera& camera, ReferenceSettings settings) {
    auto device = rhi::createDevice(samples::backend);
    if (!device) return device.error();
    auto surface = samples::createSurface(*device.value(), settings.extent);
    if (!surface) return surface.error();
    EngineOptions options;
    options.settings = settings;
    options.maxFramesInFlight = 2;
    options.maxPendingCaptures = 2;
    options.maxCaptureRecords = 128;
    options.maxCaptureBytes = 4096;
    options.maxFrameHistory = 8;
    options.onError = [](const Error& error) { notifications.push_back(error); };
    auto engine = Engine::create(std::move(device).value(), std::move(surface).value(), std::move(options));
    if (!engine) return engine.error();
    if (auto status = engine.value()->setScene(scene); !status) return status.error();
    if (auto status = engine.value()->setCamera(camera); !status) return status.error();
    if (auto status = engine.value()->prepare(); !status) return status.error();
    return std::move(engine).value();
}

Result<FrameStatistics> waitFrame(Engine& engine, uint64_t id) {
    const auto start = MonotonicClock::now();
    while (elapsedMilliseconds(start) < 20'000) {
        if (auto result = engine.poll(); !result) return result.error();
        auto stats = engine.frameStatistics(id);
        if (stats && stats->complete) {
            if (stats->error) return *stats->error;
            if (!stats->submitToCompletionMs || *stats->submitToCompletionMs < 0 || stats->gpuTimeMs)
                return validation("Invalid frame timing semantics");
            return *stats;
        }
        samples::sleep(5);
    }
    return validation("Frame completion timed out");
}

Result<DebugCaptureResult> waitCapture(Engine& engine, uint64_t id) {
    const auto start = MonotonicClock::now();
    while (elapsedMilliseconds(start) < 20'000) {
        if (auto status = engine.poll(); !status) return status.error();
        auto result = engine.takeDebugCapture(id);
        if (!result) return result.error();
        if (result.value()) return std::move(*result.value());
        samples::sleep(5);
    }
    return validation("Capture completion timed out");
}

uint32_t logicalCount(DebugPass pass, const ReferenceFrame& cpu) {
    switch (pass) {
    case DebugPass::Statistics: return 0;
    case DebugPass::Projection: return static_cast<uint32_t>(cpu.projected.size());
    case DebugPass::TileCount: return static_cast<uint32_t>(cpu.tileCounts.size());
    case DebugPass::Scan: return static_cast<uint32_t>(cpu.offsets.size());
    case DebugPass::Emit: return static_cast<uint32_t>(cpu.emitted.size());
    case DebugPass::Sort: return static_cast<uint32_t>(cpu.sorted.size());
    case DebugPass::TileRange: return static_cast<uint32_t>(cpu.ranges.size());
    case DebugPass::Raster: return static_cast<uint32_t>(cpu.image.pixels.size());
    }
    return 0;
}

// Validate the selected fields on every recorded result against the independent CPU reference.
Result<void> verifyCapture(const DebugCaptureResult& result, uint64_t frameId, const DebugCaptureRequest& request,
    const ReferenceFrame& cpu) {
    const uint32_t visible = static_cast<uint32_t>(std::ranges::count_if(cpu.projected, [](const auto& item) { return item.visible; }));
    const uint32_t total = logicalCount(request.pass, cpu);
    const uint32_t captured = std::min(request.maxRecords, total);
    if (result.error || result.frameId != frameId || result.pass != request.pass || result.totalRecords != total || result.recordCount != captured ||
        result.truncated != (captured < total) || result.fields.size() != request.fields.size() || !result.statistics)
        return validation("Capture result metadata differs for " + std::string(debugPassName(request.pass)));
    const auto& frame = *result.statistics;
    if (!frame.complete || frame.error || frame.visibleGaussians != visible || frame.referenceCount != cpu.sorted.size() ||
        frame.gpuStatusFlags != 0u || frame.logicalReferenceBytes != uint64_t{cpu.sorted.size()} * 16 ||
        frame.extent.width != cpu.image.extent.width || frame.extent.height != cpu.image.extent.height || !frame.submitToCompletionMs || frame.gpuTimeMs)
        return validation("GPU frame statistics differ from CPU reference");
    for (size_t j = 0; j < result.fields.size(); ++j) {
        const auto& field = result.fields[j];
        if (field.field != request.fields[j]) return validation("Capture field selection/order differs");
        for (uint32_t i = 0; i < captured; ++i) {
            std::optional<float> f;
            std::optional<uint32_t> u;
            switch (request.pass) {
            case DebugPass::Projection:
                if (field.field == DebugField::CenterX) f = cpu.projected[i].center.x;
                if (field.field == DebugField::CenterY) f = cpu.projected[i].center.y;
                if (field.field == DebugField::Visible) u = cpu.projected[i].visible ? 1u : 0u;
                break;
            case DebugPass::TileCount: u = cpu.tileCounts[i]; break;
            case DebugPass::Scan: u = cpu.offsets[i]; break;
            case DebugPass::Emit:
            case DebugPass::Sort: {
                const auto ref = request.pass == DebugPass::Emit ? cpu.emitted[i] : cpu.sorted[i];
                if (field.field == DebugField::TileId) u = ref.tileId;
                if (field.field == DebugField::DepthKey) u = ref.depthKey;
                if (field.field == DebugField::GaussianId) u = ref.gaussianId;
                break;
            }
            case DebugPass::TileRange:
                if (field.field == DebugField::Begin) u = cpu.ranges[i].begin;
                if (field.field == DebugField::End) u = cpu.ranges[i].end;
                break;
            case DebugPass::Raster:
                if (field.field == DebugField::Red) f = cpu.image.pixels[i].linearColor.x;
                if (field.field == DebugField::Green) f = cpu.image.pixels[i].linearColor.y;
                if (field.field == DebugField::Blue) f = cpu.image.pixels[i].linearColor.z;
                if (field.field == DebugField::Transmittance) f = cpu.image.pixels[i].transmittance;
                break;
            case DebugPass::Statistics: break;
            }
            if (f) {
                const auto* values = std::get_if<std::vector<float>>(&field.values);
                if (!values || values->size() != captured || !std::isfinite((*values)[i]) || std::abs((*values)[i] - *f) > 5e-4f)
                    return validation("Float capture field differs: " + std::string(debugFieldName(field.field)));
            } else if (u) {
                const auto* values = std::get_if<std::vector<uint32_t>>(&field.values);
                if (!values || values->size() != captured) return validation("Capture field integer layout differs");
                const uint32_t actual = (*values)[i];
                const uint32_t delta = actual > *u ? actual - *u : *u - actual;
                if (delta > (field.field == DebugField::DepthKey ? 8u : 0u))
                    return validation("Integer capture field differs: " + std::string(debugFieldName(field.field)));
            } else return validation("Unexpected test field");
        }
    }
    return {};
}

Result<DebugCaptureResult> submitCapture(Engine& engine, const DebugCaptureRequest& request, const ReferenceFrame& cpu) {
    auto id = engine.requestDebugCapture(request);
    if (!id) return id.error();
    auto frame = engine.renderFrame();
    if (!frame) return frame.error();
    auto pending = engine.takeDebugCapture(id.value());
    if (!pending || pending.value()) return validation("Capture completed synchronously or was lost before polling");
    auto capture = waitCapture(engine, id.value());
    if (!capture) return capture.error();
    if (auto verified = verifyCapture(capture.value(), frame.value(), request, cpu); !verified) return verified.error();
    return std::move(capture).value();
}

Result<void> run() {
    auto fixture = assets::makeGaussianFixture();
    if (!fixture) return fixture.error();
    auto scene = fixture.value().scene.snapshot();
    if (!scene) return scene.error();
    ReferenceSettings settings;
    settings.extent = fixture.value().extent;
    settings.background = fixture.value().background;
    const Camera originalCamera = fixture.value().camera;
    auto cpu = renderReference(scene.value(), originalCamera, settings);
    if (!cpu) return cpu.error();
    auto engine = createEngine(scene.value(), originalCamera, settings);
    if (!engine) return engine.error();
    auto& app = *engine.value();

    mark("normal-begin");
    auto normal1 = app.renderFrame();
    if (!normal1) return normal1.error();
    auto normal2 = app.renderFrame();
    if (!normal2) return normal2.error();
#ifdef __EMSCRIPTEN__
    if (app.framesInFlight() != 2 || !rejected(app.renderFrame(), ErrorCode::Busy)) return validation("Frame backpressure failed");
#else
    // Native polling can observe completion before the next frame is encoded.
    auto next = app.renderFrame();
    if ((!next && next.error().code != ErrorCode::Busy) || app.framesInFlight() > 2)
        return validation("Frame backpressure failed");
#endif
    auto normalStats1 = waitFrame(app, normal1.value());
    if (!normalStats1) return normalStats1.error();
    auto normalStats2 = waitFrame(app, normal2.value());
    if (!normalStats2) return normalStats2.error();
    if (normalStats1.value().resourceGeneration != normalStats2.value().resourceGeneration || normalStats1.value().visibleGaussians ||
        normalStats2.value().referenceCount || normalStats2.value().gpuStatusFlags || normalStats2.value().diagnosticsEncodingMs != 0 ||
        normalStats2.value().inputGaussians != 18 || normalStats2.value().sceneAssetBytes != 18 * 64 || !normalStats2.value().allocatedBufferBytes ||
        normalStats2.value().allocatedTextureBytes != uint64_t{settings.extent.width} * settings.extent.height * 16)
        return validation("Normal frame statistics or resource reuse failed");
    report("normal-frame-1", &normalStats1.value());
    report("normal-frame-2", &normalStats2.value());
    report("frame-backpressure");
    mark("normal-end");

    const DebugCaptureRequest sortRequest{DebugPass::Sort, {DebugField::TileId, DebugField::DepthKey, DebugField::GaussianId}, 8};
    const DebugCaptureRequest projectionRequest{DebugPass::Projection, {DebugField::CenterX, DebugField::CenterY, DebugField::Visible}, 5};
    if (!rejected(app.requestDebugCapture({DebugPass::Sort, {DebugField::Red}, 8}), ErrorCode::InvalidArgument) ||
        !rejected(app.requestDebugCapture({DebugPass::Sort, {DebugField::TileId, DebugField::TileId}, 8}), ErrorCode::InvalidArgument) ||
        !rejected(app.requestDebugCapture({DebugPass::Sort, {DebugField::TileId}, 129}), ErrorCode::CapacityExceeded) ||
        !rejected(app.requestDebugCapture({DebugPass::Projection, {DebugField::CenterX}, 128}), ErrorCode::CapacityExceeded))
        return validation("Debug request budget/field validation failed");
    report("capture-validation");
    auto sortId = app.requestDebugCapture(sortRequest);
    if (!sortId) return sortId.error();
    auto projectionId = app.requestDebugCapture(projectionRequest);
    if (!projectionId) return projectionId.error();
    if (!rejected(app.requestFrameStatistics(), ErrorCode::Busy)) return validation("Capture queue accepted excess requests");
    report("capture-backpressure");
    auto oldFrame = app.renderFrame();
    if (!oldFrame) return oldFrame.error();
    auto notReady = app.takeDebugCapture(sortId.value());
    if (!notReady || notReady.value()) return validation("First capture did not remain asynchronous");

    mark("camera-update-begin");
    Camera moved = originalCamera;
    moved.position.x = 0.2f;
    if (auto status = app.setCamera(moved); !status) return status.error();
    auto movedFrame = app.renderFrame();
    if (!movedFrame) return movedFrame.error();
    auto cpuMoved = renderReference(scene.value(), moved, settings);
    if (!cpuMoved) return cpuMoved.error();
    auto oldCapture = waitCapture(app, sortId.value());
    if (!oldCapture) return oldCapture.error();
    if (auto status = verifyCapture(oldCapture.value(), oldFrame.value(), sortRequest, cpu.value()); !status) return status.error();
    auto movedCapture = waitCapture(app, projectionId.value());
    if (!movedCapture) return movedCapture.error();
    if (auto status = verifyCapture(movedCapture.value(), movedFrame.value(), projectionRequest, cpuMoved.value()); !status) return status.error();
    if (movedCapture.value().statistics->resourceGeneration != oldCapture.value().statistics->resourceGeneration ||
        movedCapture.value().statistics->sceneRevision != oldCapture.value().statistics->sceneRevision ||
        movedCapture.value().statistics->cameraRevision != oldCapture.value().statistics->cameraRevision + 1)
        return validation("Camera update recreated resources or changed scene revision");
    report("sort-old-frame", &*oldCapture.value().statistics, &oldCapture.value());
    report("camera-projection", &*movedCapture.value().statistics, &movedCapture.value());
    mark("camera-update-end");

    const DebugCaptureRequest rasterRequest{DebugPass::Raster, {DebugField::Red, DebugField::Green, DebugField::Blue, DebugField::Transmittance}, 7};
    auto rasterId = app.requestDebugCapture(rasterRequest);
    if (!rasterId) return rasterId.error();
    auto beforeResize = app.renderFrame();
    if (!beforeResize) return beforeResize.error();
    if (!rejected(app.resize({app.capabilities().maxTextureDimension2D + 1, 1}), ErrorCode::CapacityExceeded) ||
        app.extent().width != settings.extent.width || app.extent().height != settings.extent.height)
        return validation("Invalid resize mutated the configured extent");
    mark("resize-begin");
    auto irregular = settings;
    irregular.extent = {101, 73};
    if (auto status = app.resize(irregular.extent); !status) return status.error();
    auto rasterOld = waitCapture(app, rasterId.value());
    if (!rasterOld) return rasterOld.error();
    if (auto status = verifyCapture(rasterOld.value(), beforeResize.value(), rasterRequest, cpuMoved.value()); !status) return status.error();
    report("capture-before-resize", &*rasterOld.value().statistics, &rasterOld.value());
    auto cpuResized = renderReference(scene.value(), moved, irregular);
    if (!cpuResized) return cpuResized.error();
    auto statsId = app.requestFrameStatistics();
    if (!statsId) return statsId.error();
    auto resizedFrame = app.renderFrame();
    if (!resizedFrame) return resizedFrame.error();
    auto resized = waitCapture(app, statsId.value());
    if (!resized) return resized.error();
    const DebugCaptureRequest statsRequest{DebugPass::Statistics, {}, 0};
    if (auto status = verifyCapture(resized.value(), resizedFrame.value(), statsRequest, cpuResized.value()); !status) return status.error();
    if (resized.value().statistics->resourceGeneration != rasterOld.value().statistics->resourceGeneration + 1 ||
        resized.value().statistics->sceneAssetBytes != rasterOld.value().statistics->sceneAssetBytes ||
        resized.value().statistics->allocatedTextureBytes != uint64_t{101 * 73 * 16}) return validation("Resize resource generation/texture differs");
    report("resize-statistics", &*resized.value().statistics, &resized.value());
    mark("resize-end");

    const std::array requests{
        DebugCaptureRequest{DebugPass::TileCount, {DebugField::Count}, 7},
        DebugCaptureRequest{DebugPass::Scan, {DebugField::Offset}, 8},
        DebugCaptureRequest{DebugPass::Emit, {DebugField::TileId, DebugField::DepthKey, DebugField::GaussianId}, 9},
        DebugCaptureRequest{DebugPass::TileRange, {DebugField::Begin, DebugField::End}, 7}, rasterRequest,
    };
    for (const auto& request : requests) {
        auto capture = submitCapture(app, request, cpuResized.value());
        if (!capture) return capture.error();
        const auto label = std::string(debugPassName(request.pass));
        report(label.c_str(), &*capture.value().statistics, &capture.value());
    }
    auto cancel = app.requestDebugCapture(sortRequest);
    if (!cancel) return cancel.error();
    if (auto result = app.cancelDebugCapture(cancel.value()); !result) return result.error();
    auto cancelled = app.takeDebugCapture(cancel.value());
    if (!cancelled || !cancelled.value() || !cancelled.value()->error || cancelled.value()->error->code != ErrorCode::Cancelled ||
        cancelled.value()->frameId != 0) return validation("Queued cancellation differs");
    report("queued-cancellation");

    mark("scene-replace-begin");
    DebugCaptureRequest oldRequest{DebugPass::Emit, {DebugField::TileId, DebugField::GaussianId}, 3};
    auto previousId = app.requestDebugCapture(oldRequest);
    if (!previousId) return previousId.error();
    auto previousFrame = app.renderFrame();
    if (!previousFrame) return previousFrame.error();
    if (auto status = app.setScene(SceneSnapshot{}); !status) return status.error();
    auto emptyReference = renderReference({}, moved, irregular);
    if (!emptyReference) return emptyReference.error();
    auto emptyId = app.requestDebugCapture(sortRequest);
    if (!emptyId) return emptyId.error();
    auto emptyFrame = app.renderFrame();
    if (!emptyFrame) return emptyFrame.error();
    auto previous = waitCapture(app, previousId.value());
    if (!previous) return previous.error();
    if (auto status = verifyCapture(previous.value(), previousFrame.value(), oldRequest, cpuResized.value()); !status) return status.error();
    auto empty = waitCapture(app, emptyId.value());
    if (!empty) return empty.error();
    if (auto status = verifyCapture(empty.value(), emptyFrame.value(), sortRequest, emptyReference.value()); !status) return status.error();
    if (empty.value().statistics->sceneRevision != previous.value().statistics->sceneRevision + 1 ||
        empty.value().statistics->resourceGeneration != previous.value().statistics->resourceGeneration + 1 || empty.value().recordCount)
        return validation("Scene replacement did not create an independent resource generation");
    report("old-scene-capture", &*previous.value().statistics, &previous.value());
    report("new-empty-scene", &*empty.value().statistics, &empty.value());
    mark("scene-replace-end");

    // A non-background single pixel proves raster capture samples the GPU texture, including T.
    auto singleSettings = settings;
    singleSettings.extent = {1, 1};
    math::Mat3 covariance(0.1f);
    SceneSnapshot singleScene{{{{0, 0, -2}, covariance, {0.9f, 0.2f, 0.1f}, 0.5f}}};
    if (auto status = app.resize(singleSettings.extent); !status) return status.error();
    if (auto status = app.setScene(singleScene); !status) return status.error();
    if (auto status = app.setCamera(originalCamera); !status) return status.error();
    auto singleCpu = renderReference(singleScene, originalCamera, singleSettings);
    if (!singleCpu) return singleCpu.error();
    if (singleCpu.value().image.pixels[0].transmittance >= 1.0f) return validation("Analytic raster test has no visible contribution");
    auto singleCapture = submitCapture(app, rasterRequest, singleCpu.value());
    if (!singleCapture) return singleCapture.error();
    report("raster-nonbackground", &*singleCapture.value().statistics, &singleCapture.value());

    mark("suspend-begin");
    if (auto status = app.resize({0, 0}); !status) return status.error();
    if (!rejected(app.renderFrame(), ErrorCode::InvalidState) || app.extent().width || app.extent().height) return validation("Zero resize did not suspend frame submission");
    mark("suspend-end");
    if (auto status = app.resize(settings.extent); !status) return status.error();
    if (auto status = app.setScene(scene.value()); !status) return status.error();
    if (auto status = app.setCamera(originalCamera); !status) return status.error();
    auto restored = submitCapture(app, sortRequest, cpu.value());
    if (!restored) return restored.error();
    report("resume", &*restored.value().statistics, &restored.value());
    if (app.frameStatistics(normal1.value())) return validation("Frame history was not bounded");
    report("history-capacity");

    auto disposeId = app.requestDebugCapture(rasterRequest);
    if (!disposeId) return disposeId.error();
    auto disposeFrame = app.renderFrame();
    if (!disposeFrame) return disposeFrame.error();
    mark("dispose-begin");
    if (auto status = app.dispose(); !status) return status.error();
    auto disposed = app.takeDebugCapture(disposeId.value());
    if (!disposed || !disposed.value() || !disposed.value()->error || disposed.value()->error->code != ErrorCode::Cancelled ||
        disposed.value()->frameId != disposeFrame.value() || !app.isDisposed() || app.framesInFlight() ||
        !rejected(app.renderFrame(), ErrorCode::InvalidState)) return validation("Dispose did not drain frame and cancel active capture");
    if (auto status = app.dispose(); !status) return status.error();
    report("dispose-active-capture");
    mark("dispose-end");

    auto overflowSettings = settings;
    overflowSettings.maxReferences = 10;
    auto overflowEngine = createEngine(scene.value(), originalCamera, overflowSettings);
    if (!overflowEngine) return overflowEngine.error();
    auto overflowId = overflowEngine.value()->requestDebugCapture(sortRequest);
    if (!overflowId) return overflowId.error();
    auto overflowFrame = overflowEngine.value()->renderFrame();
    if (!overflowFrame) return overflowFrame.error();
    auto overflowResult = waitCapture(*overflowEngine.value(), overflowId.value());
    if (!overflowResult) return overflowResult.error();
    const auto& overflowCapture = overflowResult.value();
    if (!overflowCapture.error || overflowCapture.error->code != ErrorCode::CapacityExceeded || !overflowCapture.statistics ||
        overflowCapture.frameId != overflowFrame.value() || overflowCapture.recordCount || overflowCapture.totalRecords != 10 ||
        !overflowCapture.truncated || overflowCapture.statistics->gpuStatusFlags != compute::scanCapacityExceeded ||
        overflowCapture.statistics->visibleGaussians != 13 || overflowCapture.statistics->referenceCount != 10 ||
        overflowCapture.statistics->logicalReferenceBytes || notifications.size() != 1 || notifications.back().code != ErrorCode::CapacityExceeded)
        return validation("GPU capacity error statistics or callback differs");
    report("gpu-capacity-error", &*overflowCapture.statistics, &overflowCapture);
    if (auto status = overflowEngine.value()->dispose(); !status) return status.error();

    auto recreated = createEngine(scene.value(), originalCamera, settings);
    if (!recreated) return recreated.error();
    auto finalFrame = recreated.value()->renderFrame();
    if (!finalFrame) return finalFrame.error();
    auto finalStats = waitFrame(*recreated.value(), finalFrame.value());
    if (!finalStats) return finalStats.error();
    if (notifications.size() != 1) return validation("Unexpected Engine error callback during normal tests");
    report("reinitialize", &finalStats.value());
    visibleEngine = std::move(recreated).value();
    publishResult(visibleEngine->capabilities().adapterDescription.c_str());
    return {};
}

#ifndef __EMSCRIPTEN__
Result<void> checkPlyColors() {
    const std::array names{"x", "y", "z", "scale_0", "scale_1", "scale_2", "rot_0", "rot_1",
        "rot_2", "rot_3", "opacity", "f_dc_0", "f_dc_1", "f_dc_2"};
    ReferenceSettings settings;
    settings.extent = {64, 64};
    settings.maxReferences = 256;
    Camera camera;
    camera.verticalFovRadians = 1.0f;
    for (uint32_t degree = 0; degree <= 3; ++degree) {
        const uint32_t stride = 3 * (degree + 1) * (degree + 1);
        std::string header = "ply\nformat binary_little_endian 1.0\nelement vertex 1\n";
        for (auto name : names) header += std::string("property float ") + name + '\n';
        std::vector<float> vertex{0, 0, -3, -2, -2, -2, 1, 0, 0, 0,
            std::numeric_limits<float>::infinity(), 0, 0, 0};
        for (uint32_t i = 0; i < stride - 3; ++i) {
            header += "property float f_rest_" + std::to_string(i) + '\n';
            vertex.push_back(i == 2 ? 1.0f : 0.0f);
        }
        header += "end_header\n";
        const auto prefix = std::as_bytes(std::span(header));
        std::vector<std::byte> bytes(prefix.begin(), prefix.end());
        const auto payload = std::as_bytes(std::span(vertex));
        bytes.insert(bytes.end(), payload.begin(), payload.end());
        auto ply = assets::loadGaussianPly(bytes);
        if (!ply) return ply.error();
        if (ply.value().scene.shStride != stride || ply.value().scene.gaussians.size() != 1)
            return validation("Unexpected PLY layout");
        auto engine = createEngine(ply.value().scene, camera, settings);
        if (!engine) return engine.error();
        for (float x : {-0.5f, 0.5f}) {
            camera.position.x = x;
            if (auto changed = engine.value()->setCamera(camera); !changed) return changed.error();
            auto id = engine.value()->requestDebugCapture({DebugPass::Projection,
                {DebugField::Red, DebugField::Depth, DebugField::Visible}, 1});
            if (!id) return id.error();
            if (auto frame = engine.value()->renderFrame(); !frame) return frame.error();
            auto capture = waitCapture(*engine.value(), id.value());
            if (!capture) return capture.error();
            if (capture.value().error) return *capture.value().error;
            const auto& fields = capture.value().fields;
            const float srgb = degree == 0 ? 0.5f : 0.5f + 0.4886025119f * x / std::hypot(x, 3.0f);
            const float expected = std::pow((srgb + 0.055f) / 1.055f, 2.4f);
            if (fields.size() != 3 || capture.value().recordCount != 1 ||
                std::abs(std::get<std::vector<float>>(fields[0].values)[0] - expected) >= 0.0001f ||
                std::abs(std::get<std::vector<float>>(fields[1].values)[0] - 3.0f) >= 0.0001f ||
                std::get<std::vector<uint32_t>>(fields[2].values)[0] != 1u)
                return validation("Vulkan PLY color or depth differs from the WebGPU analytic fixture");
        }
        if (auto result = engine.value()->dispose(); !result) return result.error();
        std::cout << "PLY SH" << degree << " passed\n";
    }
    return {};
}
#endif

} // namespace

#ifdef __EMSCRIPTEN__
extern "C" EMSCRIPTEN_KEEPALIVE int hrender_queue_loss_capture() {
    if (!visibleEngine) return 1;
    auto id = visibleEngine->requestFrameStatistics();
    if (!id) return 1;
    lossRequest = id.value();
    lossNotificationStart = notifications.size();
    return 0;
}

extern "C" EMSCRIPTEN_KEEPALIVE int hrender_verify_device_loss() {
    if (!visibleEngine || !lossRequest) return 1;
    auto polled = visibleEngine->poll();
    if (!rejected(polled, ErrorCode::DeviceLost) || !rejected(visibleEngine->renderFrame(), ErrorCode::DeviceLost) ||
        !rejected(visibleEngine->poll(), ErrorCode::DeviceLost)) return 1;
    auto captured = visibleEngine->takeDebugCapture(lossRequest);
    if (!captured || !captured.value() || !captured.value()->error || captured.value()->error->code != ErrorCode::DeviceLost ||
        notifications.size() != lossNotificationStart + 1 || notifications.back().code != ErrorCode::DeviceLost) return 1;
    if (auto result = visibleEngine->dispose(); !result) return 1;
    publishLoss(1);
    return 0;
}

#endif
int main() {
    if (auto result = run(); !result) { publishError(result.error().message.c_str()); return 1; }
#ifndef __EMSCRIPTEN__
    if (auto result = checkPlyColors(); !result) { publishError(result.error().message.c_str()); return 1; }
#endif
    return 0;
}
