#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>

#include <hrender/Engine.hpp>
#include <hrender/assets/GaussianFixture.hpp>
#include <hrender/assets/GaussianPly.hpp>
#include <hrender/rhi/VulkanSurface.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

using namespace hrender;
using Clock = std::chrono::steady_clock;

template<class T>
T get(Result<T> result) {
    if (!result) throw result.error();
    return std::move(result).value();
}

void check(Result<void> result) {
    if (!result) throw result.error();
}

struct SceneInput {
    SceneSnapshot scene;
    Camera camera;
    math::Vec3 background{0.015f, 0.025f, 0.045f};
};

SceneInput loadScene(const std::filesystem::path& path) {
    if (path.empty()) {
        const auto fixture = get(assets::makeGaussianFixture());
        return {get(fixture.scene.snapshot()), fixture.camera, fixture.background};
    }
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto length = file ? file.tellg() : std::streampos{-1};
    if (length <= 0 || length > std::streampos{512 * 1024 * 1024})
        throw Error{ErrorCode::InvalidArgument, "Cannot read PLY or file exceeds the viewer's 512 MiB input limit"};
    std::vector<std::byte> bytes(static_cast<size_t>(length));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw Error{ErrorCode::InvalidArgument, "Could not read the PLY file"};
    auto asset = get(assets::loadGaussianPly(bytes));
    math::Vec3 minimum = asset.minimum;
    math::Vec3 maximum = asset.maximum;
    // Scaniverse files can include distant outliers. Frame the central samples first.
    if (asset.scene.gaussians.size() > 64) {
        const size_t step = std::max<size_t>(1, asset.scene.gaussians.size() / 4096);
        for (int axis = 0; axis < 3; ++axis) {
            std::vector<float> coordinates;
            for (size_t i = 0; i < asset.scene.gaussians.size(); i += step)
                coordinates.push_back(asset.scene.gaussians[i].position[axis]);
            auto low = coordinates.begin() + coordinates.size() / 20;
            auto high = coordinates.end() - 1 - coordinates.size() / 20;
            std::nth_element(coordinates.begin(), low, coordinates.end());
            minimum[axis] = *low;
            std::nth_element(coordinates.begin(), high, coordinates.end());
            maximum[axis] = *high;
        }
    }
    const math::Vec3 center = (minimum + maximum) * 0.5f;
    const float radius = std::max(glm::length(maximum - minimum) * 0.5f, 0.01f);
    Camera camera;
    camera.position = center + math::Vec3{0.0f, 0.0f, radius * 2.5f};
    camera.nearPlane = std::max(radius * 0.0003f, 0.001f);
    camera.farPlane = radius * 8.0f;
    return {std::move(asset.scene), camera};
}

struct Controls {
    Extent2D desired{};
    POINT cursor{};
    Camera camera;
    math::Vec3 pivot{};
    float distance = 4.0f;
    bool orbit{};
    bool pan{};
    bool dirty{};

    void initialize(Camera value, bool fitBounds) {
        camera = value;
        if (fitBounds) distance = camera.farPlane * (2.5f / 8.0f);
        pivot = camera.position + camera.orientation * math::Vec3{0.0f, 0.0f, -distance};
    }

    void drag(int x, int y) {
        const auto dx = static_cast<float>(x - cursor.x);
        const auto dy = static_cast<float>(y - cursor.y);
        cursor = {x, y};
        if (!(orbit || pan) || (dx == 0.0f && dy == 0.0f)) return;
        if (orbit) {
            const auto yaw = glm::angleAxis(-dx * 0.008f, math::Vec3{0.0f, 1.0f, 0.0f});
            const auto pitch = glm::angleAxis(-dy * 0.008f, math::Vec3{1.0f, 0.0f, 0.0f});
            const auto candidate = glm::normalize(yaw * camera.orientation * pitch);
            const auto forward = candidate * math::Vec3{0.0f, 0.0f, -1.0f};
            if (std::abs(forward.y) < 0.995f) camera.orientation = candidate;
        } else {
            const float scale = 2.0f * distance * std::tan(camera.verticalFovRadians * 0.5f) /
                float(std::max(desired.height, 1u));
            pivot += camera.orientation * math::Vec3{-dx * scale, dy * scale, 0.0f};
        }
        reposition();
    }

    void zoom(int delta) {
        distance = std::clamp(distance * std::exp(-0.18f * float(delta) / WHEEL_DELTA),
            camera.nearPlane * 2.0f, camera.farPlane * 0.8f);
        reposition();
    }

