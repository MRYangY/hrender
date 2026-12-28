# Gaussian Scene + CPU Reference 正确性验证

日期：2026-12-23

阶段：v0.1.0 Scene + CPU Reference

## 环境

| 项目 | 实测值 |
|---|---|
| Native | Windows、GCC 14.2.0、CMake 4.3.0、Ninja 1.13.2 |
| Math | GLM 1.0.1 |
| WASM | Emscripten 4.0.20 / Emdawnwebgpu v20251002.162335 |
| GPU ABI Probe | NVIDIA GeForce RTX 3060，driver 32.0.15.8180 |
| 浏览器 | Chrome 159.0.8154.108 |
| WebGPU Adapter | vendor=nvidia，architecture=ampere，isFallbackAdapter=false |

## Native CPU 正确性

Native Debug 和 Release 各通过 10/10 CTest，其中 8 个 Gaussian 专项测试如下。

| 测试 | 内容 | 结果 |
|---|---|---|
| Camera | RH/-Z、旋转与平移、FOV、[0,1] 深度、非法输入 | PASS |
| Scene | 非均匀 scale、旋转协方差、实例顺序、无效 asset/instance | PASS |
| Projection | 解析投影中心、Jacobian 屏幕协方差、conic、裁剪、正 depth key | PASS |
| Scan/Capacity | N+1 offset、空输入、u32 溢出及参考预算保护 | PASS |
| Tile/Sort | 非整倍数 Tile 网格、独立交集计数、row-major Emit、等深稳定顺序、Range | PASS |
| Compositing | 解析 front-to-back RGBA 权重、等深 tie、alpha cap/阈值、early termination | PASS |
| Fixture/Brute Force | 73×51 全像素、Tile Size 1/7/16/64 和独立逐像素协方差逆矩阵参考 | PASS |
| Shader ABI | packed align/size/offset 静态断言、字段 packing、矩阵列序 | PASS |

暴力参考测试共比较 14,892 个像素的线性 RGB 与剩余透射率，浮点比较容差为 `3e-6`。测试使用全局稳定深度顺序、独立二维协方差逆矩阵以及全像素遍历，验证 Tile 加速数据与 raster 合成结果。

## 生成 Fixture 与 Native/WASM 一致性

| 指标 | Native CPU | WASM CPU |
|---|---:|---:|
| 输入 Gaussian 数量 | 18 | 18 |
| 可见 Gaussian 数量 | 13 | 13 |
| Tile Reference 总数 | 497 | 497 |
| Tile 数量（320×240，tileSize=16） | 300 | 300 |
| sRGB RGB8 FNV-1a checksum | `513EBE4A` | `513EBE4A` |

Native 输出实际 CPU Reference 图像（320×240）。WASM 执行同一 C++ 参考代码，统计和 230,400 字节显示像素的 checksum 一致。生成 Fixture 包含两组变换实例、重叠与各向异性 Gaussian、部分离屏 footprint 以及透明、屏幕外、相机后方和 near/far 裁剪输入。

## 真实 GPU Shader ABI

ABI Probe 将六类 packed 结构各两条记录上传到实际 Storage Buffer，WGSL 读取所有命名字段，包括矩阵四列、padding、metadata 及第二条记录，GPU Copy 后映射输出并与 C++ 打包字节逐位比较。

| 布局 | 记录数 | 每条 stride | 比较 u32 字数 |
|---|---:|---:|---:|
| GpuGaussian | 2 | 64 bytes | 32 |
| GpuCamera | 2 | 176 bytes | 88 |
| GpuRenderParams | 2 | 64 bytes | 32 |
| GpuProjectedGaussian | 2 | 80 bytes | 40 |
| GpuTileReference | 2 | 16 bytes | 8 |
| GpuTileRange | 2 | 8 bytes | 4 |
| 合计 | 12 | — | 204 |

真实 WebGPU 硬件读回 204/204 个 32-bit 字完全相同，无意外 JS 异常或 WebGPU validation error。该 Probe 验证 Shader ABI 内存布局；GPU Gaussian Projection、Count、Scan、Emit 和 Raster 的数值正确性将在对应后续阶段验证。

## 回归及产物

Native Debug/Release CTest 各 10/10、WASM Release build 通过。Hello Triangle 和 Hello Compute 的真实硬件 GPU 既有回归测试均通过。

```powershell
& build/native-release/samples/gaussian-reference/gaussian-reference.exe build/verification/gaussian-reference.ppm | Tee-Object -FilePath build/verification/gaussian-reference.json
node tests/gpu/gaussian-abi.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe'
```

实际图像和报告位于 `build/verification/gaussian-reference.ppm`、`gaussian-reference.png`（PPM 无损格式转换）、`gaussian-reference.json`、`gaussian-abi-report.json` 和 `gaussian-abi.png`。PPM SHA-256 为 `C4B01E31CA7EE80BE0323E41E0F4BD9A915F8166C09D51A925081C5E3A689E84`。工具链和构建步骤见[构建指南](../build-guide.md)。
