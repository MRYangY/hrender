set(triangle_shader "${PROJECT_SOURCE_DIR}/shaders/samples/hello-triangle.wgsl")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${triangle_shader}")
file(READ "${triangle_shader}" TRIANGLE_WGSL)
configure_file(TriangleShader.hpp.in TriangleShader.hpp @ONLY)

add_executable(hello-triangle main.cpp)
target_include_directories(hello-triangle PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(hello-triangle PRIVATE hrender::hrender)
set_target_properties(hello-triangle PROPERTIES CXX_EXTENSIONS OFF)
if(EMSCRIPTEN)
set_target_properties(hello-triangle PROPERTIES SUFFIX ".html")
target_link_options(hello-triangle PRIVATE
    "SHELL:--shell-file \"${CMAKE_CURRENT_SOURCE_DIR}/shell.html\""
    -sEXPORTED_RUNTIME_METHODS=ccall
    -sNO_EXIT_RUNTIME=1
    -sASSERTIONS=1
)
set_property(TARGET hello-triangle APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shell.html")
endif()
