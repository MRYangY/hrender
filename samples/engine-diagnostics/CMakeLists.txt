add_executable(engine-diagnostics main.cpp)
target_link_libraries(engine-diagnostics PRIVATE hrender::hrender)
set_target_properties(engine-diagnostics PROPERTIES SUFFIX ".html" CXX_EXTENSIONS OFF)
target_link_options(engine-diagnostics PRIVATE
    "SHELL:--shell-file \"${CMAKE_CURRENT_SOURCE_DIR}/shell.html\"" -sASSERTIONS=1 -sNO_EXIT_RUNTIME=1 -sEXPORTED_RUNTIME_METHODS=ccall)
set_property(TARGET engine-diagnostics APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shell.html")
