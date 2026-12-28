# Hello Compute 实机验证

日期：2026-12-23

阶段：v0.1.0 Compute

## 测试环境

| 项目 | 实测值 |
|---|---|
| 操作系统 | Windows |
| GPU | NVIDIA GeForce RTX 3060（Ampere） |
| GPU 驱动 | 32.0.15.8180 |
| 浏览器 | Chrome 159.0.8154.108 |
| WebGPU adapter | vendor=nvidia，architecture=ampere，isFallbackAdapter=false |
| Emscripten / Emdawnwebgpu | 4.0.20 / v20251002.162335 |
| Storage Buffer binding limit | 134,217,728 bytes |
| Storage bindings per shader stage | 8 |
| Storage buffer offset alignment | 256 bytes |
| Max compute invocations per workgroup | 256 |
| Max workgroups per dimension | 65,535 |

## 测试与结果

每组把确定性的 u32 输入从上传 Buffer 复制至 Storage Buffer，然后在同一个 CommandBuffer 中录制两个独立 Compute Pass。第一个 Pass 计算 `f(x) = 3x + 7`，第二个 Pass 直接消费 GPU 产生的中间数据并计算 `f(f(x))`。两个结果随后 GPU Copy 到 staging Buffer 的不同非零 offset，提交完成后分别执行映射读回。所有算术均为 u32 模 2³²。

本机每组比较两阶段所有有效元素和 Buffer 前后保护区，CPU 参考要求精确匹配。重复运行两轮结果一致，以下为单轮结果。

| 元素数 | 工作组 XYZ | 结果值比较数 | 保护值比较数 | 第二阶段校验和（hex） | 结果 |
|---:|---|---:|---:|---|---|
| 0 | 0×1×1 | 0 | 134 | 00000000 | PASS |
| 1 | 1×1×1 | 2 | 132 | 0000001c | PASS |
| 63 | 1×1×1 | 126 | 132 | 6bd0dc21 | PASS |
| 64 | 1×1×1 | 128 | 132 | 504dc655 | PASS |
| 65 | 2×1×1 | 130 | 132 | e3276908 | PASS |
| 257 | 5×1×1 | 514 | 132 | 1887eee8 | PASS |
| 1025 | 3×3×2 | 2050 | 132 | 6aeeee68 | PASS |

每轮共比较 2,950 个计算结果与 926 个保护值；两轮共 5,900 个计算结果和 1,852 个保护值，全部匹配。

自动化测试通过浏览器实际 WebGPU API 观测每组 `Copy → Dispatch → Dispatch → Copy → Copy → Submit → Map → Map`，并分别核对区间和 workgroup 参数。每轮 14 次 Dispatch、21 次 Buffer Copy、7 次 Submit 与 14 次 Map，两个 Compute Pass 之间无 CPU 读回。零 Dispatch 不修改任何输出或保护值。

同时验证非法 Storage/MapRead usage、重复布局、非 Storage 资源、未对齐绑定、重叠可写绑定、非法 Copy 范围或 usage、缺少 Pipeline/ResourceSet、超出设备 workgroup 数量限制、Pass 未结束或 Encoder 已完成、非法 Map 区间等错误路径。浏览器无意外 JavaScript 异常或 WebGPU 验证错误。

## 构建与回归

Native Debug 与 Release CTest 各通过 2/2；WASM `web-release` 构建通过；Hello Triangle 的真实 GPU 渲染、Resize、重复初始化及设备错误回归通过。

```powershell
node tests/gpu/hello-compute.mjs 'C:\Program Files\Google\Chrome\Application\chrome.exe'
```

报告 `build/verification/hello-compute-report.json` 记录真实浏览器 GPU 信息、每轮所有结果及实际 API 调用，`build/verification/hello-compute.png` 为实际示例截图。复现与构建方式参见[构建指南](../build-guide.md)。
