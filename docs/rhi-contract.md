# RHI 最小图形与计算契约

当前 RHI 路径支持 Hello Triangle、Hello Compute 与完整 GPU Gaussian Renderer。公共接口位于 `include/hrender/rhi/`，浏览器 Canvas 入口位于 `include/hrender/platform/Browser.hpp`。WebGPU 原生对象和 Dawn C++ API 在 backend 私有实现中持有。

## 生命周期与执行

1. `createDevice(Backend::WebGPU)` 请求 adapter、device 和单逻辑 queue，并读取设备 limits。
2. `platform::createCanvasSurface()` 创建并配置 Canvas Surface。Device 与 Surface 的所有权独立，Surface 持有底层 Device context。
3. `Device::createBuffer()`、`createGraphicsPipeline()` 创建类型明确的资源。当前支持一个顶点 Buffer 布局和 TriangleList。
4. `Surface::acquire()` 获取当前帧的 Texture。`CommandEncoder` 录制 RenderPass、绘制和可选的 Texture-to-Buffer copy。
5. `RenderPassEncoder::end()` 关闭 Pass，`CommandEncoder::finish()` 结束录制并生成一次性 CommandBuffer。
6. `Device::submit()` 消费 CommandBuffer，返回 `SubmissionToken`。`Surface::present()` 标记当前帧提交完毕，浏览器在事件循环中完成呈现。录制失败时可以用 `Surface::discard()` 结束当前帧并保持 Surface 可用。
7. 普通帧通过 `SubmissionToken::poll()` 非阻塞观察 GPU queue completion，`retainUntilComplete()` 在实际完成前保留高层资源。显式验证可以调用 `SubmissionToken::wait()` 和 `Device::readBuffer()`，读取经 Asyncify 让出浏览器线程。`Device::beginReadBuffer()` 返回 `ReadbackTicket`，支持非阻塞 poll、单次结果转移与 cancel。调用方应串行执行会挂起的操作。

## 所有权与验证

资源通过 `unique_ptr` 持有，Backend 内部使用 RAII WebGPU 对象及共享 Device context。底层对象由 WebGPU 保持到资源使用完成。RHI 通过资源类型、设备归属以及 Surface 帧状态拒绝跨设备、错误 usage、过期帧、重复 acquire、未结束 Pass 和不合法尺寸。未编译后端返回 `Unsupported`，浏览器无 WebGPU 返回 `BackendUnavailable`，Device Lost 回调更新 context 错误状态。

`Surface::resize()` 需要已结束的帧，尺寸需要符合实际 `maxTextureDimension2D`。WebGPU Canvas 的尺寸由底层配置更新。当前 format 为浏览器首选 RGBA8Unorm 或 BGRA8Unorm，readback 时转换为逻辑 RGBA。

`copyTextureToBuffer()` 复制完整 Texture，要求每行字节数 256-byte 对齐、有效容量和 CopyDestination buffer usage。`readBuffer()` 需要 MapRead Buffer，完成后复制数据并 unmap。

## Compute 执行与资源契约

