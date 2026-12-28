add_executable(gaussian-renderer main.cpp)
target_link_libraries(gaussian-renderer PRIVATE hrender::hrender)
set_target_properties(gaussian-renderer PROPERTIES SUFFIX ".html" CXX_EXTENSIONS OFF)
target_link_options(gaussian-renderer PRIVATE
    "SHELL:--shell-file \"${CMAKE_CURRENT_SOURCE_DIR}/shell.html\"" -sASSERTIONS=1 -sNO_EXIT_RUNTIME=1)
set_property(TARGET gaussian-renderer APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shell.html")
