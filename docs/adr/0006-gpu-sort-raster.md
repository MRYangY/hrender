# ADR 0006 — 稳定 GPU Radix Sort、Tile Raster 和呈现

状态：Accepted

日期：2026-12-23

## 决策

- 使用 4-bit LSD stable radix，secondary depth key 八轮后 primary tile key 八轮。workgroup histogram 采用 atomic 计数，局部 rank 按原始 lane 顺序显式计算，digit-major histogram 通过通用分层 GPU Scan 获得全局 offset，Scatter 保持 record payload 与 tie order。
- 每 Tile 通过 sorted prefix binary search 生成半开 range，并由独立 128-lane workgroup 对该 Tile 有效像素进行 front-to-back Gaussian raster。RGBA32Float 输出保存线性 RGB 与 T，作为 CPU Reference 数值对照目标。
- 扩展 RHI 最小独立 Texture、write-only Storage Texture、unfiltered Sampled Texture 与 Buffer-to-Texture Copy。Display 独立执行 GPU sRGB 打包，并直接复制到 Canvas preferred RGBA/BGRA Texture。
- sort 从 GPU Preprocess status 获取 active prefix，所有工作按配置容量 guarded dispatch，错误标志跨阶段传播；错误帧的 Display 输出背景。提交后的显式诊断才映射 GPU 真实数据。

## 影响

HRender 在浏览器 WebGPU 上具备完整 GPU Gaussian pipeline。后续性能专题可优化 workgroup rank 和 raster 数据复用；Engine + Diagnostics 将完善输入更新、帧统计、有界异步 capture 和 SDK 生命周期。Shader ABI v1 既有结构保持兼容，新增状态标志与 Radix/Display 参数见[Shader ABI](../shader-abi.md)。实机数值与排序对照见[验证记录](../validation/gaussian-renderer.md)。