1. `Device::createBuffer()` 支持 `BufferUsage::Storage`，可以与 CopySource、CopyDestination 或 Vertex 组合。初始化数据可通过 mapped-at-creation 上传；`Device::writeBuffer()` 可有序更新 CopyDestination Buffer 的非零 4-byte 对齐区间，WebGPU Queue 写入与先前和后续提交保持顺序。MapRead Buffer 仅用于 staging，usage 只能是 MapRead 或 MapRead | CopyDestination。
2. `Device::createComputePipeline()` 通过 WGSL、入口和显式 `StorageBindingLayout` 创建 Compute Pipeline。当前布局只使用 group 0，binding index、ReadOnly/ReadWrite 及最小字节数由调用方声明，Shader 和 Pipeline 由 WebGPU 验证。没有资源的 Pipeline 可直接 Dispatch。
3. `Device::createResourceSet()` 绑定 Pipeline 对应的 Buffer 区间。资源必须属于当前 Device、具备 Storage usage，binding 唯一且完整，offset 满足设备 `minStorageBufferOffsetAlignment`，size 非零且 4-byte 对齐，同时满足布局最小尺寸、Buffer 容量与 `maxStorageBufferBindingSize`。拒绝重叠的可写绑定。ResourceSet 与创建它的 Pipeline 布局关联，切换布局时必须重新绑定。
4. `CommandEncoder::beginComputePass()`、`setPipeline()`、`setResourceSet()`、`dispatch(x,y,z)`、`end()` 录制 Compute Pass。三个维度各自受设备 `maxComputeWorkgroupsPerDimension` 约束；零工作组合法并产生空计算。WGSL 的 workgroup size 与设备 limits 在 Pipeline 创建时验证。Compute Pass 与 RenderPass 共享 CommandEncoder 状态约束。
5. `CommandEncoder::copyBufferToBuffer()` 录制两个不同 Buffer 之间的 GPU Copy，校验同一 Device、CopySource/CopyDestination usage、4-byte 对齐的非零区间和容量。Copy 必须在 Pass 外录制。在同一 CommandBuffer 中按顺序结束 Pass 再进行下一次 Pass 或 Copy，WebGPU 处理资源可见性。
6. `Device::submit()` 提交后，显式 `SubmissionToken::wait()` 及 `Device::readBuffer(buffer, offset, size)` 完成读回。Map offset 必须 8-byte 对齐，size 必须非零且 4-byte 对齐并落在 Buffer 范围内；`readBuffer(buffer)` 保留完整 Buffer 读回用法。当前调用方应串行执行会挂起的操作。

Hello Compute 使用 64×1×1 workgroup、两个 Storage Buffer bindings、两次独立 Compute Pass 与 GPU Copy 到 staging，随后映射两个区间校验。两阶段之间没有 GPU-CPU 读回或等待。算法输出和 guard words 逐项与 CPU 参考对照，三维 Dispatch 及边界长度已通过[实机验证](validation/hello-compute.md)。

## 后续功能

Sampler、Uniform Buffer、多组或动态 offset 的资源绑定、Indirect Dispatch、索引绘制、Pass Graph、完整 Graphics/Compute Profile 与自动设备恢复处于 Planned 状态。`Device::health()` 报告 Device Lost，[Engine + Diagnostics](engine-diagnostics.md) 已实现有界异步读回、提交保留和错误传播。已验证显式 GPUDevice.destroy 的丢失回调与 Engine 终止行为，非主动设备丢失与跨设备一致性验证在后续阶段补充。

## GPU 输出纹理及呈现

`Device::createTexture(TextureDesc)` 提供独立 2D Texture、明确 extent、format 与 usage。当前实现的 Storage Texture format 为 RGBA32Float，ComputePipeline 可声明 group 0 write-only storage 和 unfiltered sampled（`textureLoad`）Texture binding；`createResourceSet` 同时接受 BufferBinding 与 TextureBinding，校验类型、格式、usage、设备归属以及 writable alias。Surface texture 在 acquire 与提交/present 之间有效，独立 Texture 由 RAII 管理。

`copyTextureToBuffer()` 根据 format 校验每 texel 字节数（RGBA32Float 16；RGBA8Unorm/BGRA8Unorm 4），两种 copy 方向均要求合法容量及 256-byte row alignment。`copyBufferToTexture()` 接受 CopySource Buffer 与 CopyDestination Texture；WebGPU Canvas 配置 RenderAttachment、CopySource 和 CopyDestination。Gaussian Renderer 使用 GPU compute 输出线性 RGBA32Float、独立 GPU sRGB 转换及 CopyBufferToTexture 完成 Canvas 呈现，正常录制无需 CPU readback。
## Vulkan 原生 Surface

`createVulkanOffscreenSurface` 使用普通 Vulkan 纹理作为离屏目标。`createVulkanWindow` 接收调用方拥有的 Windows `HWND`，返回与窗口匹配的 Device 和 Surface，窗口应晚于 Surface 销毁。窗口后端使用同一队列提交共享渲染器的输出，并将颜色图像复制到交换链；呈现完成信号按交换链图像跟踪。窗口暂时无法获取图像时返回 `Busy`。

Vulkan 使用构建时嵌入的 SPIR-V。其 WGSL 输入匹配仓库内已编译的计算和图形 shader，其他源码返回 `Unsupported`。设备、呈现、调试捕获和颜色误差的验证范围见 [Vulkan 实机记录](validation/vulkan.md)。
