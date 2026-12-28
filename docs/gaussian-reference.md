# Gaussian Reference 数学与渲染契约

## Scene 与坐标系

HRender Native 与 WASM 共享 `Scene`、`Camera`、`GaussianFixture` 和 CPU Reference。GLM 1.0.1 的向量、矩阵和四元数用于逻辑数学数据，Shader ABI 由独立打包结构定义。

- 右手世界坐标，+Y up，相机局部 -Z 朝前。相机 orientation 是局部到世界的单位四元数，GLM 构造参数顺序为 `w,x,y,z`，输入非零四元数归一化。
- 列向量、column-major 矩阵，`view = Rᵀ · Translate(-position)`；显式使用 RH_ZO perspective，NDC 深度 `[0,1]`。
- 正 viewDepth `d = -view.z`，以 Gaussian 中心的 near/far 范围作深度裁剪，near 和 far 边界包含在内。此阶段不切割跨近平面的 Gaussian 椭球。
- 连续图像坐标以左上为原点、X 向右、Y 向下。像素 `(x,y)` 的采样中心为 `(x+0.5,y+0.5)`；视口中心为 `(width/2,height/2)`。

`Scene` 保存规范 Gaussian asset 与 `GaussianInstance`，Asset ID 为该 Scene 内的插入索引。Gaussian 使用本地位置、三个正标准差、旋转、线性 RGB 和 [0,1] opacity。Instance 具有平移、归一化旋转、正非均匀 scale。Snapshot 以 instance 插入顺序、asset 内顺序展开；Gaussian ID 为 snapshot 数组索引。

对 local rotation `R_g`、local scale `S_g=diag(σx,σy,σz)`，instance 的线性变换 `A=R_i·S_i`，定义世界协方差 `Σ_world = (A·R_g·S_g)(A·R_g·S_g)ᵀ`。中心为 `A·position+t_i`。Scene 验证有限参数、正尺度和正定协方差，因为投影和 conic 需要可逆协方差。

## Perspective 与屏幕 conic

方形像素的焦距为 `fx=fy=(height/2)/tan(verticalFov/2)`。相机坐标 `(X,Y,Z)`、`d=-Z`，像素中心为

```text
u = cx + fx * X / d
v = cy - fy * Y / d
J = [ fx/d     0      fx*X/d² ]
    [   0    -fy/d   -fy*Y/d² ]
Σ_view   = R_view * Σ_world * R_viewᵀ
Σ_screen = J * Σ_view * Jᵀ + minVariance * I
```

`minVariance` 单位为 px²，默认 0.3；可设 0 验证解析投影。屏幕协方差编码为 `(xx,xy,yy)`。Conic `Σ_screen⁻¹` 编码为 `(a,b,c)`，`q = a·dx² + 2b·dx·dy + c·dy²`。CPU 计算使用 double 中间量，投影记录最终存储 f32，后续 GPU 对小数结果采用明确容差。

默认 sigma cutoff 为 3，保守矩形半径 `rx=k√xx`,`ry=k√yy`，floor/ceil 得到半开整数像素 bounds 并裁剪至视口；真正椭圆覆盖由 Raster 的 `q ≤ k²` 决定。完全离屏、深度范围外或零 opacity 的 Gaussian 标记为不可见。数值不可表示的输入返回错误。

## CPU Reference 阶段

`renderReference()` 返回完整 `ReferenceFrame`，包含 camera、tile grid、projected、tileCounts、offsets、emitted、sorted、ranges 及最终图像。

1. Projection/Cull 每个输入保留一条 ProjectedGaussian，valid flag 表示可见性。
2. Tile Count 对半开 pixel bounds 计算重叠 Tile。Tile 大小默认 16；列数与行数使用 ceil division。
3. Exclusive Scan 返回 N+1 个 u32 offsets，offsets[0]=0，最后元素为引用总数。超出 `maxReferences` 返回 CapacityExceeded，默认预算 4,194,304；图像 `maxPixels` 默认 16,777,216。
4. Emit 根据 offsets 写入引用，先按 Gaussian ID 顺序、内部按 Tile 行优先顺序生成。Tile ID 为 `tileY*columns+tileX`。
5. Stable Sort 以正有限 f32 viewDepth 的 bitcast u32 作为 depthKey，先稳定按 depthKey 排序再稳定按 tileId 排序。等深引用保留 Emit 顺序；CPU 采用 `std::stable_sort`，后续 GPU 阶段以稳定 Radix Sort 实现相同语义。
6. Range 为每个 Tile 产生半开 `[begin,end)`，空 Tile 为 `{0,0}`，其他范围覆盖相应已排序引用。
7. Raster 对每个像素按 tile range 从近到远依次处理椭圆。`alpha = min(alphaCap, opacity·exp(-q/2))`；q 超过 sigma² 或 alpha 小于 alphaThreshold 时跳过。默认 alphaCap=0.99、alphaThreshold=1/255、transmittanceCutoff=1e-4。

```text
C = 0; T = 1
for each covered splat in sorted order:
    C += T * alpha * linearColor
    T *= 1 - alpha
    if cutoff > 0 and T <= cutoff: break
C += T * linearBackground
```

`ReferencePixel` 保存线性合成 RGB 与剩余透射率 T；early termination cutoff=0 关闭提前停止。Native 示例只在写 PPM 时使用标准 sRGB 转换并量化到 RGB8。该 CPU 参考路径供独立验证、教学和明确 CPU 模式调用。完整 GPU Gaussian Renderer 已按同一参考语义实现 Preprocess、稳定 Radix Sort、Tile Range 与 Raster，GPU 线性输出纹理和实际 Canvas 像素均逐项对照验证。

## GPU preprocess 绑定约定

现有 RHI 使用 group 0 显式 Storage bindings。各阶段的 WGSL kernel 采用以下布局，具体分层 Scan 布局和状态标志见 [GPU Preprocess 契约](gpu-preprocess.md)。

| 阶段 | group 0 binding |
|---|---|
| Projection/Cull | 0 `array<GpuGaussian>` read；1 `GpuCamera` read；2 `GpuRenderParams` read；3 `array<GpuProjectedGaussian>` read_write；4 status read_write |
| Tile Count | 0 projected read；1 params read；2 counts `array<u32>` read_write；3 status read_write |
| Scan | Block scan、递归 block sums、下行 offset carry、finalize；输出 N+1 offsets 及饱和 total |
| Emit | 0 projected read；1 params read；2 offsets read；3 references `array<GpuTileReference>` read_write；4 status read_write |

具体结构布局见 [Shader ABI v1](shader-abi.md)，字段位模式已通过真实 GPU Probe 校验。[逐阶段实机结果](validation/gaussian-preprocess.md)记录浮点容差、精确离散对照及容量边界。
