# Shader ABI

当前 Hello Triangle 和 Hello Compute 使用手写 WGSL，并由 CMake 在构建时嵌入 C++ 示例。

## Hello Triangle

- Shader 文件 `shaders/samples/hello-triangle.wgsl`，入口 `vsMain`、`fsMain`。
- Vertex Buffer slot 0，每顶点两个 `float32`（xy），stride 8 bytes，location 0，offset 0。
- Vertex Shader 输出 clip-space `vec4f(x, y, 0, 1)`；Fragment Shader 输出 RGBA `vec4f(0.95, 0.25, 0.10, 1.0)`。
- Render target 采用浏览器首选 RGBA8Unorm 或 BGRA8Unorm。GPU 读回的每行 stride 向上对齐 256 bytes，验证时按 target format 转换逻辑 RGBA。

## Hello Compute

- Shader 文件 `shaders/samples/hello-compute.wgsl`，入口 `csMain`，workgroup size 为 `64×1×1`。
- Group 0 binding 0 是 `array<u32>`、read-only Storage Buffer；binding 1 是 `array<u32>`、read-write Storage Buffer。两者的元素 stride 为 4 bytes，使用 `uint32_t` 和 WGSL `u32` 对应。
- 显式 Buffer Binding range 界定数组长度。绑定 offset 满足设备实际 storage offset alignment；每个 range byte size 为 4 的倍数。
- 三维 global invocation id 转为线性 index，guard 使用两边 `arrayLength`，避免非整倍数 Dispatch 访问超出范围。
- 计算为 `f(x) = 3x + 7` 的 u32 模 2³² 算术。两次 GPU Pass 分别输出 `f(x)` 和 `f(f(x))`，CPU 参考逐项精确匹配；Buffer 前后保护区需保持初始值 `0xDEADBEEF`。

## Gaussian Shader ABI v2

逻辑数据位于 `Scene.hpp` 和 `Reference.hpp`。GPU 打包结构及转换位于 `include/hrender/renderer/gaussian/ShaderAbi.hpp`，WGSL 类型定义位于 `shaders/gaussian/abi.wgsl`。打包类型采用 IEEE 754 `f32` 和 `u32`，显式填充为零，C++ 对 size、alignment、offset、standard-layout 与 trivially-copyable 进行静态断言。

| 结构 | Alignment | Array stride | 字段及 byte offset |
|---|---:|---:|---|
| `GpuGaussian` | 16 | 64 | 0 position.xyz/opacity；16 covariance xx,xy,xz,0；32 yy,yz,zz,0；48 linear RGB,0 |
| `GpuCamera` | 16 | 176 | 0 view mat4x4f；64 projection mat4x4f；128 fx,fy,cx,cy；144 near,far,0,0；160 viewport width,height,0,0 |
| `GpuRenderParams` | 16 | 64 | 0 width,height,tileSize,tileColumns；16 tileRows,gaussianCount,maxReferences,abiVersion；32 sigmaCutoff,minVariance,alphaThreshold,alphaCap；48 linear background RGB,transmittanceCutoff |
| `GpuProjectedGaussian` | 16 | 80 | 0 center.x,center.y,depth,opacity；16 conic a,b,c,0；32 color RGB,0；48 minX,minY,maxX,maxY；64 valid,depthKey,gaussianId,0 |
| `GpuTileReference` | 16 | 16 | 0 tileId,depthKey,gaussianId,0 |
| `GpuTileRange` | 8 | 8 | 0 begin,end |

矩阵按 column-major 序列打包，世界为右手坐标、Y up，相机局部 -Z；投影深度 [0,1]。像素坐标左上为原点，边界为半开整数区间，正 viewDepth 为 `-view.z`，depthKey 是正有限 f32 的 u32 位模式。颜色采用线性 RGB，valid 标记为 u32。Tile Count 与 N+1 Exclusive Scan offsets 使用 `array<u32>`，最后一个 offset 为 totalReferences。

真实 ABI Probe 使用 group 0 的 binding 0–5 分别读取上述六种结构体数组，binding 6 为 u32 输出。两条记录的全部命名字段逐一读取并 bitcast，验证实际 WGSL field offset、matrix columns 和 array stride。[验证记录](validation/gaussian-reference.md)包含硬件读回结果。

## GPU Preprocess 与 Scan 状态

六个既有结构维持原有布局。Projection 的 group 0 binding 5 新增只读 `array<f32>`。对于 PLY 数据，每个 Gaussian 存放 3、12、27 或 48 个系数，按 R、G、B 分组，每个分组以 DC 开头。原有 RGB 场景在该位置绑定一个占位 float。Projection 用世界空间的相机到 Gaussian 方向求值，按 sRGB 解码为线性 RGB 后写入投影记录，供后续 Alpha 合成。

通用 Scan 参数单条结构体包含四个 u32（count、capacity、0、0），size 与 stride 为 16 bytes。`compute::GpuScanStatus` 与 WGSL `GpuScanStatus` 的字段偏移为 0 flags（atomic<u32>）、4 total（饱和引用总数）、8 reserved0、12 reserved1。C++ size 16、alignment 16。每帧使用单条状态记录，GPU 写入 flags 与 total，reserved 字段由 status reset 清零。

| Flag bit | 定义 |
|---|---|
| `0x1` | Scan 容量不足（包括数学总量溢出 u32） |
| `0x2` | Projection 数值不可表示 |
| `0x4` | Tile Count 发现 invalid bounds |
| `0x8` | Emit 发现无效区间 |
| `0x10` | Radix Sort 发现无效 active prefix、Histogram Scan 或目标区间 |
| `0x20` | Tile Range 发现无效引用范围或 Tile ID |
| `0x40` | Tile Raster 发现无效引用或数值 |

非零 flags 表示该帧数据无效；有效引用前缀长度为状态 total 且仅在 flags=0 时可消费。Radix Sort 将 Preprocess status 复制至独立输出 status，Range/Raster 共享该状态。GPU Display 在错误状态下输出背景，避免部分图像。Gaussian Preprocess 各绑定、容量及读回契约见 [GPU Preprocess](gpu-preprocess.md)，后续绑定见 [GPU Renderer](gpu-gaussian-renderer.md)。

Radix 使用 `vec4u` 16-byte records，key lane 0 为 primary，lane 1 为 secondary，2/3 为 payload；`RadixParams` 单条 16 bytes（capacity、blockCount、shift、keyLane），`DisplayParams` 单条 16 bytes（rowWords、bgra flag、0、0）。Raster 输出 RGBA32Float Texture，RGB 是线性合成结果，A 是剩余透射率 T；Display 输出每像素打包 32-bit sRGB RGB8 与 opaque alpha，按 Canvas RGBA/BGRA 正确通道顺序及 256-byte row stride 复制。

Diagnostics 的 `FrameCounters` 单条 16 bytes（0 visible、4 references、8 flags、12 reserved），GPU 使用 workgroup reduction 与 atomic add 计算 visible，随后复制真实 render status。Raster Capture 参数为 16 bytes（count、width、0、0），输出 `array<vec4f>`（linear RGB、T，16-byte stride）前缀。其他字段捕获读回现有 ABI Buffer 前缀，由 Host 按已声明字段偏移提取 f32/u32。详见 [Engine + Diagnostics](engine-diagnostics.md)。
