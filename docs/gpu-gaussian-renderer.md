# GPU Gaussian Renderer

## 完整 GPU 路径与资源

`GpuGaussianRenderer::create(Device&)` 缓存通用 Scan/Radix Sort 和 Gaussian Preprocess/Range/Raster/Display Pipeline。`prepare(scene,camera,settings,presentationFormat)` 创建拥有输入、GPU 资源、RenderParams 和绑定的 `GpuGaussianFrame`。其 `record(CommandEncoder&)` 将完整计算路径按顺序录制到同一 encoder，`recordPresent(encoder,target)` 将 GPU display buffer 复制到具有 CopyDestination usage 的目标纹理。浏览器目标为已 acquire 的 Canvas Texture；随后由调用者 submit、present。

```mermaid
flowchart LR
  I[Scene Snapshot & Camera] --> P[Projection / Cull]
  P --> C[Tile Count]
  C --> S[Exclusive Scan]
  S --> E[Emit]
  E --> R[Stable Radix Sort]
  R --> G[Tile Range]
  G --> T[Tile Raster]
  T --> L[RGBA32Float Texture]
  L --> D[GPU sRGB Packing]
  D --> B[Buffer-to-Texture Copy]
  B --> V[WebGPU Canvas]
```

Prepared Frame 复用 Pipeline、ResourceSet 和所有 GPU Buffer/Texture；同样输入可重复录制。`uploadScene()` 产生可跨代际共享的不可变 Gaussian GPU 输入，相机变化通过 `updateCamera()` 有序更新既有 camera Buffer，Scene 或 viewport 变化时按需重新 prepare。[Engine](engine-diagnostics.md) 自动管理代际和在途资源。`preprocess()`、`sorted()`、`ranges()`、`status()`、`linearImage()` 提供真实 GPU resident 结果，正常绘制无需 Map。诊断由 Engine 的显式请求追加 Copy 到有界 staging buffer，并使用非阻塞 ReadbackTicket 取得数据。

## 稳定双键 Radix Sort

`hrender::compute` 的 `GpuRadixSort` 对 16-byte `vec4u` records 进行 stable lexicographic sort。lane 0 为 primary key（Tile ID），lane 1 为 secondary key（正深度 u32 key），lane 2/3 为原样保留的 payload。Gaussian 输入由 GPU Emit 产生，活跃前缀长度取自 GPU `GpuScanStatus.total`。CPU 只使用配置的 reference capacity 确定 dispatch 大小。

采用 4-bit LSD radix，共 16 轮，先完成 secondary 的低位到高位八轮，再完成 primary 的八轮。每一轮包含以下独立 GPU Pass。

1. Histogram / Rank：128-lane 工作组对活跃记录取当前 4-bit digit。workgroup atomic 只统计 16 个 bucket 的数量。每条记录的局部 rank 通过统计当前块中更早 lane 的相同 digit 得到，完全由输入顺序决定。
2. Global Scan：按 `digit × blockCount + blockId` 将 histogram 展为一维 u32 数组，复用 `GpuExclusiveScan` 的分层 Scan 生成 N+1 offsets。这样每 bucket 先按 digit，再按 block 的原始顺序排列。
3. Scatter：目标索引是 `histogramOffset[digit,block] + localRank`，保留整条 record。每轮从一个 Buffer 读取、向另一个 Buffer 写入；16 轮后输出最终 ping-pong Buffer。

相同 digit 的排序保留 block 顺序与 lane 顺序，归纳保证 LSD 每轮稳定；最终相同 tile/depth key 的记录保持 Emit 原始顺序。实际使用的完整 u32 key 无 64-bit shader 类型依赖。当前工作组局部 rank 采用共享数组逐 lane 计数，正确性已验证，后续性能专题可在保持确定性的前提下优化。

| Radix pass | group 0 storage bindings |
|---|---|
| Histogram / Rank | 0 records read，1 local ranks read_write，2 histogram read_write，3 radix params read，4 status read_write |
| Scan | 复用通用分层 Exclusive Scan；独立 scan status 记录该轮 histogram sum |
| Scatter | 0 input read，1 ranks read，2 offsets read，3 output read_write，4 params read，5 status read_write，6 scan status read_write |

每轮 scatter 验证 histogram total 与输入 GPU status.total 一致、没有 scan overflow，并校验 bucket interval、local rank 和目标前缀长度。容量为零时执行 GPU status 检查，无 radix digit pass。错误置 `radixSortInvalid`，后续阶段拒绝该帧。

## Tile Range 与 Tile Raster

每 Tile 由一个 invocation 对排序 active prefix 做两次二分查找（lower_bound(tileId)，lower_bound(tileId+1)），一次性写入半开 `[begin,end)`。空 Tile 明确为 `{0,0}`。无需跨线程写同一范围记录，排序后各 Tile 访问连续的已排序 references。

Raster 每个 Tile 有一个 128-lane workgroup，各 lane 按步长遍历 tile 内像素，边缘 tile 仅访问 viewport 内的像素。每像素从 record range 由近至远执行 CPU Reference 相同的 conic、sigma cutoff、alpha cap、alpha threshold、front-to-back 线性合成和可关闭的 transmittance cutoff。纹理输出为 `rgba32float`，RGB 为包含背景的线性颜色，A 为剩余透射率 T。

| Pass | group 0 bindings |
|---|---|
| Tile Range | 0 sorted read，1 params read，2 ranges read_write，3 status read_write |
| Tile Raster | 0 projected read，1 sorted read，2 ranges read，3 params read，4 status read_write，5 RGBA32Float write-only storage texture |
| Display | 0 params read，1 status read_write，2 display params read，3 RGB8 buffer read_write，4 RGBA32Float unfiltered sampled texture |

Display 在 GPU 上通过 `textureLoad` 获取线性 texture，进行标准 sRGB 转换，按 Canvas format 生成 RGBA8 或 BGRA8 opaque bytes，row stride 对齐 256 bytes。`recordPresent()` 使用 RHI `copyBufferToTexture` 将这些 GPU 生成的像素直接复制到 Canvas。状态不为零时 Display 输出背景，避免部分图像被呈现。纹理读回按实际 16-byte texel 和 256-byte row alignment 进行诊断；GPU 计算和显示通路保持独立。

## 容量与正确性

Preprocess 的实际 capacity 保留其预算、保守上界和设备 limits 约束。Radix 分配两个 capacity-sized 记录 Buffer、局部 rank、histogram 与 Scan scratch；Raster 分配 tile ranges、RGBA32Float Texture 与有界 display buffer。每个 stage 都校验对应的 RHI 资源、格式和实际设备 limits；错误标志继承并逐阶段传播。GPU Sort 仅消费者 active prefix `[0,total)`，尾部不属于有效输出。Preprocess、Sort、Range 或 Raster 任一错误时，后续消费者须拒绝该 GPU status。

真实 GPU 测试比较任意 u32 key 的排序、等键 payload 顺序、GPU Emit 稳定排序的 bitwise 结果、所有 Tile Range 与 CPU Reference 的精确对应、每个线性 RGB/T 像素和实际 Canvas sRGB8 像素，并覆盖空场景、全裁剪、超容量及重复准备帧。详见 [完整实机验证](validation/gaussian-renderer.md)。
