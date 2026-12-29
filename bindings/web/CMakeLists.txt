add_executable(hrender_web src/Bridge.cpp)
target_link_libraries(hrender_web PRIVATE hrender::hrender)
set_target_properties(hrender_web PROPERTIES OUTPUT_NAME hrender-wasm SUFFIX ".mjs"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/sdk" CXX_EXTENSIONS OFF)
target_link_options(hrender_web PRIVATE --bind --no-entry
    -sMODULARIZE=1 -sEXPORT_ES6=1 -sENVIRONMENT=web -sNO_EXIT_RUNTIME=1 -sALLOW_MEMORY_GROWTH=1
    "-sEXPORTED_FUNCTIONS=['_malloc','_free']"
    "-sEXPORTED_RUNTIME_METHODS=['ccall','HEAPF32','HEAPU32','HEAPU8']")
