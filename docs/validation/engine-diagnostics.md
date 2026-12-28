# Engine + Diagnostics 实机验证

日期：2026-12-23

阶段：v0.1.0 Engine + Diagnostics

## 测试环境

| 项目 | 实测值 |
|---|---|
| 操作系统 / 浏览器 | Windows / Chrome 159.0.8154.108 |
| GPU | NVIDIA GeForce RTX 3060（Ampere），driver 32.0.15.8180 |
| WebGPU adapter | vendor=nvidia，architecture=ampere，isFallbackAdapter=false |
| 工具链 | Emscripten 4.0.20 / Emdawnwebgpu v20251002.162335 |
| 测试预算 | 2 个在途帧、2 个 Capture slot、128 records、4096 staging bytes、8 个帧历史记录 |

## Engine 生命周期

23 项 Engine/Diagnostics 验证全部通过，随后真实 `GPUDevice.destroy()` 的设备丢失测试通过。

| 验证场景 | 实际结果 |
|---|---|
| Normal frames 1/2 | 两次 GPU submit，无 mapAsync、无 Buffer/Texture 创建和写入，resource generation=1 |
| Frame backpressure | 两个在途提交时第三次 renderFrame 返回 Busy |
| Capture validation/backpressure | 非法字段、重复字段、record/byte 超预算被拒绝；两个 slot 占用时额外请求返回 Busy |
| Camera update | 真实 GPU Queue WriteBuffer 一次，176 bytes，resource generation 保持 1，静态 Gaussian 输入无重复上传 |
| Resize | 从 320×240 变为 101×73，generation 由 1 变为 2；实际 Canvas configure 一次；静态输入不重新上传；非法尺寸保持原 extent |
| Old frame capture | Resize 以后仍取到 frame 5 的 320×240 数据，Scene 替换后仍可取得 frame 12 的旧代际记录 |
| Scene replacement | generation 2 → 3，空 Scene 的 GPU visible=0 / references=0 |
| Suspend/Resume | 零尺寸渲染拒绝，测试区间无 submit/configure；恢复正尺寸后正常绘制 |
| Bounded history | 第一帧从 8-slot history 中按上限淘汰 |
| Cancel / Dispose | queued 请求返回 Cancelled，未完成映射取消，在途提交归零、Canvas unconfigure，多次 dispose 可成功 |
| GPU capacity error | GPU flags=1，实际 visible=13、saturated references=10，错误回调一次，Sort Capture 为空 |
| Reinitialize | 新 Engine 在同一 Canvas 初始化并完成 GPU Fixture 渲染 |
| Device Lost | 实际 `GPUDevice.destroy()` reason=destroyed，回调一次，queued 请求返回 DeviceLost，后续 render 拒绝，可 dispose |

## GPU FrameStatistics 与字段捕获

所有捕获记录逐字段对照独立 CPU Reference；整数数据精确匹配，正深度 key 按既有投影约定允许 8 ULP，浮点字段在测试绝对容差 `5e-4` 内。捕获携带真实 frameId、resource generation、extent、visible/reference counters、totalRecords、recordCount、truncated。

| 捕获用例 | frameId | 可见数 | GPU 引用数 | 捕获/逻辑记录数 |
|---|---:|---:|---:|---|
| Sort（原 Camera） | 3 | 13 | 497 | 8 / 497 |
| Projection（更新 Camera） | 4 | 13 | 495 | 5 / 18 |
| Raster（Resize 前） | 5 | 13 | 495 | 7 / 76800 |
| Statistics（Resize 后） | 6 | 13 | 88 | 0 / 0 |
| Count | 7 | 13 | 88 | 7 / 18 |
| Scan | 8 | 13 | 88 | 8 / 19 |
| Emit | 9 | 13 | 88 | 9 / 88 |
| Tile Range | 10 | 13 | 88 | 7 / 35 |
| Raster | 11 | 13 | 88 | 7 / 7373 |
| Old-scene Emit | 12 | 13 | 88 | 3 / 88 |
| Empty-scene Sort | 13 | 0 | 0 | 0 / 0 |
| 非背景 Raster 1×1 | 14 | 1 | 1 | 1 / 1 |
| Resume Sort | 15 | 13 | 497 | 8 / 497 |
| Capacity error（独立 Engine） | 1 | 13 | 10 | 0 / 10（error） |

实际 WebGPU API 观察共 18 次 GPU submit、15 次显式 mapAsync、1 次 camera write（176 bytes）。映射最大字节数为 416（16-byte GPU counters + 5×80-byte Projection records），符合测试的 4096 staging byte 预算。普通帧区间的 MapAsync 数量为 0，Camera 更新与 Resize 区间均未重复上传静态 Gaussian input。正常帧 GPU visible/ref 计数为空；显式 Statistics/Capture 请求后从 GPU counters 获得真实数值。

| 逻辑资源大小 | 320×240（generation 1） | 101×73（generation 2） |
|---|---:|---:|
| 静态 Scene input | 1,152 bytes | 1,152 bytes（复用） |
| Prepared Frame Buffer footprint | 599,328 bytes | 74,432 bytes |
| RGBA32Float Texture | 1,228,800 bytes | 117,968 bytes |

此次正常 frame 1/2 的 `encodingMs` 分别为 1.7/0.5 ms，`submitToCompletionMs` 为 16/17 ms。前者为 Host 命令编码时间，后者为实际 queue completion callback 的 Host 时钟差。报告所有 `gpuTimeMs` 均为空，因为当前 profile 未启用 GPU timestamp query。以上为单次实测统计，完整 per-frame 数据与各阶段 CPU timing 在 JSON 中记录。

## 回归与产物

Native Debug 和 Release CTest 各 10/10；WASM Release 构建通过。真实硬件 Engine Diagnostics、Gaussian Renderer、Gaussian Preprocess、Gaussian ABI、Hello Triangle、Hello Compute 六个示例均通过。

```powershell
node tests/gpu/engine-diagnostics.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe'
```

完整报告 `build/verification/engine-diagnostics-report.json` 包含 GPU adapter、全部场景统计、原生 API 观察和实际 Device Lost 结果。`build/verification/engine-diagnostics.png` 是设备丢失测试前真实重新初始化 Engine 的 Canvas 截图。API 与生命周期约定见 [Engine + Diagnostics](../engine-diagnostics.md)。
