# Engine + Diagnostics

## 公共 C++ API 与 Host 模型

`include/hrender/Engine.hpp` 提供公共 `Engine`，CMake target 为 `hrender::engine`，并纳入 `hrender::hrender`。Engine 接收已创建的独占 RHI Device 与 Surface，将 Surface 转为内部共享所有权，缓存 Gaussian Renderer 与 Diagnostics Pipeline。平台创建仍由 `createDevice(Backend)` 和 `platform::createCanvasSurface()` 负责，Engine 不直接调用浏览器或 WebGPU API。

| API | 语义 |
|---|---|
| `setScene(SceneSnapshot)` / `setScene(Scene)` | 验证并持有逻辑 Scene Snapshot，递增 sceneRevision，标记 GPU 资源 dirty |
| `setCamera(Camera)` | 验证 Camera，递增 cameraRevision，标记 camera Buffer dirty |
| `prepare()` | 可选的显式资源准备步骤；初次或 Scene/extent 改变时准备 GPU 资源 |
| `renderFrame()` | 录制完整 GPU pipeline，提交并呈现，返回 frameId；达到 in-flight 上限返回 Busy |
| `poll()` | 非阻塞处理 GPU queue completion、诊断 mapping、设备错误与延迟资源释放 |
| `resize(Extent2D)` | 显式排空在途提交后调整 Surface，零尺寸进入悬停，恢复正尺寸后重新准备 |
| `dispose()` | 取消未取回请求，完成在途 GPU 工作后释放资源，可重复调用 |

Host 采用单线程串行操作模型；初始化、资源准备、resize 与 dispose 在浏览器可经 Asyncify 让出主线程。并发重入会返回 Busy。已准备且无显式 capture 请求的普通 `renderFrame()` 只录制并提交命令，既不等待 GPU 完成也不调用 mapAsync。浏览器或 SDK 的 frame loop 在合适时机调用 `poll()`，Busy 时可在之后重试。

## 生命周期与资源代际

Renderer 提供共享不可变 `GpuSceneInput`，每个 Scene revision 只在准备时上传一次。资源代际对应完整 prepared frame：Scene 更新或 viewport 变化时建立新代际，静态输入在尺寸改变时继续共享；仅 camera 变化则通过有序 Queue WriteBuffer 更新 176-byte `GpuCamera`，保持资源代际不变。所有普通帧复用已准备的 Buffer、Texture、ResourceSet 和 Pipeline。

Engine 默认最多支持 2 个在途提交。RHI SubmissionToken 使用真实 `OnSubmittedWorkDone` callback 提供非阻塞 completion，并通过 `retainUntilComplete` 持有对应 prepared frame、Surface 和诊断 GPU 资源。场景替换或 Engine 对象销毁时，仍由实际提交完成回调保留所需资源。显式 dispose 主动取消请求并排空队列后释放持有的 GPU 对象。

Resize 是显式操作，排空旧 Surface 的 GPU 提交后重配置；旧帧的诊断 staging 与帧统计独立保存，resize 不能改变已提交 capture 的 frameId、分辨率或数据。零尺寸进入 suspended 状态，不创建零大小 Canvas 或提交 GPU 命令。正尺寸恢复后建立新代际。非法尺寸验证失败时保留既有配置；底层重配置失败且旧 Surface 已失效时进入 suspended，等待恢复。

## FrameStatistics

`frameStatistics(frameId)` / `latestFrameStatistics()` 返回有界历史中的快照，frameId 在单个 Engine 实例中递增，默认保留最近 64 帧。

| 字段组 | 来源 |
|---|---|
| frameId、resourceGeneration、sceneRevision、cameraRevision、actual backend/profile、extent | Engine 当前帧的提交和资源元数据 |
| inputGaussians、tileCount、referenceCapacity、radixPasses | Prepared Frame 的实际配置 |
| sceneAssetBytes、allocatedBufferBytes、allocatedTextureBytes、referenceBufferBytes | 实际 RHI descriptor 的逻辑分配字节，包括该代际的 preprocess、scan、sort scratch 和输出；不代表驱动物理内存，诊断 staging 单独受预算约束 |
| 各阶段 CPU 时间、encodingMs、presentationEncodingMs、diagnosticsEncodingMs、submitCpuMs | Host 单调时钟记录 CPU 命令录制及提交耗时 |
| prepareWallMs | 该次帧调用中的准备耗时，包含需要让出的异步资源验证；与 GPU 执行时间口径独立 |
| submitToCompletionMs | 从实际 queue.submit 到其 completion callback 的 Host 时间，完成前为空 |
| visibleGaussians、referenceCount、gpuStatusFlags、logicalReferenceBytes | 显式 GPU counters 读回；未请求时为空，错误帧 logicalReferenceBytes 为空 |
| gpuTimeMs | 当前 profile 未启用 timestamp queries，保持空值（N/A） |

