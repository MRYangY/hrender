#include <hrender/Engine.hpp>
#include <hrender/core/Timing.hpp>
#include "../diagnostics/GpuCapture.hpp"

#include <algorithm>
#include <deque>
#include <limits>

namespace hrender {
namespace {

using diagnostics::detail::CapturePipelines;
using diagnostics::detail::CaptureWork;

Error busyError() { return {ErrorCode::Busy, "Engine operation or submission capacity is busy"}; }
Error disposedError() { return {ErrorCode::InvalidState, "Engine is disposed"}; }
Error cancelledError() { return {ErrorCode::Cancelled, "Debug capture was cancelled"}; }

struct BusyGuard {
    bool& busy;
    explicit BusyGuard(bool& value) : busy(value) { busy = true; }
    ~BusyGuard() { busy = false; }
};

struct Flight {
    std::unique_ptr<rhi::SubmissionToken> token;
    std::shared_ptr<FrameStatistics> statistics;
};

struct CaptureSlot {
    uint64_t id;
    DebugCaptureRequest request;
    std::shared_ptr<FrameStatistics> frame;
    std::shared_ptr<CaptureWork> work;
    std::unique_ptr<rhi::ReadbackTicket> ticket;
    std::optional<std::vector<std::byte>> bytes;
    std::optional<DebugCaptureResult> result;
};

} // namespace

struct Engine::State {
    EngineOptions options;
    rhi::Capabilities caps;
    std::unique_ptr<rhi::Device> device;
    std::shared_ptr<rhi::Surface> surface;
    std::unique_ptr<gaussian::GpuGaussianRenderer> renderer;
    std::shared_ptr<CapturePipelines> diagnostics;
    SceneSnapshot scene;
    Camera camera;
    std::shared_ptr<const gaussian::GpuSceneInput> sceneInput;
    std::shared_ptr<gaussian::GpuGaussianFrame> prepared;
    uint64_t sceneRevision = 0;
    uint64_t cameraRevision = 0;
    uint64_t resourceGeneration = 0;
    uint64_t nextFrame = 1;
    uint64_t nextRequest = 1;
    bool sceneDirty = true;
    bool cameraDirty = true;
    bool frameDirty = true;
    bool suspended = false;
    bool disposed = false;
    bool busy = false;
    std::optional<Error> terminal;
    std::deque<Flight> flights;
    std::deque<std::shared_ptr<FrameStatistics>> history;
    std::vector<std::unique_ptr<CaptureSlot>> captures;

    Result<void> usable() const {
        if (disposed) return disposedError();
        if (terminal) return *terminal;
        return {};
    }

    void notify(const Error& error) const {
        if (options.onError) options.onError(error);
    }

    void finishCapture(CaptureSlot& slot, DebugCaptureResult result) {
        if (slot.ticket) slot.ticket->cancel();
        slot.ticket.reset();
        slot.bytes.reset();
        slot.work.reset();
        slot.result = std::move(result);
    }

    void failCapture(CaptureSlot& slot, const Error& error) {
        DebugCaptureResult result;
        result.requestId = slot.id;
        result.frameId = slot.frame ? slot.frame->frameId : 0;
        result.pass = slot.request.pass;
        result.error = error;
        if (slot.frame) result.statistics = *slot.frame;
        finishCapture(slot, std::move(result));
    }

    void finishFlight(Flight& flight, const std::optional<Error>& error = {}) {
        flight.statistics->complete = true;
        flight.statistics->submitToCompletionMs = flight.token->completionLatencyMs();
        if (error) flight.statistics->error = *error;
    }

    void loseDevice(const Error& error) {
        if (terminal) return;
        terminal = error;
        for (auto& flight : flights) finishFlight(flight, error);
        flights.clear();
        for (auto& capture : captures) if (!capture->result) failCapture(*capture, error);
        prepared.reset();
        sceneInput.reset();
        notify(error);
    }

    Error observeError(const Error& error) {
        if (error.code == ErrorCode::DeviceLost) loseDevice(error);
        return error;
    }

