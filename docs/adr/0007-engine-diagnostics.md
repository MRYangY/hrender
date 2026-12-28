# ADR 0007 — Engine 生命周期与异步 Diagnostics

状态：Accepted

日期：2026-12-23

## 决策

- Engine 持有 Device、Surface 与 Renderer，单 Host 线程串行执行会挂起的操作。普通帧采用非阻塞 SubmissionToken polling 与有界 in-flight queue，高层资源在实际 GPU completion 前由提交 callback 保留。
- 静态 Gaussian input 按 Scene revision 上传一次并跨 Resize 共享；Camera 更新采用同一 Queue 的有序 176-byte camera Buffer write，复用 prepared frame。Scene/viewport 变化创建新资源代际，Resize 显式排空旧 Surface 的在途提交，支持零尺寸 suspend 与正尺寸 resume。
- FrameStatistics 的 Host 计时、逻辑分配大小与实际 GPU completion 分开；GPU visible/ref counters 按需运行，正常帧无 staging/readback；当前不启用 GPU timestamp 查询。
- Debug Capture 采用 FIFO 有界请求和 per-frame staging，明确字段、记录/字节预算、目标 frame ID、生命周期与 truncation。GPU raster prefix 通过真实 textureLoad shader 提取。RHI beginReadBuffer/ReadbackTicket 实现非阻塞 mapAsync polling；取消、dispose、Device Lost 都有明确错误结果。

## 影响

公共 C++ Engine 作为后续 Web SDK 的稳定调用入口之一。GPU 资源、图像与 capture 均保留实际后端执行语义；Host 端无需为每帧同步 GPU 数据。详细契约见 [Engine + Diagnostics](../engine-diagnostics.md)，验证见[实机记录](../validation/engine-diagnostics.md)。
