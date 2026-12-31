# Vulkan 硬件验证

环境为 Windows、NVIDIA GeForce RTX 3060、驱动 581.80、MinGW GCC 14.2 和 Vulkan SDK 1.4.341。构建目标为 Vulkan 1.2，硬件验收使用 Khronos 验证层。

| 验收项 | 结果 |
| --- | --- |
| Hello Triangle | 640×360 与 384×256 的中心、背景和覆盖像素对照通过 |
| Hello Compute | 七种数据长度、两次依赖分发、三维 Dispatch 和保护区对照通过 |
| Gaussian Renderer | 14 个排序及渲染场景通过，覆盖容量溢出、多层 Scan、像素对照和重复帧 |
| Engine Diagnostics | 帧生命周期、Resize、相机更新、Capture 容量、取消、各阶段字段与错误传播通过 |
| PLY | SH0–SH3 的解析颜色、可见性和深度对照通过，复用 WebGPU PLY 测试的输入与阈值 |
| Windows Viewer | 内置场景和完整 PLY 均通过 10 帧 smoke，覆盖相机输入、缩放、最小化与恢复 |

离屏以 1920×1080 渲染完整 `kouen2` 的 687,800 个 Gaussian，使用 16×16 tile 和 1,500,000 条引用预算。起始帧记录 333,319 个可见 Gaussian、1,022,993 条 Tile 引用，GPU 状态为 0。8 帧预热后，36 帧端到端完成速率为 122.28 FPS。已发布 WebGPU 验证记录的同一视角为 333,319 个可见 Gaussian、1,022,992 条引用，引用数相差 1。离屏帧率与浏览器呈现链路分别记录。[WebGPU 实景验证](gaussian-ply.md)

原生设备丢失由 Vulkan 错误映射到 RHI，未做硬件故障注入。SPIR-V 使用构建时嵌入的 shader。复测步骤见 [构建指南](../build-guide.md)。