    Result<void> pollInternal() {
        if (disposed) return {};
        if (terminal) return *terminal;
        if (auto status = device->health(); !status) {
            loseDevice(status.error());
            return status.error();
        }
        for (auto it = flights.begin(); it != flights.end();) {
            auto completed = it->token->poll();
            if (!completed) {
                const auto error = completed.error();
                if (error.code == ErrorCode::DeviceLost) { loseDevice(error); return error; }
                finishFlight(*it, error);
                notify(error);
                it = flights.erase(it);
            } else if (completed.value()) {
                finishFlight(*it);
                it = flights.erase(it);
            } else ++it;
        }
        for (auto& capture : captures) {
            if (capture->result || !capture->frame) continue;
            if (capture->ticket && !capture->bytes) {
                auto data = capture->ticket->poll();
                if (!data) {
                    const auto error = data.error();
                    if (error.code == ErrorCode::DeviceLost) { loseDevice(error); return error; }
                    failCapture(*capture, error);
                    notify(error);
                    continue;
                }
                if (data.value()) {
                    capture->bytes = std::move(*data.value());
                    capture->ticket.reset();
                }
            }
            if (!capture->bytes || !capture->frame->complete) continue;
            if (capture->frame->error) {
                failCapture(*capture, *capture->frame->error);
                continue;
            }
            auto result = capture->work->decode(capture->id, capture->request, *capture->frame, *capture->bytes);
            if (!result) {
                failCapture(*capture, result.error());
                notify(result.error());
                continue;
            }
            const auto error = result.value().error;
            finishCapture(*capture, std::move(result).value());
            if (error) notify(*error);
        }
        return {};
    }

    Result<void> drain() {
        if (terminal) return *terminal;
        std::optional<Error> firstError;
        while (!flights.empty()) {
            auto& flight = flights.front();
            auto done = flight.token->wait();
            if (!done) {
                const auto error = done.error();
                if (error.code == ErrorCode::DeviceLost) { loseDevice(error); return error; }
                // A submission validation error is terminal for that frame, after its queue completion.
                finishFlight(flight, error);
                if (!firstError) firstError = error;
                notify(error);
            } else finishFlight(flight);
            flights.pop_front();
        }
        if (auto result = pollInternal(); !result) return result.error();
        if (firstError) return *firstError;
        return {};
    }

    Result<void> prepareResources() {
        if (suspended) return Error{ErrorCode::InvalidState, "Engine is suspended at zero extent"};
        if (sceneDirty || frameDirty || !prepared) {
            if (resourceGeneration == std::numeric_limits<uint64_t>::max())
                return Error{ErrorCode::CapacityExceeded, "Resource generation ID exhausted"};
            auto input = sceneInput;
            if (sceneDirty || !input) {
                auto uploaded = renderer->uploadScene(scene);
                if (!uploaded) return uploaded.error();
                input = std::move(uploaded).value();
            }
            auto frame = renderer->prepare(input, camera, options.settings, surface->format());
            if (!frame) return frame.error();
            sceneInput = std::move(input);
            prepared = std::shared_ptr<gaussian::GpuGaussianFrame>(std::move(frame).value());
            ++resourceGeneration;
            sceneDirty = false;
            frameDirty = false;
            cameraDirty = false;
        } else if (cameraDirty) {
            if (auto result = prepared->updateCamera(*device, camera); !result) return result.error();
            cameraDirty = false;
        }
        return {};
    }