    void reposition() {
        camera.position = pivot + camera.orientation * math::Vec3{0.0f, 0.0f, distance};
        dirty = true;
    }
};

LRESULT CALLBACK windowProcedure(HWND window, UINT event, WPARAM keys, LPARAM position) {
    if (event == WM_NCCREATE) {
        auto* create = reinterpret_cast<const CREATESTRUCTW*>(position);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* input = reinterpret_cast<Controls*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!input) return DefWindowProcW(window, event, keys, position);
    switch (event) {
    case WM_CLOSE: PostQuitMessage(0); return 0;
    case WM_SIZE:
        input->desired = keys == SIZE_MINIMIZED ? Extent2D{} : Extent2D{LOWORD(position), HIWORD(position)};
        return 0;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        input->orbit = event == WM_LBUTTONDOWN;
        input->pan = !input->orbit;
        input->cursor = {GET_X_LPARAM(position), GET_Y_LPARAM(position)};
        SetCapture(window);
        return 0;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
        ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        input->orbit = input->pan = false;
        return 0;
    case WM_MOUSEMOVE:
        input->drag(GET_X_LPARAM(position), GET_Y_LPARAM(position));
        return 0;
    case WM_MOUSEWHEEL:
        input->zoom(GET_WHEEL_DELTA_WPARAM(keys));
        return 0;
    default: return DefWindowProcW(window, event, keys, position);
    }
}

struct WindowOwner {
    HWND handle{};
    ~WindowOwner() { if (handle) DestroyWindow(handle); }
};

