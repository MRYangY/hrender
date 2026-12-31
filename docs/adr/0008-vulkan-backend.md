# ADR 0008 — Vulkan 1.2 后端

## 决策

使用同一 Vulkan 图形与计算队列运行现有 RHI。Scene、Gaussian Renderer 和 Engine 在 WebGPU 与 Vulkan 间共享。普通帧使用 GPU 命令和队列同步，诊断读回继续使用显式 staging buffer 和异步 ticket。

Vulkan 构建用固定的 Naga CLI 27.0.0 处理共享 WGSL，并用 `spirv-val --target-env vulkan1.2` 验证嵌入的模块。构建对 Naga 生成的隐式 workgroup 布局装饰和 relaxed atomic 操作数做最小规范化。遇到与缓冲区共享的 workgroup 显式布局类型时，构建报错以保护共享 ABI。

离屏 Surface 使用普通 GPU 纹理。Windows Viewer 自己管理 Win32 窗口及输入，后端管理 Surface、交换链和信号量。共享渲染器生成的 SDR UNORM 图像由 GPU 复制到交换链图像。获取图像的信号量随传输提交回收，呈现等待的信号量按交换链图像回收。[Khronos 呈现同步指南](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html)

## 验证

复用基础图形、Compute、Gaussian Renderer 和 Engine Diagnostics 示例。固定场景的整数、深度与像素比较沿用现有契约。离屏与窗口呈现分别在 Vulkan 硬件上运行。[Vulkan 实机记录](../validation/vulkan.md)
