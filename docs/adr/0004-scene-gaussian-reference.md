# ADR 0004 — Scene、Gaussian CPU Reference 与 Shader ABI

状态：Accepted

日期：2026-12-23

## 决策

- 采用 GLM 的右手数学类型与显式 RH_ZO 投影，相机局部 -Z、Y up、左上逻辑图像原点和像素中心规则统一。逻辑 Scene 采用 asset/instance ID 与规范 Gaussian，Snapshot 展开世界中心与协方差。
- 使用确定性生成 Fixture 及可逐阶段检查的完整 CPU Reference（Projection/Cull、Count、Scan、Emit、Sort、Range、Raster）。CPU 使用高精度中间值并保留 f32 ABI 记录，按正深度、稳定 tie order 与前向 alpha 合成建立 GPU 参考。容量超限返回明确错误。
- 定义 Gaussian Shader ABI v1 的六种 packed C++/WGSL 类型，通过 static_assert、明确 pack 函数以及真实 WebGPU bitwise Probe 验证字段、矩阵布局和 array stride。
- Native 示例输出 CPU 渲染图像和统计，WASM 使用同一 C++ Scene/Reference；GPU 验证范围为实际 Shader ABI 读取，GPU Gaussian kernels 随后实现。

## 依赖与许可

GLM 固定 1.0.1 header-only，采用 MIT 许可选项。来源为 https://github.com/g-truc/glm/tree/1.0.1，锁定发行档案为 `https://codeload.github.com/g-truc/glm/tar.gz/refs/tags/1.0.1`，SHA-256 `9f3174561fd26904b23f0db5e560971cbf9b3cbda0b280f04d5c379d03bf234c`。原始许可证在 GLM `copying.txt`。后续 SDK 发行随实际分发内容包含所需第三方许可证及 notices。

详细数值及布局约定见 [Gaussian Reference](../gaussian-reference.md) 和 [Shader ABI](../shader-abi.md)。
