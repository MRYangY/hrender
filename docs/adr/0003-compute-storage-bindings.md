# ADR 0003 — Compute Storage Buffer 与资源绑定

状态：Accepted

日期：2026-12-23

## 决策

- 使用同一 RHI Device、Queue、CommandEncoder 和 SubmissionToken，Compute 不依赖 Surface。加入 ComputePipeline、ComputePassEncoder 与 ResourceSet，初期提供显式 group 0 Storage Buffer layout，区分 read-only 与 read-write 并声明最小绑定尺寸。
- 使用实际设备 limits 检查绑定数量、offset 和 size，以及 XYZ Dispatch。Buffer 复制采用显式字节区间，MapRead staging 与 Storage Buffer 分离；readback 增加显式映射范围，保留完整 Buffer 读回。
- 依赖关系通过 Pass 顺序和 WebGPU 的资源可见性规则实施。计算阶段间不插入 CPU 同步或读回，只有验证路径等待提交完成并映射 staging Buffer。
- Hello Compute 使用固定的 WGSL 和 CPU `uint32_t` 参考，覆盖零工作组、单元素、workgroup 边界、非整倍数与多维 Dispatch；浏览器测试独立核对结果和实际 WebGPU API 调用。

## 影响

后续 Projection、Count、Scan、Sort 等算法可复用 Storage Buffer、ResourceSet 和 Compute Pass。完整 Compute Profile 所需的 Storage Texture、Uniform Buffer、间接 Dispatch、跨后端能力与一致性测试在实际算法需要时扩展。工具链继续使用 [ADR 0002](0002-browser-webgpu.md) 固定的 Emscripten / Emdawnwebgpu。
