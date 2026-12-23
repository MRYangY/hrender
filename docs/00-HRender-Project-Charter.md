# HRender × 3DGS Rendering Lab 总体纲领

> **文档版本：** v1.0（架构规划）  
> **日期：** 2026-12-23  
> **范围：** 双仓库定位、技术方向、依赖边界、发布机制与长期路线  
> **状态：** 项目代号 HRender 已确认；本文件为设计基线，不表示新仓库、引擎或 SDK 已实际创建或发布。

配套设计文档：[HRender 引擎仓库技术设计](01-HRender-Engine-Architecture.md) · [3DGS Rendering Lab 仓库工程规范](02-3DGS-Rendering-Lab-Architecture.md)。

## 1. 背景与动机

现有 [MRYangY/3dgs-rendering-lab](https://github.com/MRYangY/3dgs-rendering-lab) 是面向图形开发者的 3D Gaussian Splatting（3DGS）技术系列，已经形成双语文章、在线实验、实际录屏和自动化测试相结合的发布方式。

| 已有篇章 | 学习目标 |
|---|---|
| Lab 01 · Beyond Triangles | 比较 Mesh、点云与 Gaussian 场景表达 |
| Lab 02 · Rendering a Single Gaussian | 理解单高斯的三维到屏幕空间投影 |
| Lab 03 · Sorting & Blending | 理解深度排序、Alpha 合成与提前终止 |
| Lab 04 · Gaussian Rasterizer | 理解 Tile、Prefix Sum、Radix Sort 和逐像素合成 |

现有 Lab 04 的 WebGPU 模式已在 GPU 上执行合成；投影、分桶、排序等仍由 CPU 负责。这为 Lab 05 提供自然的承接点：把教学版渲染算法演进为完整 GPU 渲染流水线。

但如果在每篇文章中重新实现一套 Renderer，算法、资源管理、Shader、平台接入和测试会不断重复。即使把通用引擎直接放入 3dgs-rendering-lab，仓库名称与教学定位也会逐渐限制引擎向 Mesh/PBR、GPU Compute、Android、XR 和神经渲染方向扩展。

因此决定独立维护 **HRender**：一个真正可复用、持续演进的跨平台渲染引擎。3DGS Rendering Lab 是 HRender 的首个应用与教学场景，而不是引擎的所有者。

## 2. 项目愿景与边界

**HRender — A cross-platform, extensible rendering engine for real-time graphics research and experimentation.**

以实时图形渲染与工程研究为中心，长期覆盖：

- 传统实时渲染：Mesh、材质、PBR、光照、后处理。
- 新型场景表达：Gaussian Splatting、动态高斯、Mesh 与 Gaussian 混合渲染。
- 通用 GPU 计算：Scan、Sort、Reduction、GPU-driven 数据流。
- 多平台：浏览器、Windows/Linux 桌面、Android，逐步扩展 OpenXR；macOS 等平台按后端实际验证。
- 可观测、可测试、可被工具操作的引擎 API，为神经渲染实验与未来 AI Agent 集成预留边界。

**不是当前目标：** 完整游戏引擎、游戏玩法、物理模拟、音频、全功能编辑器、训练框架或一次性实现所有渲染 API。先建立可正确运行、可验证的最小引擎，再按应用场景扩展。3DGS 训练与场景重建可另行研究，不阻塞 Rendering Lab 主线。

## 3. 双仓库战略

| 维度 | HRender | 3DGS Rendering Lab |
|---|---|---|
| GitHub 仓库 | 拟建 `MRYangY/hrender` | 已有 `MRYangY/3dgs-rendering-lab` |
| 定位 | 通用跨平台渲染引擎 | 3DGS 技术教学与内容传播 |
| 核心语言 | C++20、Shader | TypeScript/HTML/CSS；旧 Demo 保留 JS |
| 主要产物 | Native SDK、Web SDK、测试与最小 Samples | 双语文章、在线 Demo、真实截图/GIF、实验数据 |
| 负责内容 | 引擎核心、RHI、渲染算法、平台适配、资源管理、诊断 | 教学交互、课程场景、说明、文章发布 |
| 发布节奏 | 按引擎能力发布 SemVer | 按 Lab 编号与文章计划发布 |
| 依赖 | 不依赖任何 Lab 仓库 | Lab 05 起依赖固定版本的 HRender Web SDK |

```mermaid
flowchart TB
    LAB["3DGS Rendering Lab<br/>文章 / Web Demo / 实验场景"]
    OTHER["未来应用或其他 Lab<br/>Native Viewer / Android / XR"]
    SDK["HRender SDK<br/>Web: WASM + JS/TS API<br/>Native: C++ API + CMake"]
    CORE["HRender<br/>Scene / Assets / Renderer / GPU Algorithms"]
    RHI["RHI + Render Graph / Pass Scheduler"]
    WEB["WebGPU"]
    VK["Vulkan"]
    GL["OpenGL / OpenGL ES"]
    LAB -->|"固定 SDK 版本"| SDK
    OTHER -->|"固定 SDK 版本"| SDK
    SDK --> CORE
    CORE --> RHI
    RHI --> WEB
    RHI --> VK
    RHI --> GL
```

依赖箭头仅从应用指向引擎。HRender 不得反向引用 Lab 源码、教学 UI 或 Lab 专属资源。

### 3.1 硬性架构原则

1. **One Engine.** Lab 05 起需要渲染引擎的所有实验复用 HRender；不再复制一套 JS/C++ Renderer。
2. **Backend independence.** 共享的渲染算法与业务场景不直接调用具体图形 API；通过 RHI、后端能力和显式算法变体实现跨平台。
3. **Web for education.** 教学端优先 WebGPU，通过 C++ → WASM 的共享引擎接入浏览器，而非为浏览器另写一套引擎。
4. **Incremental development.** 先实现 WebGPU 最小闭环，再引入 Vulkan 验证抽象；OpenGL/GLES 后续逐步实现。未实现的后端明确标记，不以空壳或模拟支持替代真实能力。
5. **Reproducibility.** 已发布文章、在线 Demo、SDK 版本和性能数据可以关联到具体源码及构建产物。
6. **Preserve legacy.** Lab 01–04 的代码、文章、图片/GIF 和现有在线路径不得迁移、重构或改写。后续只对必要根级入口/发布配置做增量更新并回归验证。
7. **Correctness first.** 重要 GPU 算法有共享 CPU Reference、数据布局契约、自动化回归和实际设备验证；性能与宣传以实测为准。

## 4. HRender 仓库总览

详见配套技术设计。初期建议建立最小模块，目录随功能到达再创建。

```text
hrender/
├── include/hrender/      # 公共 C++ SDK
├── src/
│   ├── core/             # 生命周期、错误、日志、基础类型
│   ├── math/
│   ├── platform/         # Browser / Desktop / Android（逐步）
│   ├── rhi/
│   │   └── backends/     # webgpu / vulkan / gl（GL/GLES共享适配）
│   ├── renderer/         # pass graph、gaussian、mesh等
│   ├── scene/
│   ├── assets/
│   └── diagnostics/
├── shaders/
├── bindings/web/         # WASM 桥接及 Web SDK
├── samples/              # 最小 API 使用样例，不包含教学系统
├── tests/
├── benchmarks/
├── tools/
├── cmake/
├── docs/
├── .github/workflows/
├── CMakeLists.txt
├── CMakePresets.json
├── AGENTS.md
├── ROADMAP.md
├── CHANGELOG.md
├── README.md
└── LICENSE
```

主路线为 C++20 + CMake，Web 使用 Emscripten/Emdawnwebgpu 接入 WebGPU；Native 逐步实现 Vulkan、OpenGL/OpenGL ES。引擎内提供统一场景接口、资源、GPU 命令、渲染算法与诊断能力。Shader 跨目标编译作为后续专项，不要求首版自研编译器。

新仓库建议采用 MIT License，与已有教学仓库兼容；正式创建时检查第三方依赖许可证并保存 notices。命名与仓库/包的可用性尚需核验。

## 5. 3DGS Rendering Lab 仓库总览

保持现有仓库与前四篇原始目录。Lab 05 起引入新的 SDK 消费方式、共用教学 UI 和 CI 发布机制。

```text
3dgs-rendering-lab/
├── articles/
│   ├── 01-beyond-triangles/        # 不变
│   ├── 02-single-gaussian/         # 不变
│   ├── 03-sorting-and-blending/    # 不变
│   ├── 04-gaussian-rasterizer/     # 不变
│   └── 05-gpu-renderer/           # 新
├── demos/
│   ├── 01-beyond-triangles/        # 不变
│   ├── 02-single-gaussian/         # 不变
│   ├── 03-sorting-and-blending/    # 不变
│   ├── 04-gaussian-rasterizer/     # 不变
│   ├── 05-gpu-renderer/           # HRender Web SDK 应用
│   ├── shared/                    # Lab 05+ 共用 UI 和实验基础设施
│   └── publication.test.cjs       # 原发布检查继续执行
├── assets/                        # 新教学共享资源
├── tools/                         # SDK 获取、构建、真实录屏等
├── docs/                          # 教学仓库规范、版本清单
├── .github/workflows/              # 可复现 Pages 构建
├── README.md
├── README.zh-CN.md
├── AGENTS.md
└── index.html
```

从 Lab 05 开始，Demo 只负责输入、交互、可视化和实验编排，不在 Demo 中重新实现投影、扫描、排序、光栅化或 GPU 初始化。对真实 GPU Buffer 的检查由 HRender 的诊断 API 提供，必要的教学缓存与图表在 Lab 侧处理。前四篇可以作为原理参考和回归数据来源，但新引擎不能依赖它们运行。

## 6. 双仓库依赖与发布契约

### 6.1 Web SDK

```mermaid
flowchart LR
    SRC["HRender C++ + WGSL"] --> CI["HRender CI<br/>固定 emsdk / Emdawnwebgpu"]
    CI --> RELEASE["GitHub Release<br/>Web SDK tarball + SHA-256 + manifest"]
    RELEASE --> PIN["Lab 05 的 sdk.lock.json<br/>固定版本 / Git SHA / 包哈希"]
    PIN --> BUILD["获取 SDK → npm ci → Vite 构建"]
    BUILD --> PAGES["GitHub Pages<br/>保留既有路径"]
```

首个 SDK 通过引擎仓库的 Release Artifact 分发即可，不必提前申请 npm scope。暂定包名 `@haimiandev/hrender`，实际是否可注册未核验。包至少包含 Emscripten JS/WASM、TypeScript 声明、许可证、版本/构建清单及必要 Shader 资源。

在 Lab 侧，每个新 Demo 固定引擎版本、Git commit、Release 文件名和 SHA-256。构建前下载到约定的本地缓存路径并验证哈希，再通过该 Demo 自身的 package-lock.json 使用 npm ci。构建读取明确的固定版本，不使用 latest，也不在浏览器里直接依赖不固定的 CDN 源码。

本地开发可设置 SDK 路径使用本地构建产物快速联调，但不得进入发布流水线。未来 npm 正式发布后，可以切换为精确版本约束，保留锁文件与完整性信息。

### 6.2 Native SDK

其他 Native 应用可通过 CMake FetchContent（固定 commit/tag）、Git Submodule 或经校验的预编译 SDK 依赖 HRender。SDK 的头文件、库和 GPU Shader 版本必须一致。引擎不应要求消费者启用所有后端或引入所有平台依赖。

### 6.3 引擎与文章独立版本

| 对象 | 版本规则 |
|---|---|
| HRender | SemVer、Git Tag、CHANGELOG，0.x 阶段仍需明确破坏性变更 |
| Lab | 课程编号独立，记录固定 SDK 版本/commit/哈希 |
| 教学发布 | 固定构建产物，历史 Demo 不随引擎 main 自动升级 |
| 性能数据 | 记载引擎版本、设备、后端、浏览器/驱动、分辨率、场景规模、测量方法 |

Lab 05 **目标**依赖首个 HRender v0.1.0 发布版；后续文章按功能需求选择实际版本，不规定一篇必对应一个新主版本或次版本。旧文章如需修正，应显式变更对应 SDK pin、图片及数据，而非静默替换。

## 7. 技术路线与阶段规划

| 阶段（目标版本） | HRender 目标 | 验收产物 | 教学关联 |
|---|---|---|---|
| Foundation / v0.1 | C++/CMake、RHI、WebGPU/WASM、CPU Reference、GPU Gaussian 全流水线 | Browser Hello Triangle/Compute、3DGS 对照、Web SDK | Lab 05 |
| Multi-backend / v0.2 | Vulkan 作为真实第二后端、跨后端验证、Shader 构建规范 | Native Viewer、同场景结果对照 | GPU 后端与数据布局实验 |
| General rendering / v0.3 | Mesh、材质、PBR/IBL、轻量 Render Graph 演进、Gaussian 性能专项 | Mesh Viewer、混合前的独立路径 | SH、真实 PLY、GPU 优化 |
| Mobile & compatibility / v0.4 | OpenGL 4.3+、GLES 3.1+ Compute Profile、Android NDK、较低能力兼容策略 | 实际设备运行及性能报告 | 移动端渲染专题 |
| Hybrid rendering / v0.5 | Mesh 与 Gaussian 深度/合成、动态高斯、新视角与神经渲染实验 | 可验证混合渲染样例 | Hybrid/Dynamic 3DGS |
| Spatial & AI tools / v0.6+ | OpenXR、双目、诊断、机器可读场景接口、Agent 操作工具 | XR 原生样例、可复现工具调用 | XR / AI 图形专题 |

上述版本仅用于阶段计划，具体功能顺序可随研究需要调整。WebGPU 是教学优先实现的第一个真实后端，跨平台支持最终以设备能力和验证矩阵为准，不追求所有后端在任意设备上功能完全一致。

### 7.1 Lab 05 推荐标题与范围

- 中文：《3DGS 渲染实验室 05｜从 CPU 到 GPU：构建完整的高斯渲染流水线》
- 英文：*3DGS Rendering Lab 05 | From CPU to GPU: Building a Gaussian Splatting Renderer*
- 主线：对照 Lab 04 CPU 前处理 + GPU 合成的历史方案，展示 HRender 如何使投影、Count、Scan、Emit、Sort、Range 和 Raster 等核心阶段在 GPU 执行。
- 文章聚焦 GPU 数据流和正确性，不写成 HRender 全引擎架构教程。新引擎的通用架构另外通过 HRender 文档维护。
- 先完成真实 Demo、正确性验证、实机测量与录屏，再写双语完整文章，避免虚构性能数据。

## 8. 开发与治理

每项新功能按下列原则归属：如果另一个应用也需要该能力，且不包含课程布局或教学文案，应放入 HRender；如果仅针对学习者的交互与解释，放入 3DGS Rendering Lab。对于两仓库共同变化，先合并引擎 API 及测试，再锁定 SDK、更新教学调用。禁止在 Lab 临时修补一套引擎算法并长期保留。

建议在 HRender 使用 ADR（Architecture Decision Record）记录跨后端契约、Shader 选型、资源生命周期等关键决策；Lab 记录每篇文章的 SDK pin、实验设计与产物。公共 API 以实际可运行 sample 验证，文档中不把规划功能写成已实现。

开发任务的完成标准不只是能编译，还包括：通过适用测试、有明确错误/能力提示、可复现构建、不违反仓库依赖方向；教学任务还需满足双语、真实 GIF、在线路径及历史回归。

## 9. 第一批实施步骤

1. 核验并创建 HRender 独立开源仓库（本次未创建），提交架构基线、AGENTS.md 与开发文档。
2. 建立最小 C++ 工程、Core、RHI、WebGPU 与 WebAssembly 构建及错误处理。
3. 运行真实 WebGPU Hello Triangle 与 Hello Compute，发布前完成最小设备验证。
4. 逐步实现 GPU Gaussian Pipeline 与 CPU Reference；固定测试场景并验证每阶段结果。
5. 生成首个 Web SDK（目标 v0.1.0），记录构建 commit、工具链和哈希。
6. 在 3dgs-rendering-lab 新增 Lab 05，固定 SDK 版本，完成教学 UI。
7. 回归 Lab 01–04；验证新增 Demo Pages、实测截图/录屏、双语文章，发布 Lab 05。
8. 根据实测与后续需求逐步开发 Vulkan 第二后端及其他能力。

## 10. 主要风险与处理

| 风险 | 处理 |
|---|---|
| 自研引擎过度设计，影响文章节奏 | 以 Lab 05 最小闭环为首要目标；没有第二个使用场景的抽象暂缓 |
| RHI 退化为某一种 API 的复制 | 明确资源与执行语义，尽早用真实 Vulkan 后端检验 |
| Shader 跨目标语义差异 | ABI 与绑定规范先行；采用跨编译前先验证代表性 Compute kernels |
| WebGPU/GLES Limits 或 GPU 支持差异 | Profile + Capabilities；限制场景规模，降级路径需真实实现 |
| SDK 更新破坏旧文章 | 独立版本、不可变 release 构建产物、每个 Demo 精确锁定 |
| GitHub Pages 引入新构建后破坏旧路径 | 静态拷贝原文件，定向构建新 Demo，部署前后回归 |
| 性能数据不具有跨设备可比性 | 记录条件，区分 GPU 时间与端到端时间；不能测量时明确 N/A |
| AI 生成插图被误认为实测 | 正式技术图优先真实截图/程序化示意，标记任何概念图和未验证结论 |

## 11. 文档管理与参考

本纲领与两份仓库设计文档构成同一套基线。若后续改变跨仓库边界、SDK 发布契约、前四篇保护规则或主要技术路线，应同步更新相关文档与 ADR，而不是只修改某一个仓库。

参考：
- [现有 3DGS Rendering Lab](https://github.com/MRYangY/3dgs-rendering-lab)
- [Emscripten WebGPU 支持](https://emscripten.org/docs/porting/multimedia_and_graphics/WebGPU-support.html)
- [Dawn / Emdawnwebgpu](https://github.com/google/dawn/tree/main/src/emdawnwebgpu/pkg)
- [3DGS 原始论文与官方项目](https://repo-sam.inria.fr/fungraph/3d-gaussian-splatting/)
- [Khronos Vulkan Registry](https://registry.khronos.org/vulkan/)
- [WebGPU Specification](https://www.w3.org/TR/webgpu/)

**最终原则：HRender 是持续积累的技术资产，3DGS Rendering Lab 是研究成果的教学、验证与传播载体。**
