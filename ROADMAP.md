# HRender 路线图

当前里程碑为 v0.1.0 Foundation，版本尚未发布。

## v0.1.0 Foundation

- [x] Repository Bootstrap：架构基线、README、LICENSE、AGENTS、ADR、CMake、Native Core 单元测试入口。
- [ ] Core / RHI + WebGPU：Device / Surface、资源、命令、真实 Hello Triangle。
- [ ] Compute：Storage Buffer、Dispatch、Copy / Readback、Hello Compute。
- [ ] Scene + CPU Reference：数学约定、Gaussian fixture、CPU reference、Shader ABI。
- [ ] GPU preprocess：Projection / Cull、Tile Count、Scan、Emit。
- [ ] GPU sort / raster：稳定 Radix Sort、Range、Tile Raster、与 CPU Reference 对照。
- [ ] Engine + Diagnostics：资源生命周期、resize、帧统计、异步 capture。
- [ ] Web SDK：WASM / TypeScript Binding、独立消费者示例、manifest 与校验。
- [ ] Real GPU Release：真实设备端到端验证、版本与哈希、发布 v0.1.0。

## 后续里程碑（Planned）

| 版本 | 方向 |
| --- | --- |
| v0.2 | Vulkan 后端、Native Viewer、跨后端一致性 |
| v0.3 | Mesh / PBR / IBL、真实 Gaussian 资产、GPU 优化 |
| v0.4 | OpenGL / GLES Compute Profile、Android |
| v0.5 | Mesh 与 Gaussian 混合渲染、动态 Gaussian |
| v0.6+ | OpenXR、双目渲染、Agent 可观测接口、工具集成 |

详细目标和验收条件见[总体纲领](docs/00-HRender-Project-Charter.md)与[引擎架构](docs/01-HRender-Engine-Architecture.md)。
