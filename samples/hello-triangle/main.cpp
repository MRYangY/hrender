#include <hrender/platform/Browser.hpp>
#include <hrender/rhi/Device.hpp>
#include "TriangleShader.hpp"

#include "../common/SampleBackend.hpp"

#include <array>
#include <cmath>
#include <iostream>

using namespace hrender;
using namespace hrender::rhi;

namespace {

struct Application {
    std::unique_ptr<Device> device;
    std::unique_ptr<Surface> surface;
    std::unique_ptr<GraphicsPipeline> pipeline;
    std::unique_ptr<Buffer> vertices;
};

Application app;

#ifdef __EMSCRIPTEN__
EM_JS(void, publishError, (const char* message), {
    const text = UTF8ToString(message);
    window.hrenderResult = { status: 'error', message: text };
    document.getElementById('status').textContent = text;
    console.error(text);
});

EM_JS(void, publishReport, (int width, int height, int trianglePixels, int centerR, int centerG,
                            int centerB, int cornerR, int cornerG, int cornerB, const char* adapter), {
    window.hrenderResult = {
        status: 'pass', width, height, trianglePixels,
        center: [centerR, centerG, centerB], corner: [cornerR, cornerG, cornerB],
        adapter: UTF8ToString(adapter), backend: 'WebGPU'
    };
    document.getElementById('status').textContent = 'PASS | ' + width + ' x ' + height +
        ' | ' + trianglePixels + ' triangle pixels | ' + UTF8ToString(adapter);
    console.log('HRender GPU readback:', JSON.stringify(window.hrenderResult));
});

#else
void publishError(const char* message) { std::cerr << message << '\n'; }
void publishReport(int width, int height, int trianglePixels, int, int, int, int, int, int, const char* adapter) {
    std::cout << width << 'x' << height << ", " << trianglePixels << " pixels passed on " << adapter << '\n';
}
#endif

int failure(const Error& error) {
    publishError(error.message.c_str());
    return 1;
}

Result<void> initialize() {
    auto device = createDevice(samples::backend);
    if (!device) return device.error();
    app.device = std::move(device).value();
    auto surface = samples::createSurface(*app.device, {640, 360});
    if (!surface) return surface.error();
    app.surface = std::move(surface).value();

    auto invalidBuffer = app.device->createBuffer({3, BufferUsage::Vertex});
    if (invalidBuffer || invalidBuffer.error().code != ErrorCode::InvalidArgument) {
        return Error{ErrorCode::Validation, "Invalid buffer size was accepted"};
    }
    auto invalidResize = app.surface->resize({0, 360});
    if (invalidResize || invalidResize.error().code != ErrorCode::InvalidArgument) {
        return Error{ErrorCode::Validation, "Invalid surface dimensions were accepted"};
    }

    constexpr std::array<float, 6> vertices{0.0f, 0.65f, -0.65f, -0.65f, 0.65f, -0.65f};
    auto buffer = app.device->createBuffer({sizeof(vertices), BufferUsage::Vertex}, std::as_bytes(std::span(vertices)));
    if (!buffer) return buffer.error();
    app.vertices = std::move(buffer).value();

    GraphicsPipelineDesc desc;
    desc.wgsl = triangleShader;
    desc.colorFormat = app.surface->format();
    desc.vertexStride = 2 * sizeof(float);
    desc.attributes = {{0, VertexFormat::Float32x2, 0}};
    auto pipeline = app.device->createGraphicsPipeline(desc);
    if (!pipeline) return pipeline.error();
    app.pipeline = std::move(pipeline).value();
    return {};
}

using Pixel = std::array<int, 4>;

Pixel pixelAt(const std::vector<std::byte>& bytes, uint32_t rowBytes, uint32_t x, uint32_t y, TextureFormat format) {
    const auto offset = size_t{y} * rowBytes + size_t{x} * 4;
    Pixel color{};
    for (size_t i = 0; i < color.size(); ++i) color[i] = std::to_integer<int>(bytes[offset + i]);
    if (format == TextureFormat::BGRA8Unorm) std::swap(color[0], color[2]);
    return color;
}

bool matches(const Pixel& pixel, const Pixel& expected) {
    for (size_t i = 0; i < pixel.size(); ++i) {
        if (std::abs(pixel[i] - expected[i]) > 2) return false;
    }
    return true;
}

// Keeps the surface reusable even when a render operation exits early.
class FrameGuard {
public:
    explicit FrameGuard(Surface& surface) : surface_(surface) {}
    ~FrameGuard() { if (active_) (void)surface_.discard(); }
    void presented() noexcept { active_ = false; }
private:
    Surface& surface_;
    bool active_ = true;
};

Result<void> render() {
    const auto size = app.surface->extent();
    const uint32_t rowBytes = (size.width * 4 + 255) & ~uint32_t{255};
    auto staging = app.device->createBuffer({uint64_t{rowBytes} * size.height, BufferUsage::CopyDestination | BufferUsage::MapRead});
    if (!staging) return staging.error();

    auto texture = app.surface->acquire();
    if (!texture) return texture.error();
    FrameGuard frame(*app.surface);
    auto duplicate = app.surface->acquire();
    auto earlyPresent = app.surface->present();
    if (duplicate || duplicate.error().code != ErrorCode::InvalidState ||
        earlyPresent || earlyPresent.error().code != ErrorCode::InvalidState) {
        return Error{ErrorCode::Validation, "Acquired frame state was not enforced"};
    }
    auto encoder = app.device->createCommandEncoder();
    if (!encoder) return encoder.error();
    auto pass = encoder.value()->beginRenderPass(*texture.value(), {0.05, 0.09, 0.14, 1.0});
    if (!pass) return pass.error();
    if (encoder.value()->finish()) return Error{ErrorCode::Validation, "Encoder finished with an open pass"};
    if (auto status = pass.value()->setPipeline(*app.pipeline); !status) return status.error();
    if (auto status = pass.value()->setVertexBuffer(*app.vertices); !status) return status.error();
    auto invalidDraw = pass.value()->draw(4);
    if (invalidDraw || invalidDraw.error().code != ErrorCode::InvalidArgument) {
        return Error{ErrorCode::Validation, "Out-of-bounds vertex draw was accepted"};
    }
    if (auto status = pass.value()->draw(3); !status) return status.error();
    if (auto status = pass.value()->end(); !status) return status.error();
    auto invalidCopy = encoder.value()->copyTextureToBuffer(*texture.value(), *staging.value(), rowBytes - 1);
    if (invalidCopy || invalidCopy.error().code != ErrorCode::InvalidArgument) {
        return Error{ErrorCode::Validation, "Unaligned texture copy was accepted"};
    }
    if (auto status = encoder.value()->copyTextureToBuffer(*texture.value(), *staging.value(), rowBytes); !status) return status.error();
    auto commands = encoder.value()->finish();
    if (!commands) return commands.error();
    auto submission = app.device->submit(std::move(commands).value());
    if (!submission) return submission.error();
    if (auto status = app.surface->present(); !status) return status.error();
    frame.presented();
    if (auto status = submission.value()->wait(); !status) return status.error();

    auto data = app.device->readBuffer(*staging.value());
    if (!data) return data.error();
    constexpr Pixel triangle{242, 64, 26, 255};
    constexpr Pixel background{13, 23, 36, 255};
    const auto center = pixelAt(data.value(), rowBytes, size.width / 2, size.height / 2, app.surface->format());
    const auto corner = pixelAt(data.value(), rowBytes, 4, 4, app.surface->format());
    uint32_t trianglePixels = 0;
    for (uint32_t y = 0; y < size.height; ++y) {
        for (uint32_t x = 0; x < size.width; ++x) {
            if (matches(pixelAt(data.value(), rowBytes, x, y, app.surface->format()), triangle)) ++trianglePixels;
        }
    }
    const double coverage = double(trianglePixels) / (double(size.width) * size.height);
    if (!matches(center, triangle) || !matches(corner, background) || coverage < 0.19 || coverage > 0.23) {
        std::cerr << "Pixel validation: center=" << center[0] << ',' << center[1] << ',' << center[2]
                  << " corner=" << corner[0] << ',' << corner[1] << ',' << corner[2] << " coverage=" << coverage << '\n';
        return Error{ErrorCode::Validation, "GPU readback did not match triangle and background"};
    }
    publishReport(size.width, size.height, trianglePixels, center[0], center[1], center[2],
        corner[0], corner[1], corner[2], app.device->capabilities().adapterDescription.c_str());
    return {};
}

} // namespace

extern "C" HRENDER_SAMPLE_EXPORT int hrender_resize(int width, int height) {
    if (!app.surface || width < 32 || height < 32) return failure({ErrorCode::InvalidArgument, "Invalid resize or uninitialized sample"});
    if (auto status = app.surface->resize({static_cast<uint32_t>(width), static_cast<uint32_t>(height)}); !status) return failure(status.error());
    if (auto status = render(); !status) return failure(status.error());
    return 0;
}

extern "C" HRENDER_SAMPLE_EXPORT void hrender_dispose() { app = {}; }

int main() {
    if (auto status = initialize(); !status) return failure(status.error());
    if (auto status = render(); !status) return failure(status.error());
#ifndef __EMSCRIPTEN__
    return hrender_resize(384, 256);
#endif
    return 0;
}