`requestFrameStatistics()` 通过相同有界 capture queue 对下一目标帧计算真实 GPU counters。GPU workgroup reduction 统计 projected record 的 valid flag，并从最终 GPU render status 读取 total references 与 flags，只需要 16-byte 计数记录读回。CPU 输入数量与 GPU 实际可见数量独立记录。

## 有界异步 Debug Capture

公共 `DebugCaptureRequest` 选择 `DebugPass`、`DebugField[]` 和 `maxRecords`，空字段选择该 Pass 的全部支持字段。当前支持以下 Pass。字段名由 `debugPassName()` 和 `debugFieldName()` 提供，便于后续 SDK 绑定。

| Pass | 字段 | 总记录数 |
|---|---|---|
| `gaussian.projection` | centerX/Y、depth、opacity、conicA/B/C、RGB、min/max bounds、visible、depthKey、gaussianId | 输入 Gaussian 数 |
| `gaussian.count` | count | 输入 Gaussian 数 |
| `gaussian.scan` | offset | N+1 |
| `gaussian.emit` / `gaussian.sort` | tileId、depthKey、gaussianId | GPU status.total（错误帧不暴露无效 active prefix） |
| `gaussian.range` | begin、end | Tile 数 |
| `gaussian.raster` | red、green、blue、transmittance | viewport 像素数，左上为原点的行优先顺序 |
| `frame.statistics` | GPU counters 和 FrameStatistics | 无 stage record |

`requestDebugCapture()` 返回 requestId；请求 FIFO 排队，每次提交至多分配一个有效请求，目标帧在提交时绑定。默认最多持有 2 个 request slot（包含 queued、mapping、ready 但未取走的结果），每个请求 maxRecords 默认上限 4096，staging bytes 上限 1 MiB。无效字段、重复字段或超出记录及 byte budget 的请求返回明确错误。达到请求上限返回 Busy，取走完成结果可释放 slot。

到目标帧时 Engine 在所有 GPU 渲染 Pass 之后录制 GPU counters、可选 Raster prefix extraction 及 Copy。其他 Pass 直接复制其实际 GPU Buffer 的有界前缀。Raster 的真实 RGBA32Float Texture 由 GPU `textureLoad` 按指定记录上限提取前缀，避免将整张纹理复制到 Host。捕获 staging 包含固定 16-byte counters 和有界 stage records。Engine 在该帧 submit 后调用 `beginReadBuffer()`，实际 WebGPU mapAsync 等待队列依赖；`poll()` 只在回调完成后转移 owned bytes 并提取选定 f32/u32 字段。每 Capture 使用独立 staging 并保留至相关 GPU 提交完成，后续帧可继续执行。

`takeDebugCapture(requestId)` 非阻塞取得一次结果，未就绪时返回空 optional。结果包含 requestId、目标 frameId、pass、totalRecords、recordCount、truncated、FrameStatistics、typed field arrays 和 optional Error。`cancelDebugCapture()` 对 queued 或 pending mapping 请求生成 Cancelled 结果；取走结果后 slot 可重用。dispose 取消尚未完成的 Capture，已提交数据仍由 GPU completion 保留。容量或 GPU 状态错误在显式诊断时传播到统计与回调；错误 Emit/Sort 的无效记录不会被当成合法捕获。

Device Lost 由 RHI 实际 device callback 和 `health()` 检查驱动，Engine 一次性通知 `onError`、停止提交并结束未完成的请求，调用者可 dispose 后重新创建 Engine。非主动驱动丢失及自动设备恢复仍是计划功能。

详细实机对照见 [Engine + Diagnostics 验证记录](validation/engine-diagnostics.md)。
