# HRender 构建指南

当前发布版本为 **v0.2.0**，源码标签指向 `393446c`。[v0.2.0 发布页](https://github.com/MRYangY/hrender/releases/tag/v0.2.0)

## Windows 批处理入口

在仓库根目录用 PowerShell 或命令提示符运行。Viewer 的 `run.bat` 可双击，用内置场景启动。传入 PLY 时，相对路径以调用脚本时的目录为准。

```powershell
.\samples\vulkan-viewer\run.bat
.\samples\vulkan-viewer\run.bat "D:\Scenes\my scene.ply"
.\samples\vulkan-viewer\run.bat --smoke "D:\Scenes\my scene.ply"
```

脚本复用 CMake Presets。Native 需要 CMake、Ninja 和 C++20 编译器，Vulkan 与 WebGPU 的附加依赖见下文。若工具链已放到本仓库的 `build/toolchains/`，脚本会找到其中的 Naga 或 emsdk。外部 emsdk 可通过 `EMSDK` 指定。

| 编译对象 | 脚本 |
|---|---|
| Native 单元测试 | `tests/build.bat` 编译全部，`tests/build-core.bat`、`tests/build-gaussian.bat`、`tests/build-rhi.bat` 单独编译 |
| CPU Reference | `samples/gaussian-reference/build.bat` |
| Hello Triangle、Hello Compute、Gaussian Renderer、Engine Diagnostics | 各自目录下的 `build.bat` 默认编译 WebGPU，传 `vulkan` 编译原生 Vulkan |
| Gaussian ABI、Gaussian Preprocess | `samples/gaussian-abi/build.bat`、`samples/gaussian-preprocess/build.bat` |
| Vulkan Viewer | `samples/vulkan-viewer/build.bat` 编译，`samples/vulkan-viewer/run.bat` 编译后启动 |
| Web SDK 消费与 PLY 浏览器测试 | `samples/web-sdk-consumer/build.bat` 构建测试所用的独立消费者，供两个 Node 测试脚本使用 |
| 浏览器 GPU 测试所需产物 | `tests/gpu/build.bat` 构建全部 WebGPU 示例和独立 SDK 消费者 |
| Web SDK | `bindings/web/build.bat` 编译 WASM 和 TypeScript，打包并校验到 `build/windows-sdk/` |
| Native C++ SDK | `tools/windows/build-native-sdk.bat` 编译 Release 静态库，传 `vulkan` 改用 `vulkan-debug` 预设 |

编译脚本返回构建退出码。CPU 测试仍用 `ctest` 运行。Web SDK 消费者脚本会打印构建目录，将其传给 `tests/gpu/web-sdk-consumer.mjs` 或 `tests/gpu/gaussian-ply.mjs`。

## Native Core

当前构建依赖 CMake 3.21+、Ninja 和支持 C++20 的编译器（如较新版本的 MSVC、GCC 或 Clang）。Windows 使用 MSVC 时先启动 Visual Studio Developer PowerShell 或 Native Tools Command Prompt，再运行命令。

数学依赖使用 GLM 1.0.1 header-only target。CMake FetchContent 下载固定发行档案并校验 SHA-256。离线构建可通过 `-DFETCHCONTENT_SOURCE_DIR_GLM=<本地已校验的 GLM 1.0.1 源码目录>` 提供同一版本。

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

Native 预设同时构建 `gaussian-reference`。在 Windows 的 Release 构建中可生成实际 CPU Reference 图像及 JSON 统计。

```powershell
New-Item -ItemType Directory -Force build/verification | Out-Null
& build/native-release/samples/gaussian-reference/gaussian-reference.exe build/verification/gaussian-reference.ppm | Tee-Object -FilePath build/verification/gaussian-reference.json
```

PPM 仅在输出阶段从线性 RGB 转换到 sRGB。JSON 统计包括输入/可见 Gaussian、Tile Reference 数量、Tile 总数和显示像素的 FNV-1a checksum。运行 Gaussian ABI 浏览器测试时若该 JSON 存在，脚本自动核对 Native 与 WASM 的 CPU Reference 统计及图像校验和。[参考渲染契约](gaussian-reference.md)定义数学参数与各阶段数据。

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

## 浏览器 WebGPU

使用固定版本 Emscripten 4.0.20（emsdk tag `4.0.20`，commit `e4fe26ef59168ff44f4c23c466e497bf60b3411e`）。CMake 使用其自带的 `--use-port=emdawnwebgpu`，该 remote port 锁定 Dawn `v20251002.162335` 并验证下载 SHA-512。更换工具链前更新 ADR 和测试。

在已获取 emsdk 4.0.20 的目录中安装并激活 SDK。

```sh
./emsdk install 4.0.20
./emsdk activate 4.0.20
source ./emsdk_env.sh
```

Windows 在命令提示符中使用 `emsdk.bat install 4.0.20`、`emsdk.bat activate 4.0.20` 和 `emsdk_env.bat`。确认当前 shell 的 `EMSDK` 指向该版本，`emcc --version` 显示 4.0.20。

返回 HRender 仓库根目录，运行 CMake 预设。

```sh
cmake --preset web-release
cmake --build --preset web-release
python -m http.server 8000 --directory build/web-release/samples
```

浏览器访问 `http://localhost:8000/engine-diagnostics/engine-diagnostics.html` 查看 Engine 与异步 GPU Capture，或 `http://localhost:8000/gaussian-renderer/gaussian-renderer.html` 查看完整 GPU Gaussian 渲染。其他示例为 `hello-triangle/hello-triangle.html`、`hello-compute/hello-compute.html`、`gaussian-abi/gaussian-abi.html`、`gaussian-preprocess/gaussian-preprocess.html`（相同 localhost 地址）。WebGPU 需要 HTTPS 或可信任的 localhost。示例通过 `window.hrenderResult` 和页面状态报告实际 GPU 读回校验结果。

### 硬件 GPU 自动验证

需要 Node.js 22+、安装好的 Chromium 系浏览器和支持 WebGPU 的实际 GPU。脚本启动独立浏览器 profile 及临时 localhost HTTP 服务，通过 Chrome DevTools Protocol 取得渲染结果。

```powershell
node tests/gpu/hello-triangle.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe'
node tests/gpu/hello-compute.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe'
node tests/gpu/gaussian-abi.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe'
node tests/gpu/gaussian-preprocess.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe'
node tests/gpu/gaussian-renderer.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe'
node tests/gpu/engine-diagnostics.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe'
```

Hello Triangle 覆盖初始 640×360、resize 384×256、销毁后重新加载、显式 GPUDevice.destroy 和 WebGPU 不可用错误。Hello Compute 覆盖零工作组、单元素、63/64/65 边界、多工作组和三维 Dispatch，以精确 u32 CPU 参考比较每次 GPU 运算结果和保护区，并记录浏览器原生 WebGPU Dispatch、Copy、Submit、Map 调用顺序。Gaussian ABI Probe 验证六种 C++/WGSL 打包类型的所有命名字段及两条记录的 array stride，输出逐位 GPU 校验和 WASM CPU Reference 统计。GPU Preprocess 对照 CPU 的投影、可见性、bounds、Count、Offsets、Emit，覆盖多级 Scan、容量溢出和重复帧。

GPU Gaussian Renderer 覆盖完整 GPU 排序、Tile Range、线性 RGBA32Float 与实际 Canvas RGB8 像素对照，包含稳定等键顺序、错误帧保护及重复渲染。Engine + Diagnostics 覆盖无读回的普通帧、资源复用、相机更新、Resize、跨代际 capture、字段及预算验证、GPU counters、错误传播、取消、dispose 和真实设备丢失。报告和截图写入 `build/verification/`。脚本拒绝软件 fallback，CI 的 WASM job 验证构建，硬件 GPU integration 独立执行。见 [Engine + Diagnostics 实机记录](validation/engine-diagnostics.md)、[完整 GPU Renderer](validation/gaussian-renderer.md)、[Hello Triangle](validation/hello-triangle.md)与 [Hello Compute](validation/hello-compute.md)。

## 构建配置

| 配置项 | 当前实现 |
|---|---|
| `HRENDER_ENABLE_WEBGPU` | 启用浏览器 WebGPU 后端，要求固定 SDK |
| `HRENDER_ENABLE_VULKAN` | 启用 Vulkan 1.2 后端，`vulkan-debug` 预设默认开启 |
| `HRENDER_BUILD_WEB_SDK` | 构建 Web SDK 的 WASM 模块，`web-release` 预设默认开启 |
| `HRENDER_BUILD_SAMPLES` | Native 构建 Gaussian Reference，WebGPU 构建 Hello Triangle、Hello Compute、Gaussian ABI Probe、GPU Preprocess、GPU Gaussian Renderer 与 Engine Diagnostics |
| `HRENDER_BUILD_TESTS` | Native Core / RHI 单元测试 |

Native 构建提供 CPU Gaussian Reference 和可选的 Vulkan 1.2 后端。OpenGL / GLES 和完整 Compute Profile 处于 Planned 状态。浏览器 WebGPU 提供完整 GPU Gaussian 渲染、Engine 与 Diagnostics，Web SDK 通过 GitHub Releases 分发。

## Native Vulkan

配置前安装 Vulkan SDK，将 `naga-cli 27.0.0` 和 SDK 的 `spirv-val` 加入 PATH，并准备 Python 3。Naga CLI 使用 MIT 或 Apache-2.0 许可证，SPIRV-Tools 使用 Apache-2.0。构建将仓库内的 WGSL 编译并校验为 SPIR-V。

```powershell
cmake --preset vulkan-debug
cmake --build --preset vulkan-debug
ctest --preset vulkan-debug

$env:VK_INSTANCE_LAYERS = 'VK_LAYER_KHRONOS_validation'
& build/vulkan-debug/samples/hello-triangle/hello-triangle.exe
& build/vulkan-debug/samples/hello-compute/hello-compute.exe
& build/vulkan-debug/vulkan-gaussian-renderer.exe
& build/vulkan-debug/vulkan-engine-diagnostics.exe
& build/vulkan-debug/vulkan-viewer.exe --smoke
```

上面的 CTest 运行 Native 契约测试。GPU 示例需要可用的 Vulkan 硬件，`VK_INSTANCE_LAYERS` 需要已安装 Khronos 验证层。Viewer 可通过命令行传入 PLY 路径，或者用内置场景启动。左键拖动旋转，右键或中键拖动平移，滚轮缩放。

```powershell
& build/vulkan-debug/vulkan-viewer.exe 'path/to/scene.ply'
& build/vulkan-debug/vulkan-viewer.exe --offscreen 'path/to/20240324_kouen2.ply'
```

离屏模式在 1080p 运行固定相机路径并输出 GPU 统计与帧率。[Vulkan 实机记录](validation/vulkan.md)

## Web SDK 与独立消费验证

完成 web-release 构建后，在同一 emsdk 环境中使用 Python 3.11、Node 22 和 npm 执行以下命令。每次更换 tarball 时使用新的消费者目录，避免复用旧安装。

```sh
npm ci --prefix bindings/web
npm run build --prefix bindings/web
python tools/package_web_sdk.py pack --candidate --out build/sdk-candidate
python tools/package_web_sdk.py verify --out build/sdk-candidate
python tools/prepare_sdk_consumer.py build/sdk-candidate/hrender-web-0.2.0.tgz
cd build/sdk-consumer
npm install --ignore-scripts --no-package-lock
npm run build
cd ../..
node tests/gpu/web-sdk-consumer.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe' build/sdk-consumer
```

复现正式发行包时，从干净的 `v0.2.0` 标签重新构建 WASM 和 TypeScript。打包与验证时省略 `--candidate` 和 `--out`，使用 `dist/v0.2.0/hrender-web-0.2.0.tgz` 重做独立消费测试。发布页提供同版本的 `.tgz`、`.manifest.json` 和 `.sha256` 文件。校验时以可信渠道取得的 SHA-256 为准。浏览器测试报告与截图位于 `build/verification/`。[SDK 下载与校验文件](https://github.com/MRYangY/hrender/releases/tag/v0.2.0)

真实 PLY 验收使用相同的独立消费者目录。先下载并固定 [kouen2 的原始 PLY](https://wakufactory.sakura.ne.jp/assets/ply/20240324_kouen2.ply)，然后运行以下命令。脚本在加载完整模型前核对它的 SHA-256，验收 Chrome + RTX 3060 上 1920×1080 固定路径的稳态帧率。

```powershell
$env:HRENDER_KOUEN2_PLY = (Resolve-Path 'build/verification/20240324_kouen2.ply').Path
node tests/gpu/gaussian-ply.mjs 'C:/Program Files/Google/Chrome/Application/chrome.exe' build/sdk-consumer
```
