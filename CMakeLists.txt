cmake_minimum_required(VERSION 3.21)

project(HRender VERSION 0.2.0 LANGUAGES CXX)

include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
if(NOT TARGET glm::glm)
    set(GLM_BUILD_LIBRARY OFF CACHE BOOL "Build compiled GLM library")
    set(GLM_BUILD_TESTS OFF CACHE BOOL "Build GLM tests")
    set(GLM_BUILD_INSTALL OFF CACHE BOOL "Install GLM")
    FetchContent_Declare(glm
        URL https://codeload.github.com/g-truc/glm/tar.gz/refs/tags/1.0.1
        URL_HASH SHA256=9f3174561fd26904b23f0db5e560971cbf9b3cbda0b280f04d5c379d03bf234c)
    FetchContent_MakeAvailable(glm)
endif()

option(HRENDER_BUILD_TESTS "Build HRender native unit tests" ${PROJECT_IS_TOP_LEVEL})
option(HRENDER_ENABLE_VULKAN "Build the native Vulkan backend" OFF)
option(HRENDER_ENABLE_WEBGPU "Build the browser WebGPU backend" OFF)
option(HRENDER_BUILD_SAMPLES "Build HRender samples" OFF)
option(HRENDER_BUILD_WEB_SDK "Build the browser SDK WASM module" OFF)

add_library(hrender_core STATIC src/core/Version.cpp)
add_library(hrender::core ALIAS hrender_core)

