# HRender 构建指南

## Native Core

当前构建依赖 CMake 3.21+、Ninja 和支持 C++20 的编译器（如较新版本的 MSVC、GCC 或 Clang）。Windows 使用 MSVC 时先启动 Visual Studio Developer PowerShell 或 Native Tools Command Prompt，再运行命令。

从仓库根目录配置并构建 Debug 版本。

```sh
cmake --preset native-debug
cmake --build --preset native-debug
ctest --preset native-debug
```

Release 版本使用对应的预设。

```sh
cmake --preset native-release
cmake --build --preset native-release
ctest --preset native-release
```

也可以手动选择编译器和构建目录，例如 `cmake -S . -B build/local -G Ninja -DHRENDER_BUILD_TESTS=ON`。项目以顶层工程配置时默认启用测试，嵌入其他 CMake 工程时默认关闭测试。构建产物位于 `build/`。

## CMake 消费者

通过 `add_subdirectory()` 将本仓库加入上层工程，再链接公共入口。

```cmake
add_subdirectory(path/to/hrender)
target_link_libraries(my_app PRIVATE hrender::hrender)
```

当前公共 Core API 提供已链接库的版本信息。

```cpp
#include <hrender/core/Version.hpp>

const auto version = hrender::version();
```

## 后续构建目标

`web-release`、Emscripten / Emdawnwebgpu、Vulkan 和 OpenGL / GLES 构建均处于 Planned 状态。后续在具备真实实现与可验证依赖时加入相应配置。当前 CTest 运行 Native Core 测试。
