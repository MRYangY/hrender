add_executable(gaussian-reference main.cpp)
target_link_libraries(gaussian-reference PRIVATE hrender::renderer)
set_target_properties(gaussian-reference PROPERTIES CXX_EXTENSIONS OFF)