target_compile_features(hrender_core PUBLIC cxx_std_20)
set_target_properties(hrender_core PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(hrender_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_compile_definitions(hrender_core PRIVATE
    HRENDER_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
    HRENDER_VERSION_MINOR=${PROJECT_VERSION_MINOR}
    HRENDER_VERSION_PATCH=${PROJECT_VERSION_PATCH}
)

add_library(hrender_rhi STATIC src/rhi/Device.cpp src/platform/browser/Browser.cpp)
add_library(hrender::rhi ALIAS hrender_rhi)
target_link_libraries(hrender_rhi PUBLIC hrender::core)
set_target_properties(hrender_rhi PROPERTIES CXX_EXTENSIONS OFF)
target_compile_definitions(hrender_rhi PRIVATE HRENDER_HAS_WEBGPU=$<BOOL:${HRENDER_ENABLE_WEBGPU}>)

if(HRENDER_ENABLE_WEBGPU)
    if(NOT EMSCRIPTEN OR NOT EMSCRIPTEN_VERSION VERSION_EQUAL "4.0.20")
        message(FATAL_ERROR "WebGPU requires Emscripten 4.0.20 (pinned Emdawnwebgpu port)")
    endif()
    target_sources(hrender_rhi PRIVATE src/rhi/backends/webgpu/WebGPU.cpp)
    target_compile_options(hrender_rhi PRIVATE --use-port=emdawnwebgpu)
    target_link_options(hrender_rhi INTERFACE --use-port=emdawnwebgpu -sASYNCIFY=1 -sALLOW_MEMORY_GROWTH=1)
endif()

if(HRENDER_ENABLE_VULKAN)
    if(EMSCRIPTEN)
        message(FATAL_ERROR "The Vulkan backend requires a native build")
    endif()
    find_package(Vulkan 1.2 REQUIRED)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    find_program(HRENDER_NAGA naga REQUIRED)
    find_program(HRENDER_SPIRV_VAL spirv-val REQUIRED HINTS "$ENV{VULKAN_SDK}/Bin")
    target_compile_definitions(hrender_rhi PRIVATE HRENDER_HAS_VULKAN=1)
    target_sources(hrender_rhi PRIVATE src/rhi/backends/vulkan/Vulkan.cpp)
    target_link_libraries(hrender_rhi PRIVATE Vulkan::Vulkan)
endif()

function(hrender_read_shader variable relative_path)
    set(path "${PROJECT_SOURCE_DIR}/shaders/${relative_path}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" content)
    set(${variable} "${content}" PARENT_SCOPE)
endfunction()
hrender_read_shader(SCAN_STATUS_WGSL compute/scan-status.wgsl)
hrender_read_shader(SCAN_COMMON_WGSL compute/scan-common.wgsl)
hrender_read_shader(SCAN_BLOCKS_WGSL compute/scan-blocks.wgsl)
hrender_read_shader(SCAN_ADD_WGSL compute/scan-add.wgsl)
hrender_read_shader(SCAN_FINALIZE_WGSL compute/scan-finalize.wgsl)
hrender_read_shader(RADIX_COMMON_WGSL compute/radix-common.wgsl)
hrender_read_shader(RADIX_HISTOGRAM_WGSL compute/radix-histogram.wgsl)
hrender_read_shader(RADIX_SCATTER_WGSL compute/radix-scatter.wgsl)
hrender_read_shader(RADIX_EMPTY_CHECK_WGSL compute/radix-empty-check.wgsl)
hrender_read_shader(GAUSSIAN_ABI_WGSL gaussian/abi.wgsl)
hrender_read_shader(PREPROCESS_COMMON_WGSL gaussian/preprocess-common.wgsl)
hrender_read_shader(PROJECTION_WGSL gaussian/projection.wgsl)
hrender_read_shader(TILE_COUNT_WGSL gaussian/tile-count.wgsl)
hrender_read_shader(EMIT_WGSL gaussian/emit.wgsl)
hrender_read_shader(TILE_RANGE_WGSL gaussian/tile-range.wgsl)
hrender_read_shader(RASTER_WGSL gaussian/raster.wgsl)
hrender_read_shader(PRESENT_WGSL gaussian/present.wgsl)
hrender_read_shader(FRAME_COUNTERS_WGSL diagnostics/frame-counters.wgsl)
hrender_read_shader(RASTER_CAPTURE_WGSL diagnostics/raster-capture.wgsl)
configure_file(cmake/GpuShaders.hpp.in generated/GpuShaders.hpp @ONLY)

if(HRENDER_ENABLE_VULKAN)
    hrender_read_shader(HELLO_COMPUTE_WGSL samples/hello-compute.wgsl)
    hrender_read_shader(HELLO_TRIANGLE_WGSL samples/hello-triangle.wgsl)
    configure_file(cmake/VulkanShaders.hpp.in generated/VulkanShaderSources.hpp @ONLY)
    set(vulkan_shaders "${CMAKE_CURRENT_BINARY_DIR}/generated/VulkanShaders.hpp")
    add_custom_command(OUTPUT "${vulkan_shaders}"
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_vulkan_shaders.py"
                "${HRENDER_NAGA}" "${HRENDER_SPIRV_VAL}"
                "${CMAKE_CURRENT_BINARY_DIR}/generated/GpuShaders.hpp"
                "${CMAKE_CURRENT_BINARY_DIR}/generated/VulkanShaderSources.hpp" "${vulkan_shaders}"
        DEPENDS tools/build_vulkan_shaders.py "${CMAKE_CURRENT_BINARY_DIR}/generated/GpuShaders.hpp"
                "${CMAKE_CURRENT_BINARY_DIR}/generated/VulkanShaderSources.hpp"
                "${HRENDER_NAGA}" "${HRENDER_SPIRV_VAL}"
        VERBATIM)
    target_sources(hrender_rhi PRIVATE "${vulkan_shaders}")
    target_include_directories(hrender_rhi PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
endif()

add_library(hrender_compute STATIC src/compute/ExclusiveScan.cpp src/compute/RadixSort.cpp)
add_library(hrender::compute ALIAS hrender_compute)
target_link_libraries(hrender_compute PUBLIC hrender::rhi)
target_include_directories(hrender_compute PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
set_target_properties(hrender_compute PROPERTIES CXX_EXTENSIONS OFF)

add_library(hrender_scene STATIC src/math/Math.cpp src/scene/Camera.cpp src/scene/Scene.cpp
    src/assets/GaussianFixture.cpp src/assets/GaussianPly.cpp)
add_library(hrender::scene ALIAS hrender_scene)
target_link_libraries(hrender_scene PUBLIC hrender::core glm::glm)
set_target_properties(hrender_scene PROPERTIES CXX_EXTENSIONS OFF)

add_library(hrender_renderer STATIC src/renderer/gaussian/Reference.cpp src/renderer/gaussian/ShaderAbi.cpp src/renderer/gaussian/GpuPreprocess.cpp src/renderer/gaussian/GpuRenderer.cpp)
add_library(hrender::renderer ALIAS hrender_renderer)
target_link_libraries(hrender_renderer PUBLIC hrender::scene hrender::compute)
target_include_directories(hrender_renderer PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
set_target_properties(hrender_renderer PROPERTIES CXX_EXTENSIONS OFF)

add_library(hrender_engine STATIC src/engine/Engine.cpp src/diagnostics/GpuCapture.cpp)
add_library(hrender::engine ALIAS hrender_engine)
target_link_libraries(hrender_engine PUBLIC hrender::renderer)
target_include_directories(hrender_engine PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
set_target_properties(hrender_engine PROPERTIES CXX_EXTENSIONS OFF)

add_library(hrender INTERFACE)
add_library(hrender::hrender ALIAS hrender)
target_link_libraries(hrender INTERFACE hrender::core hrender::rhi hrender::scene hrender::renderer hrender::engine)

if(HRENDER_BUILD_WEB_SDK)
    if(NOT HRENDER_ENABLE_WEBGPU)
        message(FATAL_ERROR "Web SDK requires the browser WebGPU backend")
    endif()
    add_subdirectory(bindings/web)
endif()

if(HRENDER_BUILD_SAMPLES)
    if(NOT EMSCRIPTEN)
        add_subdirectory(samples/gaussian-reference)
    endif()
    if(HRENDER_ENABLE_VULKAN OR HRENDER_ENABLE_WEBGPU)
        add_subdirectory(samples/hello-triangle)
        add_subdirectory(samples/hello-compute)
    endif()
    if(HRENDER_ENABLE_VULKAN)
        add_executable(vulkan-gaussian-renderer samples/gaussian-renderer/main.cpp)
        target_link_libraries(vulkan-gaussian-renderer PRIVATE hrender::hrender)
        add_executable(vulkan-engine-diagnostics samples/engine-diagnostics/main.cpp)
        target_link_libraries(vulkan-engine-diagnostics PRIVATE hrender::hrender)
        if(WIN32)
            add_executable(vulkan-viewer samples/vulkan-viewer/main.cpp)
            target_link_libraries(vulkan-viewer PRIVATE hrender::hrender user32)
            if(MINGW)
                target_link_options(vulkan-viewer PRIVATE -municode)
            endif()
        endif()
    endif()
    if(HRENDER_ENABLE_WEBGPU)
        add_subdirectory(samples/gaussian-abi)
        add_subdirectory(samples/gaussian-preprocess)
        add_subdirectory(samples/gaussian-renderer)
        add_subdirectory(samples/engine-diagnostics)
    endif()
endif()

if(HRENDER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
