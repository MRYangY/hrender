# ADR 0001 — 引擎工程基线

状态：Accepted

日期：2026-12-23

## 背景

HRender 将通用渲染、GPU 算法和平台基础设施沉淀为独立引擎供应用消费。项目初期需要一个可以本地构建、测试和逐步扩展的最小工程。

## 决策

- 采用 C++20、CMake 和 Ninja 作为基础工具链，Native 与 Web 共享 C++ 核心。
- 工程当前提供 `hrender::core` 与应用入口 `hrender::hrender`。随着真实模块实现增加 RHI、Renderer 及后端 target。
- Native Core CI 执行独立构建与单元测试。后续为真实 WebGPU 和其他后端增加独立验证。
- WebGPU / WGSL 为第一阶段技术路线，Vulkan 为第二后端；Emscripten / Emdawnwebgpu 及其他依赖在对应实现阶段固定版本。
- 使用 MIT 许可证和 SemVer，当前 `0.1.0` 为未发布的目标版本。

## 影响

Core 可以在没有 GPU SDK 的环境独立构建和测试。新增后端时需要记录实际工具链版本、资源与 Shader 契约、能力要求与实机验证结果。

参考 [项目总体纲领](../00-HRender-Project-Charter.md)及[引擎技术架构](../01-HRender-Engine-Architecture.md)。
