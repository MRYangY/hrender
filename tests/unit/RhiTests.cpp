#include <hrender/core/Result.hpp>
#include <hrender/rhi/Device.hpp>

#include <iostream>

int main() {
    using namespace hrender;
    using namespace hrender::rhi;
    Result<int> success{42};
    Result<int> error{Error{ErrorCode::InvalidArgument, "invalid"}};
    Result<void> empty;
    Result<void> failure{Error{ErrorCode::InvalidState, "invalid state"}};
    if (!success || success.value() != 42 || error || error.error().code != ErrorCode::InvalidArgument ||
        !empty || failure || failure.error().code != ErrorCode::InvalidState) {
        std::cerr << "Result<T> contract failed\n";
        return 1;
    }
    constexpr auto usage = BufferUsage::Vertex | BufferUsage::CopyDestination;
    static_assert(hasUsage(usage, BufferUsage::Vertex));
    static_assert(hasUsage(usage, BufferUsage::Vertex | BufferUsage::CopyDestination));
    static_assert(!hasUsage(usage, BufferUsage::MapRead));
    constexpr auto storageUsage = BufferUsage::Storage | BufferUsage::CopyDestination;
    static_assert(hasUsage(storageUsage, BufferUsage::Storage));
    static_assert(!hasUsage(storageUsage, BufferUsage::MapRead));
    constexpr auto textureUsage = TextureUsage::Storage | TextureUsage::Sampled | TextureUsage::CopySource;
    static_assert(hasUsage(textureUsage, TextureUsage::Storage | TextureUsage::Sampled));
    static_assert(!hasUsage(textureUsage, TextureUsage::CopyDestination));
    static_assert(texelBytes(TextureFormat::RGBA32Float) == 16 && texelBytes(TextureFormat::BGRA8Unorm) == 4);
    for (const auto backend : {Backend::WebGPU, Backend::Vulkan, Backend::OpenGL, Backend::OpenGLES}) {
        if (backend == Backend::Vulkan && HRENDER_TEST_VULKAN) continue;
        auto device = createDevice(backend);
        if (device || device.error().code != ErrorCode::Unsupported) {
            std::cerr << "Unbuilt backend did not report Unsupported\n";
            return 1;
        }
    }
    return 0;
}
