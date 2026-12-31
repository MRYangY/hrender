add_executable(hrender_core_tests unit/VersionTests.cpp)
target_link_libraries(hrender_core_tests PRIVATE hrender::hrender)
set_target_properties(hrender_core_tests PROPERTIES CXX_EXTENSIONS OFF)
target_compile_definitions(hrender_core_tests PRIVATE
    HRENDER_EXPECTED_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
    HRENDER_EXPECTED_VERSION_MINOR=${PROJECT_VERSION_MINOR}
    HRENDER_EXPECTED_VERSION_PATCH=${PROJECT_VERSION_PATCH}
)

add_test(NAME hrender.core.version COMMAND hrender_core_tests)

add_executable(hrender_gaussian_tests unit/GaussianReferenceTests.cpp)
target_link_libraries(hrender_gaussian_tests PRIVATE hrender::renderer)
set_target_properties(hrender_gaussian_tests PROPERTIES CXX_EXTENSIONS OFF)
foreach(case camera scene projection scan_capacity tiles_sort compositing fixture_brute_force shader_abi)
    add_test(NAME hrender.gaussian.${case} COMMAND hrender_gaussian_tests ${case})
endforeach()

if(NOT HRENDER_ENABLE_WEBGPU)
    add_executable(hrender_rhi_tests unit/RhiTests.cpp)
    target_link_libraries(hrender_rhi_tests PRIVATE hrender::hrender)
    target_compile_definitions(hrender_rhi_tests PRIVATE HRENDER_TEST_VULKAN=$<BOOL:${HRENDER_ENABLE_VULKAN}>)
    set_target_properties(hrender_rhi_tests PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME hrender.rhi.native_contract COMMAND hrender_rhi_tests)
endif()
