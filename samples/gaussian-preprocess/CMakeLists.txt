add_executable(gaussian-preprocess main.cpp)
target_link_libraries(gaussian-preprocess PRIVATE hrender::hrender)
set_target_properties(gaussian-preprocess PROPERTIES SUFFIX ".html" CXX_EXTENSIONS OFF)
target_link_options(gaussian-preprocess PRIVATE
    "SHELL:--shell-file \"${CMAKE_CURRENT_SOURCE_DIR}/shell.html\"" -sASSERTIONS=1 -sNO_EXIT_RUNTIME=1)
set_property(TARGET gaussian-preprocess APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shell.html")
