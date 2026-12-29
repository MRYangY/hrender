# HRender 路线图

v0.1.0 Foundation 的发布状态以 [GitHub Release](https://github.com/MRYangY/hrender/releases/tag/v0.1.0) 为准。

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

源码标签指向 `9c5338f`。[Native CI](https://github.com/MRYangY/hrender/actions/runs/52207751794) 与 [Web CI](https://github.com/MRYangY/hrender/actions/runs/52207751957) 均通过。Chrome 159 / RTX 3060 实机通过 7 组测试，独立消费者通过 10 个场景，3,072 个像素的最大误差为 4.18×10⁻⁷ 以内。三个公开下载文件均已回下载并核对 SHA-256。

## v0.2.0 WebGPU 真实 Gaussian 场景

- 未压缩 Graphdeco 与 Scaniverse PLY、SH0–SH3，公开 SDK URL 和文件入口。
- 以完整 `kouen2` 作为 Lab 06 与独立 SDK 消费者的共同验收资产。
- Chrome 159 / RTX 3060 的 [1080p 验证记录](docs/validation/gaussian-ply.md)。

## 后续里程碑（Planned）

| 版本 | 方向 |
| --- | --- |
| v0.3 | Vulkan 后端、Native Viewer、跨后端一致性 |
| 后续 | Mesh / PBR / IBL、压缩 Gaussian 资产、GPU 优化 |
| v0.4 | OpenGL / GLES Compute Profile、Android |
| v0.5 | Mesh 与 Gaussian 混合渲染、动态 Gaussian |
| v0.6+ | OpenXR、双目渲染、Agent 可观测接口、工具集成 |

详细目标和验收条件见[总体纲领](docs/00-HRender-Project-Charter.md)与[引擎架构](docs/01-HRender-Engine-Architecture.md)。
