#pragma once

#ifdef __EMSCRIPTEN__
#include <hrender/platform/Browser.hpp>
#include <emscripten.h>
#define HRENDER_SAMPLE_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#include <hrender/rhi/VulkanSurface.hpp>
#include <chrono>
#include <iostream>
#include <thread>
#define HRENDER_SAMPLE_EXPORT
#endif

namespace hrender::samples {

#ifdef __EMSCRIPTEN__
inline constexpr auto backend = rhi::Backend::WebGPU;
inline auto createSurface(rhi::Device& device, Extent2D extent) {
    return platform::createCanvasSurface(device, {"#canvas", extent});
}
inline void sleep(int milliseconds) { emscripten_sleep(milliseconds); }
#else
inline constexpr auto backend = rhi::Backend::Vulkan;
inline auto createSurface(rhi::Device& device, Extent2D extent) {
    return rhi::createVulkanOffscreenSurface(device, extent);
}
inline void sleep(int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); }
#endif

} // namespace hrender::samples
