# Hello Triangle 实机验证

日期：2026-12-23

阶段：v0.1.0 Core / RHI + WebGPU

## 环境

| 项目 | 实测值 |
|---|---|
| 操作系统 | Windows |
| GPU | NVIDIA GeForce RTX 3060（Ampere） |
| GPU 驱动 | 32.0.15.8180 |
| 浏览器 | Chrome 159.0.8154.108 |
| WebGPU adapter | vendor=nvidia，architecture=ampere，isFallbackAdapter=false |
| 浏览器 GPU feature status | webgpu=enabled |
| Emscripten / Emdawnwebgpu | 4.0.20 / v20251002.162335 |
| Native 编译器 | GCC 14.2.0 |
| CMake / Ninja | 4.3.0 / 1.13.2 |

## GPU 结果

通过 WebGPU RenderPass 实际绘制三个顶点。命令在 GPU 上将 Canvas Texture 复制到 CopyDestination / MapRead Buffer，完成后映射 GPU 数据校验像素。RGBA8 通道容差为 ±2，三角形占比期望区间为 19%–23%。

| 测试 | 分辨率 | 三角形像素数 | 中心 RGB | 角落 RGB | 结果 |
|---|---:|---:|---|---|---|
| 初次渲染 | 640×360 | 48,672 | 242, 64, 25 | 13, 23, 36 | PASS |
| Canvas resize | 384×256 | 20,750 | 242, 64, 25 | 13, 23, 36 | PASS |
| 销毁后重新加载 | 640×360 | 48,672 | 242, 64, 25 | 13, 23, 36 | PASS |

各帧中同时验证重复 acquire、提前 present、未结束 RenderPass、越界顶点绘制及未对齐 copy 的错误路径。无效 Buffer size 和 Surface extent 在初始化阶段被拒绝。浏览器未出现意外 JavaScript 异常或 WebGPU 验证错误。

显式调用真实 `GPUDevice.destroy()` 后，浏览器返回 `reason=destroyed`，后续 RHI 操作返回 `WebGPU device lost: Device was destroyed.`；模拟浏览器缺少 `navigator.gpu` 时返回明确的 `BackendUnavailable`。驱动异常和设备热插拔场景尚未验证。

## 构建与复现

Native Debug 和 Release 的 CTest 各通过 2/2。WASM `web-release` 构建通过。

```powershell
node tests/gpu/hello-triangle.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe'
```

脚本在 `build/verification/` 输出 `hello-triangle-report.json`（包括 CDP GPU 报告及各帧结果）、`hello-triangle.png` 和 `hello-triangle-resized.png` 两张实际浏览器截图。完整构建步骤见[构建指南](../build-guide.md)。
