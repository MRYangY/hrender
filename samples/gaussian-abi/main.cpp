#include <hrender/assets/GaussianFixture.hpp>
#include <hrender/renderer/gaussian/ShaderAbi.hpp>
#include <hrender/rhi/Device.hpp>
#include "ProbeShader.hpp"
#include "../common/ReferenceImage.hpp"

#include <emscripten.h>

#include <algorithm>
#include <array>
#include <cstring>

using namespace hrender;
using namespace hrender::gaussian;
using namespace hrender::gaussian::abi;
using namespace hrender::rhi;

namespace {

EM_JS(void, publishError, (const char* message), {
    const text = UTF8ToString(message);
    window.hrenderResult = {status: 'error', message: text};
    document.getElementById('status').textContent = text;
    console.error(text);
});

EM_JS(void, publishResult, (const char* adapter, int words, int records, int abiVersion, int gaussians,
                           int visible, int references, int tiles, uint32_t imageChecksum), {
    window.hrenderResult = {status: 'pass', backend: 'WebGPU', adapter: UTF8ToString(adapter),
        words, records, abiVersion, cpuReference: {gaussians, visible, references, tiles, imageChecksum: imageChecksum >>> 0}};
    document.getElementById('status').textContent = 'PASS | ' + words + ' exact 32-bit words | ' + UTF8ToString(adapter);
    document.getElementById('details').textContent = JSON.stringify(window.hrenderResult, null, 2);
    console.log('HRender Gaussian ABI:', JSON.stringify(window.hrenderResult));
});

Result<void> run() {
    auto fixture = assets::makeGaussianFixture();
    if (!fixture) return fixture.error();
    auto snapshot = fixture.value().scene.snapshot();
    if (!snapshot) return snapshot.error();
    ReferenceSettings settings;
    settings.extent = fixture.value().extent;
    settings.background = fixture.value().background;
    auto reference = renderReference(snapshot.value(), fixture.value().camera, settings);
    if (!reference) return reference.error();
    const auto& frame = reference.value();
    if (snapshot.value().gaussians.size() < 2 || frame.projected.size() < 2 || frame.sorted.empty())
        return Error{ErrorCode::Validation, "Fixture has insufficient records for ABI verification"};

    Camera otherCamera = fixture.value().camera;
    otherCamera.position = {0.1f, -0.2f, 0.3f};
    otherCamera.orientation = glm::angleAxis(glm::radians(12.0f), math::Vec3(0, 1, 0));
    otherCamera.nearPlane = 0.2f;
    otherCamera.farPlane = 18.0f;
    ReferenceSettings otherSettings = settings;
    otherSettings.extent = {101, 73};
    otherSettings.tileSize = 7;
    otherSettings.sigmaCutoff = 2.5f;
    otherSettings.minVariance = 0.45f;
    otherSettings.alphaThreshold = 0.01f;
    otherSettings.alphaCap = 0.95f;
    otherSettings.background = {0.3f, 0.1f, 0.2f};
    otherSettings.transmittanceCutoff = 0.002f;
    otherSettings.maxReferences = 997;
    auto secondFrame = renderReference(snapshot.value(), otherCamera, otherSettings);
    if (!secondFrame) return secondFrame.error();

    const auto& gaussians = snapshot.value().gaussians;
    const std::array packedGaussians{packGaussian(gaussians[0]), packGaussian(gaussians[1])};
    const std::array packedCameras{packCamera(frame.camera), packCamera(secondFrame.value().camera)};
    const std::array packedParams{packRenderParams(settings, frame.grid, static_cast<uint32_t>(gaussians.size())),
        packRenderParams(otherSettings, secondFrame.value().grid, static_cast<uint32_t>(gaussians.size()))};
    const std::array packedProjected{packProjected(frame.projected[0]), packProjected(frame.projected[1])};
    const std::array packedRefs{packReference(frame.sorted.front()), packReference(frame.sorted.back())};
    const auto firstRange = std::ranges::find_if(frame.ranges, [](auto range) { return range.begin != range.end; });
    const auto lastRange = std::find_if(frame.ranges.rbegin(), frame.ranges.rend(), [](auto range) { return range.begin != range.end; });
    if (firstRange == frame.ranges.end() || lastRange == frame.ranges.rend())
        return Error{ErrorCode::Validation, "Fixture has no nonempty tile ranges"};
    const std::array packedRanges{packRange(*firstRange), packRange(*lastRange)};

    auto device = createDevice(Backend::WebGPU);
    if (!device) return device.error();
    if (device.value()->capabilities().maxStorageBuffersPerShaderStage < 7)
        return Error{ErrorCode::Unsupported, "Gaussian ABI probe requires seven storage buffers"};
    std::vector<std::unique_ptr<Buffer>> buffers;
    std::vector<std::byte> expected;
    std::vector<StorageBindingLayout> layout;
    std::vector<BufferBinding> bindings;
    const auto input = [&](const auto& records) -> Result<void> {
        const auto bytes = std::as_bytes(std::span(records));
        auto buffer = device.value()->createBuffer({bytes.size(), BufferUsage::Storage}, bytes);
        if (!buffer) return buffer.error();
        const auto binding = static_cast<uint32_t>(buffers.size());
        buffers.push_back(std::move(buffer).value());
        layout.push_back({binding, StorageAccess::ReadOnly, bytes.size()});
        bindings.push_back({binding, buffers.back().get(), 0, bytes.size()});
        expected.insert(expected.end(), bytes.begin(), bytes.end());
        return {};
    };
    if (auto status = input(packedGaussians); !status) return status.error();
    if (auto status = input(packedCameras); !status) return status.error();
    if (auto status = input(packedParams); !status) return status.error();
    if (auto status = input(packedProjected); !status) return status.error();
    if (auto status = input(packedRefs); !status) return status.error();
    if (auto status = input(packedRanges); !status) return status.error();

    const auto size = expected.size();
    if (size != 204 * sizeof(uint32_t)) return Error{ErrorCode::Validation, "Unexpected ABI probe size"};
    auto output = device.value()->createBuffer({size, BufferUsage::Storage | BufferUsage::CopySource});
    if (!output) return output.error();
    auto staging = device.value()->createBuffer({size, BufferUsage::CopyDestination | BufferUsage::MapRead});
    if (!staging) return staging.error();
    layout.push_back({6, StorageAccess::ReadWrite, size});
    bindings.push_back({6, output.value().get(), 0, size});
    ComputePipelineDesc desc{probeShader, "csMain", std::move(layout)};
    auto pipeline = device.value()->createComputePipeline(desc);
    if (!pipeline) return pipeline.error();
    auto resources = device.value()->createResourceSet(*pipeline.value(), bindings);
    if (!resources) return resources.error();
    auto encoder = device.value()->createCommandEncoder();
    if (!encoder) return encoder.error();
    auto pass = encoder.value()->beginComputePass();
    if (!pass) return pass.error();
    if (auto status = pass.value()->setPipeline(*pipeline.value()); !status) return status.error();
    if (auto status = pass.value()->setResourceSet(*resources.value()); !status) return status.error();
    if (auto status = pass.value()->dispatch(1); !status) return status.error();
    if (auto status = pass.value()->end(); !status) return status.error();
    if (auto status = encoder.value()->copyBufferToBuffer(*output.value(), 0, *staging.value(), 0, size); !status) return status.error();
    auto commands = encoder.value()->finish();
    if (!commands) return commands.error();
    auto submitted = device.value()->submit(std::move(commands).value());
    if (!submitted) return submitted.error();
    if (auto status = submitted.value()->wait(); !status) return status.error();
    auto readback = device.value()->readBuffer(*staging.value());
    if (!readback) return readback.error();
    if (readback.value().size() != size) return Error{ErrorCode::Validation, "Shader ABI probe readback length mismatch"};
    if (readback.value() != expected) {
        size_t word = 0;
        while (word * 4 < size && std::memcmp(expected.data() + word * 4, readback.value().data() + word * 4, 4) == 0) ++word;
        return Error{ErrorCode::Validation, "Shader ABI bit mismatch at word " + std::to_string(word)};
    }
    const auto visible = std::ranges::count_if(frame.projected, [](const auto& value) { return value.visible; });
    publishResult(device.value()->capabilities().adapterDescription.c_str(), 204, 12, version,
        static_cast<int>(gaussians.size()), static_cast<int>(visible), static_cast<int>(frame.sorted.size()), static_cast<int>(frame.ranges.size()),
        samples::imageChecksum(samples::toSrgbRgb8(frame.image)));
    return {};
}

} // namespace

int main() {
    if (auto status = run(); !status) { publishError(status.error().message.c_str()); return 1; }
    return 0;
}
