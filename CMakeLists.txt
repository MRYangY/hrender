cmake_minimum_required(VERSION 3.21)

project(HRender VERSION 0.1.0 LANGUAGES CXX)

option(HRENDER_BUILD_TESTS "Build HRender native unit tests" ${PROJECT_IS_TOP_LEVEL})

add_library(hrender_core STATIC src/core/Version.cpp)
add_library(hrender::core ALIAS hrender_core)
add_library(hrender::hrender ALIAS hrender_core)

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

if(HRENDER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
