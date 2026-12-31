# HRender

面向实时图形研究与实验的跨平台、可扩展渲染引擎。

[English](README.md)

## 项目状态

已提供 C++20 Core 库、RHI 和浏览器 WebGPU 后端，并实现完整 GPU Gaussian 渲染流水线（Projection/Cull、Tile Count、分层 Exclusive Scan、Emit、稳定双键 Radix Sort、Tile Range、Tile Raster 和 GPU Canvas 呈现）。公共 C++ Engine 提供资源代际管理、Resize、帧统计及有界异步 GPU Capture。[Web SDK](bindings/web/README.md) 可通过 WASM 加载 Graphdeco 和 Scaniverse 的未压缩 3DGS PLY，并在 WebGPU 上求值 SH0–SH3。参见[独立消费者示例](samples/web-sdk-consumer)与[构建指南](docs/build-guide.md)。

## 构建与测试

Vulkan 1.2 提供原生离屏渲染和 Windows 交换链呈现。Windows Viewer 支持从本地打开 Gaussian PLY，并用鼠标旋转、平移和缩放。[Vulkan 构建与复测](docs/build-guide.md#native-vulkan)

需要 CMake 3.21 或更高版本、Ninja 和支持 C++20 的编译器。

```sh
cmake --preset native-debug
cmake --build --preset native-debug
ctest --preset native-debug
```

Release 构建及 CMake 集成方式见[构建指南](docs/build-guide.md)。

Native `gaussian-reference` 示例可输出 CPU 渲染的 PPM 图像和各阶段统计。[Gaussian Reference 契约](docs/gaussian-reference.md)记录数学约定、CPU 渲染规则与校验方式。

## 浏览器示例

激活 Emscripten 4.0.20 后构建示例，并启动本地 HTTP 服务。

```sh
cmake --preset web-release
cmake --build --preset web-release
python -m http.server 8000 --directory build/web-release/samples
```

- `http://localhost:8000/hello-triangle/hello-triangle.html` — 图形渲染、Canvas resize 和 GPU 像素校验。
- `http://localhost:8000/hello-compute/hello-compute.html` — 两个存在 GPU 数据依赖的 Compute Pass，逐项对照七种输入长度的 CPU 参考结果。
- `http://localhost:8000/gaussian-abi/gaussian-abi.html` — 在真实 WebGPU 上读取 WGSL 结构字段，逐位验证 Gaussian ABI。
- `http://localhost:8000/gaussian-preprocess/gaussian-preprocess.html` — 真实 GPU 预处理与分层 Scan，逐阶段对照 CPU 参考并检查容量和异常路径。
- `http://localhost:8000/gaussian-renderer/gaussian-renderer.html` — 完整硬件 GPU Gaussian 渲染，稳定排序、Tile Range、全像素对照与真实 Canvas 图像。
- `http://localhost:8000/engine-diagnostics/engine-diagnostics.html` — 真实 Engine 资源复用、Resize、有界帧提交、帧统计和异步 GPU 捕获。

六个浏览器示例均已在 NVIDIA GeForce RTX 3060 与 Chrome 上通过实机验证，详见 [Engine + Diagnostics](docs/validation/engine-diagnostics.md)、[完整 GPU Renderer](docs/validation/gaussian-renderer.md)、[GPU Preprocess](docs/validation/gaussian-preprocess.md)、[Gaussian Reference 与 ABI](docs/validation/gaussian-reference.md)、[Hello Triangle](docs/validation/hello-triangle.md)、[Hello Compute](docs/validation/hello-compute.md)和[构建指南](docs/build-guide.md)。

## 架构与路线图

- [项目总体纲领](docs/00-HRender-Project-Charter.md)
- [引擎技术架构](docs/01-HRender-Engine-Architecture.md)
- [RHI 契约](docs/rhi-contract.md)
- [GPU Preprocess 契约](docs/gpu-preprocess.md)
- [GPU Gaussian Renderer 契约](docs/gpu-gaussian-renderer.md)
- [Engine + Diagnostics 契约](docs/engine-diagnostics.md)
- [后端能力](docs/backend-capabilities.md)
- [开发路线图](ROADMAP.md)
- [架构决策记录](docs/adr/)
- [变更记录](CHANGELOG.md)

[3DGS Rendering Lab](https://github.com/MRYangY/3dgs-rendering-lab) 是首个计划接入的应用。HRender 独立构建，规划中的 Native 与 Web SDK 共享 C++ 核心。

## 许可证

[MIT](LICENSE)。
