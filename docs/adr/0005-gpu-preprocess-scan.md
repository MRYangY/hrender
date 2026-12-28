# ADR 0005 — GPU Gaussian Preprocess 与分层 Scan

状态：Accepted

日期：2026-12-23

## 决策

- 复用 Gaussian Shader ABI v1 与 RHI，在 Renderer 层实现 Projection/Cull、Tile Count 和 Emit，通用 GPU Exclusive Scan 独立置于 `hrender::compute`。准备阶段上传规范世界数据与 camera/params，缓存 Pipeline、ResourceSet 与 Buffer。
- 采用 128-lane Blelloch workgroup scan、递归 block sums 及下行 carry。跨层依赖由独立 GPU Compute Pass 保证，N+1 terminal offset 与 total 由 GPU finalize 写入。
- 使用饱和 u32 加法及 atomic OR 状态标志；容量为请求预算、保守 tile 上界和设备存储限制的最小值。Emit 消费 GPU offsets 与 status，在错误帧停止写入并验证自身的目标区间。
- CPU Double Reference 保持独立，GPU f32 结果按明确浮点容差对照，离散数据在所选用例中精确一致，GPU 发出的 depthKey 与 GPU 投影记录逐位匹配。诊断只在完整命令录制后读回。

## 影响

GPU resident 输出可用于后续稳定 radix sort、tile range 与 raster，无需 CPU 中间同步。复用同一准备帧不会重新创建 GPU 资源，camera/scene/settings 更新时可重新准备；更高级的脏标记与容量扩展随 Engine 阶段演进。详见 [GPU Preprocess](../gpu-preprocess.md) 和 [实机验证](../validation/gaussian-preprocess.md)。