    Result<uint64_t> queueCapture(DebugCaptureRequest request) {
        if (captures.size() >= options.maxPendingCaptures) return Error{ErrorCode::Busy, "Debug capture queue is full; take a completed result first"};
        if (nextRequest == std::numeric_limits<uint64_t>::max()) return Error{ErrorCode::CapacityExceeded, "Capture request ID exhausted"};
        auto normalized = diagnostics::detail::validateRequest(std::move(request), options.maxCaptureRecords, options.maxCaptureBytes);
        if (!normalized) return normalized.error();
        const auto id = nextRequest++;
        auto slot = std::make_unique<CaptureSlot>();
        slot->id = id;
        slot->request = std::move(normalized).value();
        captures.push_back(std::move(slot));
        return id;
    }
};

Engine::Engine(std::unique_ptr<State> state) : state_(std::move(state)) {}
Engine::~Engine() = default;

Result<std::unique_ptr<Engine>> Engine::create(std::unique_ptr<rhi::Device> device, std::unique_ptr<rhi::Surface> surface, EngineOptions options) {
    if (!device || !surface || !options.maxFramesInFlight || !options.maxPendingCaptures || !options.maxCaptureRecords ||
        options.maxCaptureBytes < 16 || options.maxCaptureBytes > SIZE_MAX || !options.maxFrameHistory)
        return Error{ErrorCode::InvalidArgument, "Invalid Engine device, surface or resource budgets"};
    if (auto status = device->health(); !status) return status.error();
    options.settings.extent = surface->extent();
    auto grid = gaussian::makeTileGrid(options.settings);
    if (!grid) return grid.error();
    auto renderer = gaussian::GpuGaussianRenderer::create(*device);
    if (!renderer) return renderer.error();
    auto diagnostics = diagnostics::detail::createCapturePipelines(*device);
    if (!diagnostics) return diagnostics.error();
    auto state = std::make_unique<State>();
    state->options = std::move(options);
    state->caps = device->capabilities();
    state->device = std::move(device);
    state->surface = std::shared_ptr<rhi::Surface>(std::move(surface));
    state->renderer = std::move(renderer).value();
    state->diagnostics = std::move(diagnostics).value();
    return std::unique_ptr<Engine>(new Engine(std::move(state)));
}

Result<void> Engine::setScene(SceneSnapshot scene) {
    if (state_->busy) return busyError();
    if (auto status = state_->usable(); !status) return status.error();
    if (scene.gaussians.size() >= std::numeric_limits<uint32_t>::max() ||
        state_->sceneRevision == std::numeric_limits<uint64_t>::max())
        return Error{ErrorCode::CapacityExceeded, "Scene count or revision exceeds capacity"};
    if (std::ranges::any_of(scene.gaussians, [](const auto& gaussian) { return !validWorldGaussian(gaussian); }))
        return Error{ErrorCode::InvalidArgument, "Scene contains invalid world Gaussian data"};
    state_->scene = std::move(scene);
    ++state_->sceneRevision;
    state_->sceneDirty = true;
    return {};
}

Result<void> Engine::setScene(const Scene& scene) {
    if (state_->busy) return busyError();
    if (auto status = state_->usable(); !status) return status.error();
    auto snapshot = scene.snapshot();
    if (!snapshot) return snapshot.error();
    return setScene(std::move(snapshot).value());
}

Result<void> Engine::setCamera(Camera camera) {
    if (state_->busy) return busyError();
    if (auto status = state_->usable(); !status) return status.error();
    auto matrices = makeCameraMatrices(camera, state_->suspended ? Extent2D{1, 1} : state_->options.settings.extent);
    if (!matrices) return matrices.error();
    if (state_->cameraRevision == std::numeric_limits<uint64_t>::max()) return Error{ErrorCode::CapacityExceeded, "Camera revision exhausted"};
    state_->camera = camera;
    ++state_->cameraRevision;
    state_->cameraDirty = true;
    return {};
}

Result<void> Engine::resize(Extent2D extent) {
    if (state_->busy) return busyError();
    if (auto status = state_->usable(); !status) return status.error();
    BusyGuard guard(state_->busy);
    const bool suspended = !extent.width || !extent.height;
    const auto previous = state_->options.settings.extent;
    if (previous.width == extent.width && previous.height == extent.height) return {};
    auto settings = state_->options.settings;
    settings.extent = extent;
    if (!suspended) {
        auto grid = gaussian::makeTileGrid(settings);
        if (!grid) return grid.error();
        if (extent.width > state_->caps.maxTextureDimension2D || extent.height > state_->caps.maxTextureDimension2D)
            return Error{ErrorCode::CapacityExceeded, "Resize exceeds device texture dimensions"};
    }
    if (auto done = state_->drain(); !done) return done.error();
    if (!suspended) {
        if (auto resized = state_->surface->resize(extent); !resized) {
            // A failed backend reconfiguration may have invalidated the old surface.
            const auto actual = state_->surface->extent();
            if (!actual.width || !actual.height) {
                state_->options.settings.extent = {};
                state_->suspended = true;
                state_->prepared.reset();
                state_->frameDirty = true;
            }
            return state_->observeError(resized.error());
        }
    }
    state_->options.settings = settings;
    state_->suspended = suspended;
    state_->prepared.reset();
    state_->frameDirty = true;
    return {};
}

Result<void> Engine::prepare() {
    if (state_->busy) return busyError();
    if (auto status = state_->usable(); !status) return status.error();
    BusyGuard guard(state_->busy);
    if (auto polled = state_->pollInternal(); !polled) return polled.error();
    auto prepared = state_->prepareResources();
    if (!prepared) return state_->observeError(prepared.error());
    return {};
}

Result<uint64_t> Engine::renderFrame() {
    if (state_->busy) return busyError();
    if (auto status = state_->usable(); !status) return status.error();
    BusyGuard guard(state_->busy);
    if (auto polled = state_->pollInternal(); !polled) return polled.error();
    if (state_->flights.size() >= state_->options.maxFramesInFlight) return busyError();
    if (state_->nextFrame == std::numeric_limits<uint64_t>::max()) return Error{ErrorCode::CapacityExceeded, "Frame ID exhausted"};
    auto statistics = std::make_shared<FrameStatistics>();
    if (auto prepared = measureCpu([&] { return state_->prepareResources(); }, &statistics->prepareWallMs); !prepared) return state_->observeError(prepared.error());

    const auto frame = state_->prepared;
    statistics->frameId = state_->nextFrame;
    statistics->resourceGeneration = state_->resourceGeneration;
    statistics->sceneRevision = state_->sceneRevision;
    statistics->cameraRevision = state_->cameraRevision;
    statistics->backend = state_->caps.backend;
    statistics->extent = state_->options.settings.extent;
    const auto& pre = frame->preprocess();
    statistics->inputGaussians = pre.gaussianCount();
    statistics->tileCount = pre.grid().columns * pre.grid().rows;
    statistics->referenceCapacity = pre.referenceCapacity();
    statistics->radixPasses = frame->radixPasses();
    statistics->sceneAssetBytes = state_->sceneInput->buffer().descriptor().size;
    statistics->allocatedBufferBytes = frame->allocatedBufferBytes();
    statistics->allocatedTextureBytes = frame->allocatedTextureBytes();
    statistics->referenceBufferBytes = pre.references().descriptor().size;

    CaptureSlot* slot = nullptr;
    std::shared_ptr<CaptureWork> work;
    for (const auto& pending : state_->captures) {
        if (!pending->frame && !pending->result) { slot = pending.get(); break; }
    }
    if (slot) {
        auto prepared = diagnostics::detail::prepareCapture(*state_->device, state_->diagnostics, *frame,
            slot->request, state_->options.maxCaptureBytes);
        if (!prepared) {
            if (prepared.error().code == ErrorCode::DeviceLost) return state_->observeError(prepared.error());
            state_->failCapture(*slot, prepared.error()); state_->notify(prepared.error()); slot = nullptr;
        }
        else work = std::move(prepared).value();
    }

    auto target = state_->surface->acquire();
    if (!target) return state_->observeError(target.error());
    const auto encodingStart = MonotonicClock::now();
    auto encoder = state_->device->createCommandEncoder();
    if (!encoder) { (void)state_->surface->discard(); return state_->observeError(encoder.error()); }
    auto record = [&]() -> Result<void> {
        if (auto result = frame->record(*encoder.value(), &statistics->stages); !result) return result.error();
        if (auto result = measureCpu([&] { return frame->recordPresent(*encoder.value(), *target.value()); }, &statistics->presentationEncodingMs); !result)
            return result.error();
        if (work) return measureCpu([&] { return work->record(*encoder.value()); }, &statistics->diagnosticsEncodingMs);
        return {};
    };
    if (auto recorded = record(); !recorded) { (void)state_->surface->discard(); return state_->observeError(recorded.error()); }
    auto commands = encoder.value()->finish();
    if (!commands) { (void)state_->surface->discard(); return state_->observeError(commands.error()); }
    statistics->encodingMs = elapsedMilliseconds(encodingStart);
    auto submitted = measureCpu([&] { return state_->device->submit(std::move(commands).value()); }, &statistics->submitCpuMs);
    if (!submitted) { (void)state_->surface->discard(); return state_->observeError(submitted.error()); }
    auto token = std::move(submitted).value();
    token->retainUntilComplete(frame);
    token->retainUntilComplete(state_->surface);
    if (work) token->retainUntilComplete(work);
    state_->flights.push_back({std::move(token), statistics});
    state_->history.push_back(statistics);
    while (state_->history.size() > state_->options.maxFrameHistory) state_->history.pop_front();
    ++state_->nextFrame;
    auto presented = state_->surface->present();
    if (!presented) {
        (void)state_->surface->discard();
        statistics->error = presented.error();
        if (presented.error().code == ErrorCode::DeviceLost) return state_->observeError(presented.error());
        state_->notify(presented.error());
    }
    if (slot && work) {
        slot->frame = statistics;
        slot->work = work;
        auto ticket = state_->device->beginReadBuffer(*work->staging, 0, work->staging->descriptor().size);
        if (!ticket) {
            if (ticket.error().code == ErrorCode::DeviceLost) return state_->observeError(ticket.error());
            state_->failCapture(*slot, ticket.error()); state_->notify(ticket.error());
        }
        else slot->ticket = std::move(ticket).value();
    }
    if (!presented) return presented.error();
    return statistics->frameId;
}

Result<void> Engine::poll() {
    if (state_->busy) return busyError();
    BusyGuard guard(state_->busy);
    return state_->pollInternal();
}

Result<void> Engine::dispose() {
    if (state_->busy) return busyError();
    if (state_->disposed) return {};
    BusyGuard guard(state_->busy);
    for (auto& capture : state_->captures) if (!capture->result) state_->failCapture(*capture, cancelledError());
    auto done = state_->drain();
    state_->prepared.reset();
    state_->sceneInput.reset();
    state_->diagnostics.reset();
    state_->renderer.reset();
    state_->surface.reset();
    state_->device.reset();
    state_->scene = {};
    state_->disposed = true;
    if (!done && done.error().code != ErrorCode::DeviceLost) return done.error();
    return {};
}

Result<uint64_t> Engine::requestDebugCapture(DebugCaptureRequest request) {
    if (state_->busy) return busyError();
    if (auto status = state_->usable(); !status) return status.error();
    return state_->queueCapture(std::move(request));
}

Result<uint64_t> Engine::requestFrameStatistics() {
    return requestDebugCapture({DebugPass::Statistics, {}, 0});
}

Result<void> Engine::cancelDebugCapture(uint64_t requestId) {
    if (state_->busy) return busyError();
    const auto found = std::ranges::find_if(state_->captures, [&](const auto& item) { return item->id == requestId; });
    if (found == state_->captures.end()) return Error{ErrorCode::InvalidArgument, "Unknown capture request ID"};
    if (!(*found)->result) state_->failCapture(**found, cancelledError());
    return {};
}

Result<std::optional<DebugCaptureResult>> Engine::takeDebugCapture(uint64_t requestId) {
    if (state_->busy) return busyError();
    const auto found = std::ranges::find_if(state_->captures, [&](const auto& item) { return item->id == requestId; });
    if (found == state_->captures.end()) return Error{ErrorCode::InvalidArgument, "Unknown capture request ID"};
    if (!(*found)->result) return std::optional<DebugCaptureResult>{};
    auto result = std::move((*found)->result);
    state_->captures.erase(found);
    return result;
}

std::optional<FrameStatistics> Engine::frameStatistics(uint64_t frameId) const {
    const auto found = std::ranges::find_if(state_->history, [&](const auto& frame) { return frame->frameId == frameId; });
    return found == state_->history.end() ? std::nullopt : std::optional<FrameStatistics>(**found);
}

std::optional<FrameStatistics> Engine::latestFrameStatistics() const {
    return state_->history.empty() ? std::nullopt : std::optional<FrameStatistics>(*state_->history.back());
}

const rhi::Capabilities& Engine::capabilities() const noexcept { return state_->caps; }
Extent2D Engine::extent() const noexcept { return state_->options.settings.extent; }
size_t Engine::framesInFlight() const noexcept { return state_->flights.size(); }
size_t Engine::pendingCaptures() const noexcept { return state_->captures.size(); }
bool Engine::isDisposed() const noexcept { return state_->disposed; }

} // namespace hrender