int run(const std::filesystem::path& path, bool smoke, bool offscreen) {
    auto input = loadScene(path);
    Controls controls;
    controls.initialize(input.camera, !path.empty());
    WindowOwner window;
    std::unique_ptr<rhi::Device> device;
    std::unique_ptr<rhi::Surface> surface;
    if (offscreen) {
        controls.desired = {1920, 1080};
        if (!path.empty()) {
            controls.camera.position = {0.0f, 1.0f, 2.0f};
            controls.camera.verticalFovRadians = glm::radians(60.0f);
            controls.camera.nearPlane = 0.05f;
            controls.camera.farPlane = 250.0f;
        }
        device = get(rhi::createDevice(rhi::Backend::Vulkan));
        surface = get(rhi::createVulkanOffscreenSurface(*device, controls.desired));
    } else {
        const auto instance = GetModuleHandleW(nullptr);
        const wchar_t* name = L"HRenderVulkanViewer";
        WNDCLASSW config{};
        config.lpfnWndProc = windowProcedure;
        config.hInstance = instance;
        config.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        config.lpszClassName = name;
        if (!RegisterClassW(&config))
            throw Error{ErrorCode::BackendUnavailable, "Could not register the Viewer window class"};
        window.handle = CreateWindowExW(0, name, L"HRender Vulkan Viewer", WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, 960, 640, nullptr, nullptr, instance, &controls);
        if (!window.handle) throw Error{ErrorCode::BackendUnavailable, "Could not create the Viewer window"};
        ShowWindow(window.handle, SW_SHOW);
        RECT client{};
        GetClientRect(window.handle, &client);
        controls.desired = {uint32_t(client.right), uint32_t(client.bottom)};
        auto target = get(rhi::createVulkanWindow(window.handle, controls.desired));
        device = std::move(target.device);
        surface = std::move(target.surface);
    }
    std::cout << device->capabilities().adapterDescription << ", " << input.scene.gaussians.size() << " Gaussians\n";
    EngineOptions options;
    options.settings.extent = surface->extent();
    options.settings.background = input.background;
    options.settings.maxReferences = 1'500'000;
    auto engine = get(Engine::create(std::move(device), std::move(surface), options));
    check(engine->setScene(std::move(input.scene)));
    check(engine->setCamera(controls.camera));
    check(engine->prepare());
    const auto statisticsRequest = offscreen ? get(engine->requestFrameStatistics()) : 0;
    const auto started = Clock::now();
    uint32_t submitted = 0;
    uint64_t lastFrame = 0;
    bool resized = false;
    bool restored = false;
    bool suspended = false;
    bool finished = false;
    constexpr uint32_t warmup = 8;
    constexpr uint32_t measured = 36;
    uint64_t checkedFrame = 0;
    Clock::time_point measuredStart{};
    std::optional<Clock::time_point> measuredEnd;
    while (!finished) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) { finished = true; break; }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (finished) break;
        check(engine->poll());
        if (offscreen) {
            while (checkedFrame < lastFrame) {
                const auto completed = engine->frameStatistics(checkedFrame + 1);
                if (!completed || !completed->complete) break;
                if (completed->error) throw *completed->error;
                ++checkedFrame;
                if (checkedFrame == warmup) measuredStart = Clock::now();
                if (checkedFrame == warmup + measured) measuredEnd = Clock::now();
            }
        }
        const auto size = engine->extent();
        if (size.width != controls.desired.width || size.height != controls.desired.height) {
            auto change = engine->resize(controls.desired);
            if (!change && change.error().code != ErrorCode::Busy) throw change.error();
        }
        if (controls.dirty) {
            check(engine->setCamera(controls.camera));
            controls.dirty = false;
        }
        suspended = suspended || (smoke && !offscreen && engine->extent().width == 0);
        if (engine->extent().width && engine->extent().height && (!offscreen || submitted < warmup + measured)) {
            if (offscreen && !path.empty()) {
                const float progress = float(submitted > warmup ? submitted - warmup : 0u) / float(measured - 1);
                const float wave = std::sin(progress * glm::pi<float>());
                auto frameCamera = controls.camera;
                frameCamera.position += math::Vec3{0.105f * wave, 0.0f, -0.15f * wave};
                frameCamera.orientation = glm::angleAxis(0.24f * wave, math::Vec3{0.0f, 1.0f, 0.0f});
                check(engine->setCamera(frameCamera));
            }
            auto frame = engine->renderFrame();
            if (frame) {
                lastFrame = frame.value();
                ++submitted;
            } else if (frame.error().code != ErrorCode::Busy) {
                throw frame.error();
            }
        }
        if (offscreen && measuredEnd) finished = true;
        if (smoke && !offscreen) {
            if (submitted >= 3 && !resized) {
                resized = true;
                SetWindowPos(window.handle, nullptr, 0, 0, 640, 480, SWP_NOMOVE | SWP_NOZORDER);
                for (const bool orbit : {true, false}) {
                    controls.orbit = orbit;
                    controls.pan = !orbit;
                    controls.drag(controls.cursor.x + 18, controls.cursor.y + 12);
                }
                controls.orbit = controls.pan = false;
                controls.zoom(WHEEL_DELTA);
            } else if (submitted == 6 && !suspended) {
                ShowWindow(window.handle, SW_MINIMIZE);
            } else if (suspended && !restored) {
                restored = true;
                ShowWindow(window.handle, SW_RESTORE);
            } else if (submitted >= 10 && restored) {
                finished = true;
            }
        }
        if ((smoke || offscreen) && Clock::now() - started > std::chrono::seconds(30))
            throw Error{ErrorCode::Validation, "Timed out while checking Vulkan frames"};
        if (!finished) Sleep(1);
    }
    if (offscreen) {
        auto capture = get(engine->takeDebugCapture(statisticsRequest));
        if (!capture || !capture->statistics)
            throw Error{ErrorCode::Validation, "Missing offscreen GPU statistics"};
        if (capture->error) throw *capture->error;
        const auto& stats = *capture->statistics;
        if (stats.gpuStatusFlags != 0u || !stats.visibleGaussians || !stats.referenceCount)
            throw Error{ErrorCode::Validation, "Offscreen GPU statistics were incomplete or reported an error"};
        std::cout << *stats.visibleGaussians << " visible, " << *stats.referenceCount << " tile references, "
                  << measured / std::chrono::duration<double>(*measuredEnd - measuredStart).count()
                  << " FPS (1080p end to end)\n";
    }
    check(engine->dispose());
    std::cout << "Submitted " << submitted << " frames, last frame " << lastFrame << '\n';
    return 0;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        std::filesystem::path path;
        bool smoke = false;
        bool offscreen = false;
        for (int i = 1; i < argc; ++i) {
            const std::wstring_view arg = argv[i];
            if (arg == L"--smoke") smoke = true;
            else if (arg == L"--offscreen") offscreen = true;
            else if (path.empty() && !arg.starts_with(L"-")) path = argv[i];
            else throw Error{ErrorCode::InvalidArgument, "Usage: vulkan-viewer [--smoke | --offscreen] [scene.ply]"};
        }
        return run(path, smoke, offscreen);
    } catch (const Error& error) {
        std::cerr << error.message << '\n';
        return 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
