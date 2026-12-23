add_executable(hrender_core_tests unit/VersionTests.cpp)
target_link_libraries(hrender_core_tests PRIVATE hrender::hrender)
set_target_properties(hrender_core_tests PROPERTIES CXX_EXTENSIONS OFF)
target_compile_definitions(hrender_core_tests PRIVATE
    HRENDER_EXPECTED_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
    HRENDER_EXPECTED_VERSION_MINOR=${PROJECT_VERSION_MINOR}
    HRENDER_EXPECTED_VERSION_PATCH=${PROJECT_VERSION_PATCH}
)

add_test(NAME hrender.core.version COMMAND hrender_core_tests)
