# WebGPU 真实 3DGS PLY 验证

## 共同验收资产

Wakufactory 发布的 `20240324_kouen2.ply` 是 Scaniverse 原样导出的未压缩二进制小端 PLY。文件有 162,322,277 字节，包含 687,800 个 Gaussian 和 SH3。作者将样本数据以 CC0 发布。[作者与许可证](https://www.wakufactory.jp/wxr/splats/sample.html) · [源文件](https://wakufactory.sakura.ne.jp/assets/ply/20240324_kouen2.ply)

```text
SHA-256 0a56aad617f2542428fb7e5c99d104627ba8b7de06d623e92e719956ffce253f
```

## 实机结果

Windows 上使用 Chrome 159.0.8154.113 和 RTX 3060（驱动 32.0.15.8180）。独立消费者安装 SDK 候选 tarball，核对原文件哈希并导入全部记录。渲染目标为 1920 × 1080，Tile 为 16 × 16，引用预算为 1,500,000。固定相机路径从 `[0, 1, 2]` 出发并返回，位置及水平旋转的路径定义见 `tests/gpu/gaussian-ply.mjs`。

| 指标 | 一轮实测 |
| --- | ---: |
| 8 帧预热后 36 帧的平均帧率 | 33.41 FPS |
| 帧完成间隔 P50 / P95 | 28.8 / 37.9 ms |
| 本机 HTTP 加载与解析 | 571.5 ms |
| 导入时 WASM 线性内存容量峰值 | 338,624,512 字节 |
| 引擎统计的 GPU Buffer / Texture 分配 | 324,518,632 / 33,177,600 字节 |
| 起始视角的可见 Gaussian / Tile 引用 | 333,319 / 1,022,992 |

固定路径最多两帧在途，统计的是端到端帧完成间隔。加载耗时包含本机文件传输和 C++ 解码。内存数字分别描述 WASM 线性内存和引擎管理的 GPU 资源。性能采样在初始诊断 Capture 结束后开始，采样帧不触发 GPU 调试读回。

独立消费者测试覆盖两种 PLY 属性布局、SH0–SH3、截断文件错误及小场景的 GPU 颜色与投影。两组实景视角与 GaussianSplats3D 0.4.7 检查了排水口和地面轮廓的位置、比例与朝向。近景几何一致，远景亮度与半透明边缘有差异。测试使用相同原文件和相机姿态。

复测命令见[构建指南](../build-guide.md)。现有 Native CTest、WebGPU ABI、渲染流水线及 Engine Diagnostics 回归通过。
