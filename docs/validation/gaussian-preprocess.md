# GPU Gaussian Preprocess 实机逐阶段验证

日期：2026-12-23

阶段：v0.1.0 GPU Preprocess

## 环境

| 项目 | 实测值 |
|---|---|
| 操作系统 | Windows |
| GPU | NVIDIA GeForce RTX 3060（Ampere） |
| GPU 驱动 | 32.0.15.8180 |
| 浏览器 | Chrome 159.0.8154.108 |
| WebGPU adapter | vendor=nvidia，architecture=ampere，isFallbackAdapter=false |
| Emscripten / Emdawnwebgpu | 4.0.20 / v20251002.162335 |
| Scan workgroup size | 128 |

## GPU Preprocess 与 CPU Reference 对照

将规范 Gaussian Snapshot、Camera 与 RenderParams 上传 Storage Buffer，GPU 连续执行 Projection/Cull、Tile Count、分层 Exclusive Scan 和 Emit。随后将实际 GPU projected、counts、offsets、references 及 status Copy 至同一 staging buffer，统一提交完成后读回。CPU Reference 在测试中单独计算期望数据，不向 GPU 路径提供中间结果。

| 用例 | Gaussian 数 | 可见数 | 引用容量 | GPU total | Scan 层数 | flags | 结果 |
|---|---:|---:|---:|---:|---:|---|---|
| fixture-repeat（两次录制） | 18 | 13 | 5400 | 497 | 1 | 0 | PASS |
| rotated-irregular | 18 | 14 | 2970 | 335 | 1 | 0 | PASS |
| analytic-culling | 9 | 4 | 819 | 115 | 1 | 0 | PASS |
| empty | 0 | 0 | 0 | 0 | 0 | 0 | PASS |
| all-culled | 129 | 0 | 21285 | 0 | 2 | 0 | PASS |
| multilevel-16385 | 16385 | 12767 | 98310 | 51068 | 3 | 0 | PASS |
| capacity-10 | 18 | 13 | 10 | 10 | 1 | 0x1 | PASS |
| capacity-zero | 18 | 13 | 0 | 0 | 1 | 0x1 | PASS |
| numeric-error | 1 | 0 | 300 | 0 | 1 | 0x2 | PASS |

对正常用例，visible flag、Gaussian ID、像素 Bounds、Tile Count、N+1 Offsets、Emit 的 Tile ID 与 Gaussian ID、reserved/padding 全部逐项一致。GPU Emit 的 depthKey 与其 GPU 投影记录逐位一致，和 CPU Reference 的正深度误差符合下表容差。通过 GPU conic 的逆矩阵恢复屏幕 covariance 与 CPU 参考进一步比较。

| 浮点字段 | 绝对/相对容差 | 最大实测绝对误差 |
|---|---|---:|
| Projection center（px） | `0.002 + 2e-6×max(abs(x),abs(y))` | 1.52587890625e-5 |
| Conic | `2e-6 + 3e-4×max(abs(x),abs(y))` | 2.384185791015625e-7 |
| 逆 Conic 恢复的 covariance（px²） | `0.005 + 4e-4×max(abs(x),abs(y))` | 9.765625e-4 |
| Depth | `1e-6 + 2e-6×max(abs(x),abs(y))`，key 差异 ≤8 ULP | 最大 1 ULP |

等深条目的 Emit 顺序与 CPU Reference 一致。默认 Fixture 复用同一准备帧两次，完整诊断 Buffer 的字节输出一致。16,385 个 Gaussian 的用例跨越 `128²`，GPU 三层 Scan 并产生 51,068 条有效引用。两次容量失败断言 Offset 饱和、CPU Reference 返回 CapacityExceeded 且所有物理 Reference 记录保持零值；numeric-error 用有限但无法表示的投影协方差验证 GPU 错误标志，Count/Offsets 为 0 且全部引用保持零值。

## 独立 GPU Scan 对照

| 用例 | Count 数量 | GPU total | 层数 | flags | 结果 |
|---|---:|---:|---:|---|---|
| scan-0 | 0 | 0 | 0 | 0 | PASS |
| scan-1 | 1 | 5 | 1 | 0 | PASS |
| scan-127 | 127 | 1016 | 1 | 0 | PASS |
| scan-128 | 128 | 1023 | 1 | 0 | PASS |
| scan-129 | 129 | 1026 | 2 | 0 | PASS |
| scan-16385 | 16385 | 131082 | 3 | 0 | PASS |
| scan-u32-exact | 2 | 4294967295 | 1 | 0 | PASS |
| scan-u32-overflow | 129 | 4294967295 | 2 | 0x1 | PASS |
| scan-budget-overflow | 4 | 6 | 1 | 0x1 | PASS |

九组独立 Scan 比较全部 16,914 个 N+1 offset word。正常用例精确匹配 `exclusiveScan` CPU 参考；容量失败用例对照 CPU CapacityExceeded 和独立的 uint64 饱和参考，验证即使总数超出 u32 上限也没有回绕。

## GPU 原生调用与回归

18 组用例共执行 19 次 GPU 命令提交（Fixture 重复录制一次）。浏览器实际 WebGPU API 观测为 77 次 Dispatch、78 次 Copy、19 次 Submit、19 次 `mapAsync`，每一轮均在所有计算与诊断 Copy 完成录制之后进行一次 Submit 和一次 Map。分层 Scan 各层 dispatch 顺序与期望精确匹配。无意外 JavaScript 异常或 WebGPU validation error，软件 fallback 检查通过。

Native Debug 与 Release CTest 各通过 10/10，WASM `web-release` 构建通过。已有 Hello Triangle、Hello Compute、Gaussian Shader ABI 的真实 GPU 回归均通过。

```powershell
node tests/gpu/gaussian-preprocess.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe'
```

完整实际测试报告位于 `build/verification/gaussian-preprocess-report.json`，真实浏览器截图位于 `build/verification/gaussian-preprocess.png`。GPU Preprocess 的数学、状态标志、调度和资源绑定契约见 [GPU Preprocess](../gpu-preprocess.md)。
