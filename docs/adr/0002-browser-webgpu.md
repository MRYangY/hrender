# ADR 0002 — Browser WebGPU 后端

状态：Accepted

日期：2026-12-23

## 决策

- 固定 Emscripten 4.0.20 及其 remote port 内嵌的 Emdawnwebgpu `v20251002.162335`，采用 `--use-port=emdawnwebgpu` 编译与链接。Dawn C++ wrapper 保持在 backend 私有实现中。
- Device、Canvas Surface、Buffer、Pipeline、Encoder 与单逻辑 Queue 采用最小 RHI 接口，支持 GPU 资源 RAII、一次性 CommandBuffer、提交完成 token 和显式读回。
- 浏览器使用 Asyncify 等待 device / pipeline 初始化、配置验证、显式 GPU 完成与映射操作。常规帧录制和提交保持同步执行，浏览器返回事件循环后呈现。
- 通过 GPU 纹理复制、staging Buffer map 和像素检查验证 Hello Triangle。自动测试要求非 fallback 的真实 WebGPU adapter。

## 依赖与许可

| 依赖 | 版本与来源 | 许可 |
|---|---|---|
| Emscripten | 4.0.20，https://github.com/emscripten-core/emscripten/tree/4.0.20 | MIT / University of Illinois NCSA |
| Emdawnwebgpu | `v20251002.162335`，https://github.com/google/dawn/releases/tag/v20251002.162335 | BSD-3-Clause 与 Emscripten MIT / NCSA |

Port 文件记录的 SHA-512 为 `ed15672c2c495a77c764929e6979f4e155bf8b9c46dee5b0f234f3208a708bc2b846d89eef345b725d03454b56d549531f48fc84ff2afe7627d14115893b0fb0`。第三方代码由工具链下载，后续 SDK 发行包应随实际分发内容附带第三方许可证及 notices。

参考 [Emscripten WebGPU](https://emscripten.org/docs/porting/multimedia_and_graphics/WebGPU-support.html) 和 [WebGPU C++ app](https://developer.chrome.com/docs/web-platform/webgpu/build-app)。
