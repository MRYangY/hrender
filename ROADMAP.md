# HRender 路线图

当前发布版本为 **v0.2.0**。[GitHub Releases](https://github.com/MRYangY/hrender/releases)

## v0.1.0 Foundation

- [x] Repository Bootstrap：架构基线、README、LICENSE、AGENTS、ADR、CMake、Native Core 单元测试入口。
- [x] Core / RHI + WebGPU：Device / Surface、资源、命令、真实 Hello Triangle（[实机验证记录](docs/validation/hello-triangle.md)）。
- [x] Compute：Storage Buffer、Compute Pipeline / ResourceSet、Dispatch、Copy / Readback、Hello Compute（[实机验证记录](docs/validation/hello-compute.md)）。
- [x] Scene + CPU Reference：数学约定、Gaussian Fixture、完整 CPU Reference、Shader ABI（[正确性验证记录](docs/validation/gaussian-reference.md)）。
- [x] GPU preprocess：Projection / Cull、Tile Count、分层 Exclusive Scan、Emit（[真实 GPU 逐阶段验证](docs/validation/gaussian-preprocess.md)）。
- [x] GPU sort / raster：稳定 Radix Sort、Tile Range、Tile Raster、GPU Canvas 完整渲染（[真实 GPU 逐阶段验证](docs/validation/gaussian-renderer.md)）。
- [x] Engine + Diagnostics：资源生命周期、Resize、帧统计、有界异步 Debug Capture（[真实 GPU 验证记录](docs/validation/engine-diagnostics.md)）。
- [x] Web SDK：WASM / TypeScript Binding、独立消费者示例、manifest 与校验。
- [x] Real GPU Release：真实设备端到端验证、版本与哈希、发布 v0.1.0。

`v0.1.0` 标签指向 `2cb1b7c`。历史验证记录中的 Native CI 与 Web CI 均在 `9c5338f` 上通过。Chrome 159 / RTX 3060 实机通过 7 组测试，独立消费者通过 10 个场景，3,072 个像素的最大误差在 4.18×10⁻⁷ 以内。三个发布文件均已下载并核对 SHA-256。[v0.1.0 发布页](https://github.com/MRYangY/hrender/releases/tag/v0.1.0) · [Native CI](https://github.com/MRYangY/hrender/actions/runs/52207751794) · [Web CI](https://github.com/MRYangY/hrender/actions/runs/52207751957)

## v0.2.0 WebGPU 真实 Gaussian 场景

`v0.2.0` 标签指向 `393446c`。Web SDK 的 tarball、manifest 和 SHA-256 校验文件均已发布。[v0.2.0 发布页](https://github.com/MRYangY/hrender/releases/tag/v0.2.0)

- 未压缩 Graphdeco 与 Scaniverse PLY、SH0–SH3，公开 SDK URL 和文件入口。
- 以完整 `kouen2` 作为 Lab 06 与独立 SDK 消费者的共同验收资产。
- Chrome 159 / RTX 3060 的 [1080p 验证记录](docs/validation/gaussian-ply.md)。

## v0.3 Vulkan 与 Native Viewer

- Vulkan 1.2 后端支持同一套 Gaussian GPU 流水线、离屏目标与 Windows 交换链。Windows Viewer 可加载本地 PLY 并用鼠标操作相机。
- RTX 3060 实机已验证基础图形与计算、阶段和像素对照、Engine Diagnostics、SH0–SH3 与真实 `kouen2` 场景。跨后端误差与覆盖边界见 [Vulkan 实机记录](docs/validation/vulkan.md)。
- Windows 提供 Viewer 一键编译启动、各测试项目的编译入口和独立 SDK 编译脚本。[Windows 批处理入口](docs/build-guide.md#windows-批处理入口)

## 后续里程碑（Planned）

| 版本 | 方向 |
| --- | --- |
| 后续 | Mesh / PBR / IBL、压缩 Gaussian 资产、GPU 优化 |
| v0.4 | OpenGL / GLES Compute Profile、Android |
| v0.5 | Mesh 与 Gaussian 混合渲染、动态 Gaussian |
| v0.6+ | OpenXR、双目渲染、Agent 可观测接口、工具集成 |

详细目标和验收条件见[总体纲领](docs/00-HRender-Project-Charter.md)与[引擎架构](docs/01-HRender-Engine-Architecture.md)。
