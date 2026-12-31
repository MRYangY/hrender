set(compute_shader "${PROJECT_SOURCE_DIR}/shaders/samples/hello-compute.wgsl")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${compute_shader}")
file(READ "${compute_shader}" COMPUTE_WGSL)
configure_file(ComputeShader.hpp.in ComputeShader.hpp @ONLY)

add_executable(hello-compute main.cpp)
target_include_directories(hello-compute PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(hello-compute PRIVATE hrender::hrender)
set_target_properties(hello-compute PROPERTIES CXX_EXTENSIONS OFF)
if(EMSCRIPTEN)
set_target_properties(hello-compute PROPERTIES SUFFIX ".html")
target_link_options(hello-compute PRIVATE
    "SHELL:--shell-file \"${CMAKE_CURRENT_SOURCE_DIR}/shell.html\""
    -sEXPORTED_RUNTIME_METHODS=ccall
    -sNO_EXIT_RUNTIME=1
    -sASSERTIONS=1
)
set_property(TARGET hello-compute APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shell.html")
endif()
