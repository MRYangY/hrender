# GPU Gaussian Preprocess

## RHI 调度与资源

`hrender::renderer` 提供 `GpuPreprocess::create(Device&)`，通过 RHI 创建并缓存 Projection/Cull、Tile Count、Emit 与通用 `GpuExclusiveScan` pipeline。`prepare(scene,camera,settings)` 验证输入、上传 Gaussian ABI 世界数据、Camera 和 RenderParams，建立供重复录制的 `GpuPreprocessFrame`。CPU 仅构造规范数据、校验输入与计算明确的资源预算；各阶段算法由 GPU 执行。

`GpuPreprocessFrame::record(CommandEncoder&)` 将状态 reset Copy、Projection、Tile Count、分层 Scan 和 Emit 按顺序录入独立 Compute Pass。录制时复用已准备的 Buffer、ResourceSet 与 Pipeline；调用者可以随后在同一个 encoder 中录制其他 GPU 工作。`uploadScene()` 产生独立的共享不可变输入，`updateCamera()` 使用有序队列写更新既有 Camera Buffer。输入或 viewport 变化时重新 prepare；Frame 使用同一提交队列并保持资源有效。[Engine](engine-diagnostics.md) 管理相关资源生命周期。该阶段通常不分配调试 staging、等待 GPU 或 Map。

输出通过 `projected()`、`counts()`、`offsets()`、`references()`、`status()` 暴露为 RHI Buffer。调用者根据 `gaussianCount()`、`referenceCapacity()`、`grid()` 和 GPU status.total 获取有界数据范围。`GpuPreprocessFrame` 保持所有资源与 pipeline 的生命周期，调用者须在 frame 完成使用前保持其有效。

## Projection 与 Tile Count

WGSL 使用 [Gaussian ABI v2](shader-abi.md) 将世界中心与协方差投影到屏幕，计算正深度、二维 conic（逆协方差）、保守半开像素 bounds、可见性与 depthKey。每个 Gaussian 对应一条 projected record，被裁剪条目清零且保留 Gaussian ID，数值不可表示时设置错误 bit。Tile Count 从同一 projected record 计算矩形覆盖的 Tile 数量。

PLY 场景在 Projection binding 5 上传独立的球谐系数。投影中心保留实际相机空间坐标，协方差 Jacobian 在视锥外限制斜率，避免离轴 splat 产生过大的屏幕边界。可见 splat 在同一阶段按视角求值颜色。

Projection/Count/Emit 使用 128-lane 工作组。GPU 实现采用 f32，CPU Reference 采用 double 中间计算后转换为 f32，因此浮点字段使用绝对加相对误差容差，depthKey 通过正深度的 f32 位模式对照并允许明确 ULP 差值。对照用例的可见性、bounds、counts 和 offsets 精确匹配；在真实输入恰落于裁剪或整数边界附近时，两条路径可能因浮点舍入产生分类差别。GPU Emit 必须精确继承 GPU Projection 写入的 depthKey，避免重新计算或 CPU 替代。

## 通用分层 Exclusive Scan

`hrender::compute` 提供 `GpuExclusiveScan` 与准备好的 `ExclusiveScanPlan`。输入为 RHI Storage Buffer 的 N 个 u32 Count，输出为 N+1 个 u32 Offset，状态为 `GpuScanStatus`。N=0 使用 dummy input 与一个 offset word，仍执行 GPU finalize。调用者在新一轮处理前初始化 status，scan 仅设置容量 bit 并更新 total，保留已有其他 flags。

- Block Scan 使用 128 个线程和 workgroup shared memory，执行 Blelloch upsweep/downsweep，末尾不足一组的 lane 填零，同时生成每个 block 的 sum。
- 对 block sums 递归执行同样的 Scan，直到只剩一个 block；每层有独立 pass，避免使用工作组 barrier 假定跨组同步。
- 自高层向低层添加已全局化的 parent offset。Finalize 写入 `offsets[N]` 和状态 total。
- 所有加法受容量限制。对于已限制的 a,b，先检查 `a > capacity-b` 再加，溢出时饱和至 capacity 并 atomic OR `0x1`。即使数学总量超过 `UINT32_MAX` 也不会回绕。

| Scan pass | group 0 storage bindings |
|---|---|
| Block Scan | 0 counts read；1 local offsets read_write；2 block sums read_write；3 scan params read；4 status read_write |
| Add Parent Offsets | 0 child offsets read_write；1 parent offsets read；2 scan params read；3 status read_write |
| Finalize | 0 counts read；1 N+1 offsets read_write；2 scan params read；3 status read_write |

例如 N=16,385 时 block 数为 129、2、1，而下行 carry 依次覆盖 2 和 129 个 block，最后执行单线程 finalize。CPU 只确定层数及各层的资源大小，所有中间结果和最终前缀和均在 GPU 上计算。

## 容量与 Emit

逻辑 reference capacity 为 `min(settings.maxReferences, gaussianCount × tileCount, min(device.maxBufferSize, device.maxStorageBufferBindingSize, addressableSize)/sizeof(GpuTileReference))`；零元素使用最小物理 dummy allocation。GPU 参数中的 maxReferences 是实际有效 capacity。输入投影与 N+1 offsets 必须满足设备 buffer limits，viewport 必须满足设备尺寸及 f32 可准确表示的范围。

Emit 对每个有效 Gaussian 根据 offsets[id] 与 offsets[id+1] 得到专属区间，并以 Tile 行优先顺序填入引用。先检查全局 status.flags、区间长度、实际 capacity 和 buffer range。容量错误或投影错误已在前置 pass 标记，Emit 跳过全部写入。若防御性区间检查失败则设置错误 bit，后续消费者必须拒绝该帧。无错误时仅使用 `[0,total)` 的引用，capacity 尾部无需作为有效内容处理。

## 验证与下一阶段

自动化诊断在所有 Dispatch 之后一并 Copy Projected、Count、Offsets、References 与 Status 到显式有界 staging，再通过一次 Submit 和一次 Map 接收数据。[真实 GPU 验证记录](validation/gaussian-preprocess.md)包含精确离散对照、浮点误差、容量和溢出边界、多级 Scan 与重复录制测试。[GPU Gaussian Renderer](gpu-gaussian-renderer.md) 已直接使用 resident 引用前缀与 GPU status 完成 Sort/Range/Raster 及 Canvas 呈现。
