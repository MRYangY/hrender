# 后端能力

| 能力 | Browser WebGPU | Native WebGPU / GL / GLES |
|---|---|---|
| Device / Adapter / Queue | Implemented | Planned |
| Canvas Surface / resize | Implemented | Planned |
| Vertex Buffer / WGSL graphics pipeline | Implemented | Planned |
| TriangleList render pass / queue submission | Implemented | Planned |
| Surface Texture copy / mapped readback | Implemented | Planned |
| Storage Buffer / read-only & read-write bindings | Implemented，Hello Compute 已验证 | Planned |
| Compute Pipeline / Compute Pass / XYZ dispatch | Implemented，Hello Compute 已验证 | Planned |
| Buffer-to-buffer copy / ranged mapped readback | Implemented，Hello Compute 已验证 | Planned |
| Hierarchical GPU Exclusive Scan (u32) | Implemented，三层分块及容量溢出已验证 | Planned |
| Gaussian Projection / Cull / Tile Count / Scan / Emit | Implemented，真实 GPU 逐阶段对照已验证 | Planned |
| RGBA32Float write-only storage texture / unfiltered sampled texture | Implemented，Gaussian 实机验证 | Planned |
| GPU Buffer-to-Texture Canvas display / texture readback | Implemented，Gaussian 实机验证 | Planned |
| Stable radix sort / tile ranges / tile raster | Implemented，完整 GPU Gaussian 实机验证 | Planned |
| Engine resource generations / resize / camera-only update | Implemented，真实 GPU 生命周期验证 | Planned |
| Nonblocking submission and bounded asynchronous Debug Capture | Implemented，逐 Pass 字段对照已验证 | Planned |
| GPU visible/reference counters on request / CPU encoding timings | Implemented，真实 GPU 数值对照 | Planned |
| GPU timestamp queries | Unsupported in current profile | Planned |
| Sampler / Indexed drawing | Planned | Planned |
| Device-lost error reporting | Implemented，显式 GPUDevice.destroy 已验证 | Planned |
| Graphics / Compute Profile 全部能力 | Planned | Planned |

WebGPU 的当前能力由设备实际报告的 `maxBufferSize`、`maxTextureDimension2D`、`maxStorageBufferBindingSize`、`maxStorageBuffersPerShaderStage`、`minStorageBufferOffsetAlignment`、`maxComputeInvocationsPerWorkgroup`、`maxComputeWorkgroupSizeX/Y/Z`、`maxComputeWorkgroupsPerDimension`、`maxComputeWorkgroupStorageSize`、`maxStorageTexturesPerShaderStage`、`maxSampledTexturesPerShaderStage` 和 adapter 描述组成。浏览器首选 Canvas format 为 RGBA8Unorm 或 BGRA8Unorm。当前 Compute 支持 group 0 Storage Buffer、RGBA32Float write-only Storage Texture、未过滤 sampled Texture。Uniform Buffer、Indirect Dispatch 和完整 Compute Profile 继续规划。

Native 构建可使用 Core 与 RHI 公共类型，对尚未编译的后端返回明确 Unsupported。GPU 验证步骤见[构建指南](build-guide.md)。

共享 C++ Scene 与 CPU Gaussian Reference 已在 Native 和 WASM 验证，Gaussian Shader ABI v1 已通过真实 WebGPU Probe。GPU Gaussian Preprocess、Sort/Range/Raster、实际 Canvas 呈现与公共 Engine/Diagnostics 均完成硬件验证。

## Vulkan 1.2

| 能力 | 当前验证 |
|---|---|
| Device、Queue、Vertex Buffer、TriangleList、计算绑定和 XYZ dispatch | Hello Triangle 与 Hello Compute 实机通过 |
| 离屏 Surface、Windows Surface、交换链、Resize | Windows Viewer 实机通过 |
| 按范围读回、稳定 Radix Sort、Scan、Gaussian 渲染与色彩转换 | 与 CPU Reference 的阶段和像素对照通过 |
| PLY 和 SH0–SH3、帧生命周期和有界异步 Capture | Engine Diagnostics 与真实 PLY 实机通过 |
| 任意运行时 WGSL | 构建时编译仓库内 shader，其余 WGSL 返回 Unsupported |
| Device lost | RHI 错误映射已实现，硬件故障注入未验证 |

设备能力来自实际 Vulkan limits。[Vulkan 实机记录](validation/vulkan.md)
