# 完整 GPU Gaussian Renderer 实机验证

日期：2026-12-23

阶段：v0.1.0 GPU Sort / Raster

## 环境

| 项目 | 实测值 |
|---|---|
| GPU | NVIDIA GeForce RTX 3060（Ampere） |
| GPU 驱动 | 32.0.15.8180 |
| 操作系统 / 浏览器 | Windows / Chrome 159.0.8154.108 |
| WebGPU adapter | vendor=nvidia，architecture=ampere，isFallbackAdapter=false |
| 工具链 | Emscripten 4.0.20 / Emdawnwebgpu v20251002.162335 |
| Radix | 4-bit LSD，最多 16 digit passes |
| Raster | 128-lane workgroup / Tile，RGBA32Float 线性 RGB+T Texture |

## 实际 GPU 排序与渲染

| 用例 | 输入数 | 有效引用数 | Radix 轮数 | Tile 数 | 像素数 | Flags | 验证 |
|---|---:|---:|---:|---:|---:|---:|---|
| radix-mixed-u32 | 1025 | 1025 | 16 | — | — | 0 | PASS |
| radix-equal-keys | 257 | 257 | 16 | — | — | 0 | PASS |
| radix-empty-prefix | 0 | 0 | 16 | — | — | 0 | PASS |
| radix-invalid-total | 130 | 0 | 16 | — | — | 0x10 | PASS |
| radix-invalid-zero-capacity | 1 | 0 | 0 | — | — | 0x10 | PASS |
| fixture-first | 18 | 497 | 16 | 300 | 76800 | 0 | PASS |
| rotated-irregular | 18 | 335 | 16 | 165 | 7373 | 0 | PASS |
| equal-depth-early-stop | 3 | 3 | 16 | 1 | 1 | 0 | PASS |
| alpha-cap-no-cutoff | 3 | 3 | 16 | 1 | 1 | 0 | PASS |
| empty | 0 | 0 | 0 | 6 | 255 | 0 | PASS |
| all-culled | 129 | 0 | 16 | 6 | 255 | 0 | PASS |
| multilevel-16385 | 16385 | 51068 | 16 | 6 | 255 | 0 | PASS |
| capacity-overflow | 18 | 0 | 16 | 300 | 76800 | 0x1 | PASS |
| fixture-repeat | 18 | 497 | 16 | 300 | 76800 | 0 | PASS |

五组通用 Radix 用例验证任意 u32 key（包含 0、UINT32_MAX、最高位等）、跨工作组相同 key 的稳定次序、payload 的完整位模式、有效前缀与非法容量。九组完整帧用例将 GPU Emit 与 CPU Reference 对照，再用独立 CPU `stable_sort` 排序实际 GPU Emit 记录；GPU 输出四个 u32 字段逐位匹配，CPU Reference 的 Tile/Gaussian ID、等深顺序及 Tile Range 精确匹配，CPU/GPU depth key 允许已约定的最大 8 ULP 差异。总计 53,685 条有效排序记录通过对照，所有 Tile Range 正确；容量不足时 GPU status 传播且 Range 清零，GPU Raster 与 Canvas 显示背景。

## 逐像素结果与 Canvas

所有完整帧共比较 238,540 个 GPU 线性像素（RGB 和剩余 T），同时从实际 Canvas Texture Copy 回读显示字节，与 CPU Reference 的 sRGB8 量化结果对照。容差为线性字段 `3e-4 + 5e-4 × abs(reference)`，显示通道 ≤2 个量化级。

| 指标 | 最大实际绝对误差 |
|---|---:|
| 线性 RGB | 1.549720764e-6 |
| 剩余透射率 T | 8.344650269e-7 |
| Canvas sRGB8 | 1 |
| Canvas Alpha | 0（255 opaque） |

默认 Fixture 为 320×240、18 个输入 Gaussian、497 条 GPU references。第一次与复用同一 prepared frame 的重复渲染结果（Emit、Sort、Range、Status、线性 Texture 和 Canvas 像素）逐字节一致。最后 Canvas 保留真实 GPU 渲染的 Fixture，实际浏览器截图可查。

## 原生 WebGPU 命令顺序与回归

14 组用例的浏览器实际调用共观察到 1004 次 Dispatch、90 次 Buffer Copy、9 次 Buffer-to-Texture Copy、18 次 Texture-to-Buffer Copy、14 次 Submit 和 32 次 Map。逐轮调用序列与分层 Scan、Radix digit passes、Range、Raster、Display 及真正 Canvas Copy 对照一致。每个完整帧在一次 Submit 后才映射三个显式 staging Buffer，未出现意外 JavaScript 异常或 WebGPU validation error。

Native Debug、Release CTest 各 10/10，WASM `web-release` 构建通过。Hello Triangle、Hello Compute、Gaussian ABI、GPU Preprocess 硬件回归均通过。

```powershell
node tests/gpu/gaussian-renderer.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe'
```

完整报告 `build/verification/gaussian-renderer-report.json` 包含实际 adapter、逐用例数据及原生 API 调用序列；`build/verification/gaussian-renderer.png` 是真实 GPU Canvas 渲染截图。技术契约见 [GPU Gaussian Renderer](../gpu-gaussian-renderer.md)。
