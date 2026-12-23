# HRender 引擎仓库技术设计与实施规范

> **版本：** v1.0（规划基线） · **日期：** 2026-12-23  
> **仓库：** 拟建 `MRYangY/hrender` · **命名空间：** `hrender::`  
> **受众：** 引擎开发人员、后续 Code Agent、开源贡献者。  
> **状态：** HRender 为确认的项目代号；本文件的接口、目录、命令、依赖和版本均是实施规范或待验证选型，不表示已经实现或发布。

上位文档：[总体纲领](00-HRender-Project-Charter.md)。消费端规范：[3DGS Rendering Lab 仓库工程规范](02-3DGS-Rendering-Lab-Architecture.md)。

## 1. 背景、目标与非目标

HRender 是一个独立的 C++ 跨平台实时渲染引擎，支持多种场景表达与 GPU 计算。首个实际消费者为 3DGS Rendering Lab 第五篇，此后可以持续服务 GPU 算法、PBR、Android、XR 和神经渲染实验。

- **独立性：** 不引用 3dgs-rendering-lab 源码、页面、教学 UI 或其私有资产；依赖方向只能由消费者指向 HRender。
- **共用核心：** Web 与 Native 使用同一套 C++ 场景、渲染器和 GPU 算法调度层；本地平台接入与后端不同不等于两套引擎。
- **可替换后端：** WebGPU、Vulkan、OpenGL、OpenGL ES；先完成 WebGPU，再实现 Vulkan，其他阶段逐步增加。
- **可观测：** 提供通用、异步的 Debug Capture 与 Frame Statistics，让教学应用能检查真实计算结果。
- **可嵌入：** Web SDK、Native C++ SDK，未来可增加 Android/JNI、OpenXR 和工具绑定。
- **可验证：** CPU Reference、阶段级正确性、API validation、真实设备测试、可复现构建。

不在 v0.1 范围内：完整材质系统、超大场景流式加载、完整 ECS、跨设备资源热迁移、完整 Render Graph 优化、任意 Shader 自动翻译、训练/可微渲染、Neural Renderer、Android/XR 正式支持、所有图形 API 同步发布。未实现功能不能以假实现、空壳类或 CPU 伪装 GPU 交付。

## 2. 分层架构与依赖方向

```mermaid
flowchart TB
    APPS["External Apps / Samples<br/>3DGS Lab · Desktop · Android · XR"]
    API["Public SDK / Web Binding<br/>Engine · Scene · Asset · Frame · Diagnostics"]
    FRAME["Engine Runtime<br/>Lifecycle · Scene Snapshot · Camera · Assets"]
    RENDER["Renderer<br/>Gaussian · Mesh · Debug · Postprocess"]
    GRAPH["Pass Graph Lite<br/>资源依赖 / 状态 / 调度"]
    COMPUTE["Reusable GPU Algorithms<br/>Scan · Sort · Reduction"]
    RHI["RHI<br/>Device · Queue · Resource · Pipeline · Command"]
    WEB["WebGPU Backend"]
    VK["Vulkan Backend"]
    GL["GL Backend<br/>Desktop GL / GLES profiles"]
    PLATFORM["Platform Adapters<br/>Browser / Window / Android / XR"]
    CORE["Core / Math<br/>基础类型 · 日志 · 错误 · 数学"]
    DIAG["Diagnostics<br/>Capture · Stats · Validation"]
    APPS --> API --> FRAME --> RENDER --> GRAPH --> RHI
    RENDER --> COMPUTE --> RHI
    RHI --> WEB
    RHI --> VK
    RHI --> GL
    API --> PLATFORM
    WEB --> PLATFORM
    VK --> PLATFORM
    GL --> PLATFORM
    FRAME --> CORE
    RHI --> CORE
    RENDER --> DIAG
    RHI --> DIAG
```

箭头表示调用/依赖方向，Core 作为低层基础可由各模块使用；Diagnostics 使用抽象数据与回调，避免反向依赖 Renderer 实现。

| 层 | 拥有的职责 | 禁止的职责 |
|---|---|---|
| Public SDK | 用户创建引擎、场景、资源、提交帧和查询诊断 | 暴露 GPU 原生对象作为普通公共接口 |
| Core / Math | 生命周期辅助、类型、日志、错误、数值工具 | 出现平台窗口、GPU API 和教学代码 |
| Scene / Assets | Host 侧规范数据、资源解析、实体与相机 | 持有具体 Vulkan/WebGPU 对象 |
| Renderer | Pass 拆分、算法选择、资源与场景的映射 | 直接调用具体后端 API |
| RHI | GPU 资源/同步/命令/能力的语义契约 | 实现 3DGS 教学或场景业务 |
| Backend | 翻译 RHI 命令、原生 Shader/对象管理 | 了解上层 Demo、硬编码某一篇文章 |
| Platform | Canvas/Window/EGL/Surface 与事件、生命周期 | 含渲染算法 |
| Diagnostics | 时间、容量、错误、真实 GPU 数据采样 | 每帧强制读回或控制 UI |

## 3. 目标目录与工程模块

初期只建立已实现模块，后续目录按需求创建。下列为目标结构，非现有仓库清单。

```text
hrender/
├── include/hrender/
│   ├── Engine.hpp
│   ├── Scene.hpp
│   ├── Camera.hpp
│   ├── core/                      # Result、Handle、Descriptors
│   ├── rhi/                       # 抽象设备与能力接口
│   ├── renderer/
│   ├── assets/
│   └── diagnostics/
├── src/
│   ├── core/
│   ├── math/
│   ├── platform/
│   │   ├── browser/
│   │   ├── desktop/               # 后续
│   │   └── android/               # 后续
│   ├── rhi/
│   │   ├── common/
│   │   └── backends/
│   │       ├── webgpu/
│   │       ├── vulkan/            # 后续
│   │       └── gl/                # Desktop GL / GLES 后续
│   ├── scene/
│   ├── assets/
│   ├── renderer/
│   │   ├── graph/
│   │   ├── gaussian/
│   │   ├── mesh/                  # 后续
│   │   ├── debug/
│   │   └── postprocess/           # 后续
│   ├── compute/                   # scan / sort / reduction
│   └── diagnostics/
├── shaders/
│   ├── common/
│   ├── compute/
│   ├── gaussian/
│   ├── mesh/                      # 后续
│   └── tests/
├── bindings/
│   ├── web/
│   │   ├── src/                   # TS 公共封装与 WASM ABI
│   │   ├── package.json
│   │   └── tsconfig.json
│   └── android/                   # 后续
├── samples/
│   ├── hello-triangle/
│   ├── hello-compute/
│   └── gaussian-viewer/
├── tests/
│   ├── unit/
│   ├── integration/
│   ├── gpu/
│   └── fixtures/
├── benchmarks/
├── tools/
│   ├── shader-compiler/
│   ├── package-web-sdk/
│   └── asset-converter/
├── cmake/
├── docs/
│   ├── architecture.md
│   ├── rhi-contract.md
│   ├── shader-abi.md
│   ├── backend-capabilities.md
│   ├── build-guide.md
│   └── adr/
├── .github/workflows/
├── CMakeLists.txt
├── CMakePresets.json
├── AGENTS.md
├── ROADMAP.md
├── CHANGELOG.md
├── README.md
├── README.zh-CN.md
└── LICENSE
```

建议 CMake target：`hrender::core`、`hrender::rhi`、`hrender::renderer`、`hrender::hrender`（应用常用入口）。各 Backend 是按构建选项注册的私有实现，公共头文件不依赖后端原生 SDK。不要盲目为所有目录添加独立静态库，按真实模块边界组织 target。

## 4. 技术选型及平台策略

| 模块 | 推荐 | 理由及阶段约束 |
|---|---|---|
| 引擎语言 | C++20 | Native 与 WASM 共用核心 |
| 构建 | CMake、Ninja、CMakePresets | 可复现多平台构建 |
| Web | Emscripten、Emdawnwebgpu、`webgpu.h` | C++ 编译至 WASM，底层调用浏览器 WebGPU |
| Native WebGPU（可选） | Dawn | 与 Web 共享 C API 思路，按版本适配；首版非必需 |
| Vulkan | Vulkan 1.2 建议基线、VMA（按需） | 直接原生 RHI Backend，显式同步、显存控制 |
| OpenGL/GLES | Desktop GL 4.3+ / GLES 3.1+ 的计算路径 | 共用代码与能力分支，真实 context/loader 按平台支持 |
| 窗口/输入 | GLFW（桌面）、EGL/ANativeWindow 等（Android） | 平台模块隔离 |
| Math | GLM | 现成线性代数，避免重复实现 |
| Shader | v0.1 手写 WGSL，后续评估 Slang/目标专用变体 | 优先可验证，避免过早引入复杂转换 |
| 测试 | GoogleTest 或同等轻量 C++ test runner；Web 自动化 | CPU 与真实 GPU 测试分离 |
| Web SDK | TypeScript + WASM bindings | 教学端直接使用类型明确的 API |
| CI | GitHub Actions | CPU build/test、Web build、发布与独立实机验证 |

依赖版本应锁定到明确版本或 commit；第三方许可证必须记录。具体版本号待初始化时根据可安装工具链确定，禁止依赖漂移到 main/latest。建议 MIT 项目许可，待创建仓库时正式确定。

官方参考： [Emscripten WebGPU](https://emscripten.org/docs/porting/multimedia_and_graphics/WebGPU-support.html)、[Emdawnwebgpu](https://github.com/google/dawn/tree/main/src/emdawnwebgpu/pkg)。Web 和 Native WebGPU 的 API/扩展不能假设完全一致。

## 5. RHI 设计

### 5.1 Backend 与平台解耦

拟定 `Backend` 枚举：WebGPU、Vulkan、OpenGL、OpenGLES；未编译、未具备能力或初始化失败必须返回明确错误。首版只声称支持已通过测试的 WebGPU。可选自动选择须记录实际选用后端，不能悄悄降级为 CPU 然后仍显示 GPU。

GPU Device 与 Surface 分离：Device 负责资源/命令；Surface/Swapchain 负责呈现。Offscreen 渲染与 Compute 不必依赖窗口。平台模块负责交换链相关 native surface、Canvas 尺寸、生命周期、设备丢失事件等，避免把 GLFW、DOM、EGL 泄漏到 Renderer 代码。

### 5.2 公共对象与语义

| 对象 | 契约 |
|---|---|
| Device / Queue | 负责资源创建、提交、能力、错误/设备丢失；首版单逻辑提交队列 |
| Buffer / Texture / Sampler | 使用类型化 descriptor 与不透明 handle；Usage 明确，不能越界使用 |
| ShaderModule / Pipeline | 绑定布局与 shader ABI 显式；区分 Compute 和 Graphics |
| ResourceSet | 按布局管理资源绑定；底层映射 BindGroup/Descriptor/GL Binding |
| CommandEncoder / PassEncoder | 记录 Copy/Compute/Render 命令；不暴露原生 API |
| SubmissionToken | 跟踪已提交工作完成，管理资源回收和读回；不等同于 GPU 时间 |
| Surface | 获取当前目标、尺寸变化、呈现与错误恢复行为 |
| Capabilities | 查询 feature、limits、format 支持和 profile，供算法选择 |
| AsyncReadback | 显式请求后异步返回 buffer/image 的一致快照，带 frameId 及错误 |

```cpp
// 接口草案：省略实际类型定义，非可直接编译的实现。
namespace hrender::rhi {

enum class Backend { WebGPU, Vulkan, OpenGL, OpenGLES };
enum class Profile { Graphics, Compute, AdvancedCompute };

struct Capabilities {
    bool compute;
    bool storageBuffer;
    bool storageTexture;
    bool indirectDispatch;
    bool timestampQuery;
    bool subgroups;
    bool shaderFloat16;
    uint32_t maxWorkgroupInvocations;
    uint32_t maxStorageBuffersPerStage;
    uint64_t maxStorageBufferSize;
    uint64_t maxBufferSize;
    // 实现还需暴露 workgroup memory、dispatch/纹理尺寸、格式等限制。
};

class Device {
public:
    virtual ~Device() = default;
    virtual Result<BufferHandle> createBuffer(const BufferDesc&) = 0;
    virtual Result<TextureHandle> createTexture(const TextureDesc&) = 0;
    virtual Result<PipelineHandle> createComputePipeline(
        const ComputePipelineDesc&) = 0;
    virtual Result<PipelineHandle> createGraphicsPipeline(
        const GraphicsPipelineDesc&) = 0;
    virtual Result<ResourceSetHandle> createResourceSet(
        const ResourceSetDesc&) = 0;
    virtual Result<CommandEncoder> createCommandEncoder() = 0;
    virtual Result<SubmissionToken> submit(CommandBuffer&&) = 0;
    virtual const Capabilities& capabilities() const = 0;
};

} // namespace hrender::rhi
```

API 可在 v0.x 迭代，以上侧重语义，不要求立即完整实现所有对象。Handle 使用类型化 ID/代数等机制防止错类型或 stale handle；内部资源用 RAII 与明确 device ownership。不能在 GPU still-in-flight 时释放资源。定义异步 completion/延迟回收机制；必要时利用 WebGPU 实现的生命周期语义，但上层契约统一。引擎销毁和 resize 要释放/重建正确的依赖资源。

### 5.3 API 映射与后端差异

| 逻辑 RHI 对象 | WebGPU | Vulkan | OpenGL/GLES |
|---|---|---|---|
| Device | GPUDevice | VkDevice | GL context + backend device |
| Buffer | GPUBuffer | VkBuffer + allocation | GL buffer |
| Texture | GPUTexture | VkImage + view | GL texture |
| Pipeline | GPUCompute/RenderPipeline | VkPipeline | GL program + state |
| Binding | BindGroup | Descriptor Set | 绑定点与 GL state |
| Encoder | GPUCommandEncoder | VkCommandBuffer | 自有命令列表/执行适配 |
| Queue | GPUQueue | VkQueue | 具有 current GL Context 的执行线程 |
| Synchronization | 合法的 pass/resource usage 与提交顺序 | 显式 Barrier / Semaphore / Fence | glMemoryBarrier 等与 context 顺序 |
| Surface | GPUCanvasContext | VkSwapchainKHR / surface | Desktop / EGL surface |

OpenGL 不能原样映射 Vulkan 的所有模型。可在 RHI 记录逻辑命令，在持有相应 context 的线程回放。高级特性按 Capability 扩展，不设计被迫降级到最低共同功能的“万能 API”。Native 专用优化通过后端内部或者有明确 fallback 的能力扩展实现。

### 5.4 能力等级

| Profile | 目标要求 | v0.1 状态 |
|---|---|---|
| Graphics | Vertex/Fragment、基础纹理、RenderTarget、索引绘制 | WebGPU 最小 sample |
| Compute | Compute + 必需的 Storage Buffer/Texture、工作组内同步、布局与容量 | WebGPU 3DGS 目标；检查真实 limits |
| AdvancedCompute | Subgroup、FP16、更高上限或后端特有优化 | 不作为基础要求 |

首版 Compute 不硬性依赖 64-bit Shader 原子、Subgroup 或 FP16。算法基线使用 u32/f32 与 workgroup 共享内存。桌面 OpenGL 4.3+ 和 OpenGL ES 3.1+ 是 Compute 功能的建议条件，不代表设备必然满足所有场景的 buffer/format/limit 要求。低于要求的设备可在未来实现 CPU 排序 + Graphics 路径，未实现时明确提示不支持；不将 WebGL 误标为原生 GLES Compute 支持。

macOS 的原生 GL 版本、Vulkan 兼容层与真实 GPU 特性需要另行验证；不能仅由编译通过推断支持完整管线。

## 6. 渲染器与 GPU Pass Graph

先实现 **Pass Graph Lite**：按顺序注册 Pass，声明资源访问，验证依赖并由后端实施可见性/状态转换。首版不要求复杂的 transient aliasing、跨 queue 并行、自动任务 DAG 重排或 shader 热更新。

```mermaid
flowchart LR
    IN["Scene Snapshot + Camera"] --> PLAN["Renderer Build Passes"]
    PLAN --> CULL["Projection / Culling"]
    CULL --> COUNT["Tile Count"]
    COUNT --> SCAN["Exclusive Scan"]
    SCAN --> EMIT["Emit Tile References"]
    EMIT --> SORT["Stable Radix Sort"]
    SORT --> RANGE["Tile Ranges"]
    RANGE --> PIXEL["Tile Rasterization"]
    PIXEL --> OUT["Output Texture"]
    OUT --> SHOW["Present / Offscreen Readback"]
```

每个 Pass 声明 `BufferRead`、`BufferWrite`、`StorageReadWrite`、`TextureWrite`、`SampleRead` 或 Copy 等状态，并记录使用的资源、阶段、范围（第一版可保守到整个资源）。Graph/Backend 必须处理 RAW/WAR/WAW、storage write→shader read、compute→indirect dispatch、compute output→present texture 以及 staging upload/readback。不能用一个 GPU Shader 内的 workgroup barrier 替代跨 workgroup/global pass 的依赖。

资源提交约定：
- Frame 由一个 scene snapshot、camera、frameId、输出目标及 debug flags 构成。
- 静态资产只需上传一次，变更使用 dirty 或版本标记。相机更新仅更新必要数据。
- 一次性分配或按容量扩展中间 Buffer；不在每帧频繁创建销毁所有资源。
- 正常帧不阻塞等待 GPU，也不要求 CPU 读取每阶段 Buffer。
- 需要跨 dispatch 的全局同步时拆分 dispatch/pass；Graph 明确依赖后端正确实现。
- GPU Buffer 的不足/溢出不允许写越界、误用残留数据或生成可信但实际错误的图像。

## 7. Gaussian Renderer v0.1

### 7.1 模块与数据资源

| 阶段 | 输入 | 输出 | 验证内容 |
|---|---|---|---|
| Projection/Cull | Host 规范 Gaussian 数据、相机矩阵 | Projected Gaussians、有效标志 | 精确投影约定、covariance/conic、裁剪与边界 |
| Tile Count | 可见高斯、footprint、tile grid | 每高斯 tileCount | 边缘、零覆盖、最大覆盖 |
| Exclusive Scan | counts | offsets、totalReferences | 初值零、最后总量、分块结果 |
| Emit | offsets、Gaussian ID、tile范围与深度 | reference records | 区间不重叠、不越界、无遗漏 |
| Stable Radix Sort | references | tile-major、depth-minor 有序记录 | 稳定、重复键、极端数量 |
| Tile Range | sorted refs | 每 tile 半开区间 [begin,end) | 空 tile、末尾、连续性 |
| Raster | projected gaussians、sorted refs、ranges | 颜色纹理、可选统计 | 像素权重、前到后合成、早停阈值 |
| Present | output texture | Canvas / surface | resize、颜色空间与截图 |

CPU Reference 在 HRender 内实现同一数学规则、确定性数据和可切换早停阈值。它用于测试、教学对照和必要的明确模式，不应是 GPU 模式的隐藏预处理。第一版可用合成 Gaussian 场景和基色 RGB（不必首版支持所有 PLY/SH 特性）。

### 7.2 稳定排序与跨后端兼容

采用两个 u32 key（tileId 和可排序 depthKey）及 Gaussian ID，不依赖 Shader 64-bit 类型；统一以较小的正 viewDepth 为较近。Emit 顺序对同一 scene snapshot 保持确定；先稳定按次关键字 depth 排，再稳定按主关键字 tile 排，等 depth 时保持确定性 tie order（例如初始 Gaussian ID / emit ordinal）。也可用等价的稳定多趟排序，须以测试证明相同顺序。

禁止用未经验证的并行 atomic append 顺序充当稳定 tie-break。不同 GPU 的浮点舍入可能使极近深度顺序不一致；保留键生成约定、对照测试与边界说明，不声称完全消除相机旋转中的 sorting popping。

### 7.3 容量、Dispatch 与溢出

Tile 引用数随高斯 footprint 变化，不能只按 Gaussian 数量估算 buffer。采用有显式上限的预分配容量和安全输出标志；扫描累加需要在范围限制下防止整数溢出。需要扩容时可先由 CPU 保守估算，或异步报告并在后续安全帧扩容。正常帧不必读回 total 才决定下一步；可按明确上限进行 guarded dispatch，或在经过验证的能力上使用 GPU 生成 indirect args。溢出帧终止危险的写入并返回明确的容量状态，不把部分图像当作正确结果。

性能优先级：先保证 Scan/Sort/Raster 正确与端到端 GPU 数据流，再针对 reference amplification、memory layout、shared memory 和 subgroup 优化。GPU 路径不得把关键计算阶段隐藏转回 CPU，若后端切换或降级必须标记。

## 8. Shader ABI 与跨后端规范

- Core 数学约定（拟定）：右手世界坐标、Y up、相机看向局部 -Z；正深度为 -view.z；公共投影深度采用规范 [0,1]，图像以左上为逻辑原点。
- 后端处理 GL/GLES 与 WebGPU/Vulkan 的深度范围、原点/Y 翻转差异。通过同场景像素和投影测试证明正确；不得在不同层重复翻转。
- Shader ABI 定义字段单位、顺序、align、stride、buffer bind slots、matrix convention；GPU packed struct 与宿主数据显式转换，不直接 memcpy 任意 C++ ABI 对象。
- 固定宽度类型、显式 padding；用静态断言与 shader 布局测试校验。优先简洁的 vec4/u32 布局，避免不兼容的 bool/vec3 隐式填充和未经验证的 half 格式。
- Gaussian 参数包含位置、scale/covariance、旋转、颜色、opacity；逻辑资产值与 GPU 打包值分离。后续 SH、压缩、数据布局优化通过版本化格式引入。
- Alpha 计算、色彩空间、sigma 裁剪、早停阈值和背景色 CPU/GPU 使用同一约定并文档化；线性色彩计算和显示转换仅在定义的阶段进行。

Shader 工具链建议阶段化：
1. WebGPU 首版直接 WGSL，按通用算法与功能模块分文件；构建时嵌入/打包所需 shader 并验证。
2. Vulkan 增加 SPIR-V 生成与验证；先选能明确支持目标环境的工具链。
3. 评估 Slang 等一源多目标工具，用 projection、Scan、Sort、Raster 的代表 kernel 做编译、绑定与图像验证。WGSL/SPIR-V/GLSL 输出能力有差异，GLSL ES 单独验证，必要时维护少量后端变体。
4. 禁止在没有测试的情况下宣称所有 Shader 可无损自动转换。共享的是语义契约、算法和测试，不要求初始每行 shader 文本完全相同。

参考：[Slang target 文档](https://shader-slang.org/slang/user-guide/compiling.html)、[OpenGL Compute Shader](https://wikis.khronos.org/opengl/Compute_Shader)、[WebGPU 规范](https://www.w3.org/TR/webgpu/)。

## 9. Scene、Assets 与公共 SDK

### 9.1 Scene 与资产边界

v0.1 采用轻量 Scene/Camera/GaussianInstance，不强制 ECS。Scene 持有逻辑对象与 Transform，通过 Resource/Asset ID 引用规范 Gaussian 数据；Renderer 将其转换成 GPU Buffer。原始资产解析、磁盘/网络加载与 GPU 上传分离。先用 generated fixtures；PLY Loader 可按后续专题扩展。

未来 Mesh、材质、Gaussian 与其他表示可以共享 Scene、Camera 和 Transform。混合渲染需要定义 per-pixel 深度与透射率关系，不能直接把两个独立 Renderer 的颜色图层简单叠加后宣称遮挡准确。

### 9.2 应用 API 草案

```typescript
// v0.1 目标 Web SDK API 示例；名称暂定，不代表当前可运行。
import { Engine, Backend } from "@haimiandev/hrender";

const engine = await Engine.create({
  backend: Backend.WebGPU,
  canvas,
});
const scene = engine.createScene();
scene.addGaussians(gaussianFixture);
engine.setScene(scene);
engine.setCamera(camera);
engine.renderFrame();

// 明确可选的诊断读取（不在每帧默认调用）
const capture = await engine.requestDebugCapture({
  pass: "gaussian.sort",
  fields: ["tileId", "depthKey", "gaussianId"],
  maxRecords: 4096
});
engine.dispose();
```

限制：SDK 初始化、GPU readback、部分错误处理与资源加载是异步的。Browser 端通过 requestAnimationFrame 或调用者帧循环，不能阻塞主线程等待 GPU，也不应让每帧启动一个无界 async 请求。v0.1 可先提供单线程 host 模型；共享 worker、多线程 WASM 或异步 compute 按需另行设计。

C++ 公共接口以类型化描述、Result/错误码和生命周期为核心。Web binding 使用窄 C ABI/embind 等受控机制，将 pointer/handle、数组/TypedArray、异步结果、安全释放包装为 TypeScript API；避免长期持有 WASM memory growth 后失效的 TypedArray view；明确拷贝/借用契约，不暴露任意原生内存指针给 Lab。

## 10. Diagnostics 与性能统计

首版支持 `FrameStatistics`、`requestDebugCapture`、适配器/能力查询和错误回调。

- FrameStatistics：frameId、实际 backend/profile、输入/可见 Gaussian 数量、引用数、逻辑 Buffer 字节数与分配容量、帧分辨率、各阶段 CPU 提交耗时、可选 GPU timestamp 范围。
- DebugCapture：选择 pass、字段和最大记录数；返回 frameId、记录条数、截断与错误信息。真实 GPU 路径必须返回真实 GPU 派生数据；CPU Reference 单独标注。
- `GPU time` 仅在实际启用/支持 timestamp 并正确转换时使用，精度/分辨率受实现影响。没有 timestamp 时返回 unsupported/N/A，不能代替为 JS wall-clock。
- 区分 CPU encoding time、submit-to-completion time、frame wall time 与 GPU pass time；不能从其中一个推断另一个。
- 记录场景规模、累积 Tile reference 数、分辨率、GPU/driver/browser、commit、warmup/采样数；报告中位数/P95 等并说明统计口径。
- 诊断模式可能改变性能；默认关闭读回。读取通过 staging/mapAsync 或相应 native fence 完成，控制在途请求数量。禁止无限积压或每帧同步阻塞。

## 11. 构建、SDK 与发布

### 11.1 CMake 约定

拟定构建选项（实际实现时须保持文档同步）：
`HRENDER_ENABLE_WEBGPU`、`HRENDER_ENABLE_VULKAN`、`HRENDER_ENABLE_OPENGL`、`HRENDER_ENABLE_GLES`、`HRENDER_BUILD_SAMPLES`、`HRENDER_BUILD_TESTS`。

按后端启用对应依赖；未编译选项不能误报能力。CMakePresets 计划包含 native core/test、WebAssembly WebGPU（首版）和后续 Vulkan/GL/Android。示例命令仅在 preset 实际创建后生效：

```sh
# Native CPU reference / core tests
cmake --preset native-debug
cmake --build --preset native-debug
ctest --preset native-debug

# 启用固定 emsdk 环境后，生成 web SDK（示例）
cmake --preset web-release
cmake --build --preset web-release
# 打包工具生成 JS/WASM/类型声明与版本清单
```

Native SDK 消费方式：固定 Git commit/tag 的 FetchContent / Submodule / 预编译 SDK；提供 `hrender::hrender` CMake target。初期无需声称已提供稳定二进制 ABI。

### 11.2 Web SDK 分发物

首版使用 GitHub Release（目标 v0.1.0），拟定分发资产：

```text
hrender-web-0.1.0.tgz
hrender-web-0.1.0.manifest.json
hrender-web-0.1.0.sha256
```

包内含 JS loader、WASM、TypeScript declarations、必需 shader/资源、README 和许可证。版本清单至少有 semver、完整 Git commit、emsdk/Emdawnwebgpu 版本、build configuration、可用 backend/profile 和产物版本；独立 SHA-256 文件记录 tarball 哈希（不把自身哈希递归放进包内）。包名 `@haimiandev/hrender` 暂定，先 local tarball 后 npm 正式发布。未经验证不使用 npm latest。

严格发布顺序：源码 tag → 固定工具链构建 → CPU/GPU/SDK 验证 → 生成许可、manifest 和 hashes → Release → Lab 锁定同一资产。tag 与 release asset 禁止静默覆盖；确有修复应发布新版本。引擎不访问或部署 Lab 的仓库，消费端由 Lab 自己更新版本。

## 12. 测试与 CI 设计

| 测试 | 首版验收 |
|---|---|
| CPU Unit | 矩阵/深度/投影/tiling、scan/sort/range、alpha 合成；固定 seed |
| ABI / Binding | GPU buffer stride/alignment、descriptor 校验、resize 与释放 |
| GPU Algorithms | scan 边界长度/零元素/非整块、重复键稳定排序、容量不足、空 tile |
| GPU Rendering | 小场景逐阶段 readback 对照 CPU reference；像素结果与明确 tolerance |
| Surface | Hello Triangle/Compute 真实截图，Canvas resize，错误路径 |
| Web SDK | 打包后用独立 consumer sample 安装、加载 WASM、初始化及渲染 |
| Device Lifecycle | 非 WebGPU/设备丢失/销毁/重复初始化/超限错误，不挂死不越界 |
| Backend Conformance | Vulkan 阶段加入同场景同指标对照，GL/GLES 后续扩展 |

离散数据（整数 offsets、ID、tile range、排序契约）在相同规范输入下应精确匹配。浮点 projected conic 与最终像素需事先写明绝对/相对误差及颜色格式量化条件；应避免对深度相等浮点临界值和随机跨 GPU 位级一致性提出错误承诺。用简单 analytically checkable fixtures 以及复杂小场景做回归。不能简单把当前错误输出更新为 golden。

CI 分层：PR 自动执行 host build/unit tests、WASM build、包消费验证；具备真实 WebGPU 的环境执行 GPU integration（若无法获得，明确标注 skipped/untested）；Release 需在至少一个真实支持 Compute Profile 的环境完成端到端验证。CPU test 通过不能等同于 GPU 实测通过。后续每新增 Backend，都独立添加实际验证矩阵。

性能基准可用固定分辨率与合成场景规模扫描、不同 Tile size、不同引用密度。记录 warmup、采样次数、GPU/driver 与统计指标；不能用教学模拟曲线作为真实 benchmark。

## 13. 实施计划（v0.1 任务拆解）

| 顺序 | Task | 交付验收 |
|---|---|---|
| 1 | Repository Bootstrap | README、LICENSE、AGENTS、架构 ADR、CMake；native core test 可运行 |
| 2 | Core/RHI + WebGPU | 初始化 device/surface、资源/命令/错误；Hello Triangle |
| 3 | Compute | Storage Buffer、Compute Dispatch、Copy/readback；Hello Compute 验证真实结果 |
| 4 | Scene + Reference | 统一相机/坐标、Gaussian fixture、CPU Reference、ABI 测试 |
| 5 | GPU preprocess | Projection/Cull、Tile Count、Scan、Emit；每阶段可对照 |
| 6 | GPU sort/raster | stable u32 radix、ranges、tile raster；输出与 reference 对照 |
| 7 | Engine + Diagnostics | 资源生命周期、resize、帧统计、受控异步 capture |
| 8 | Web SDK | Web Binding、独立 package consumer sample、版本/许可/溢出等测试 |
| 9 | Real GPU Release | 实机验证、截图、debug capture、Release v0.1.0 与 hashes |

**首版完成定义：** 新的外部 Web 页面可以仅依赖 SDK，利用 fixture 和 camera 在真实 WebGPU 上运行完整 GPU Gaussian Pipeline；同一套 HRender 提供 CPU Reference 用于验证；正常帧不需要 CPU 进行投影、分桶、排序或同步读回；可用设备能力、错误、实际时间与 SDK 版本可追踪。不能只交付一个目录骨架、CPU mock 或展示 PNG。

不必在首版实现所有 GPU 算法优化。稳定并行正确性优先，以教学规模真实跑通后，再推进更大的场景与性能优化。

## 14. 后续独立路线

- v0.2：实现 Vulkan backend 与 Native Viewer，用同一 Renderer、fixture、ABI 和对照测试验证 RHI 抽象；改善资源管理。
- v0.3：传统 Mesh、PBR/IBL、真实 PLY/SH 与 GPU memory/scan/sort 性能专项按需推进。
- v0.4：Desktop GL/GLES Compute Profile、Android NDK 环境，实际设备 limits 与电源/内存管理。
- v0.5：Hybrid Mesh/Gaussian 深度合成、动态高斯、神经渲染实验。
- v0.6+：OpenXR、双目、AI-friendly 场景与可观测接口、工具集成。

所有阶段以真实成果为准，不以目录存在、接口声明或版本标签替代功能。Native 的未来需求不应影响 v0.1 的最小 Web 闭环。

## 15. 建议写入 AGENTS.md 的规则

1. 阅读总体纲领和本仓库技术设计；禁止引用任何 Lab 仓库运行时源码。
2. 新渲染算法、通用 Asset、GPU 计算与诊断放 HRender；教学 UI 留给消费者。
3. Renderer 不直接包含 Vulkan/WebGPU/GL 头；后端相关代码隔离在 backend/platform。
4. 任何跨后端接口修改附真实实现、测试与能力判断；不得伪造未支持后端。
5. 跨 CPU/GPU 数据布局、坐标规范、资源生命周期、Shader binding 变更必须同步契约与测试。
6. GPU 模式严禁隐藏 CPU 投影/排序；诊断 readback 只能显式请求且可区分采集开销。
7. 所有示例保持最小、可运行；性能数字与图像必须有真实来源/明确测试条件。
8. 更新 SDK API / Release 前执行包消费验证、更新 CHANGELOG；历史 Release 不覆盖。
9. 先实现具体需求再抽象，避免首版引入不用的 ECS、Editor、全面 Render Graph 或训练系统。
10. 文档、README、测试、样例与实际实现保持一致，未完成部分标注 Planned/Unsupported。

## 16. 设计决策与现状

HRender 名称已确认；仓库拟独立创建；建议 C++20、CMake、Emscripten/Emdawnwebgpu、轻量自研 RHI；WebGPU 是优先后端，Vulkan 是第二验证后端。OpenGL/GLES 是长期目标而非 v0.1 功能。版本、包名、许可证、工具链版本与本文件的 API 草案在初始化及真实测试阶段最终确认。

**本文件为实施设计，没有创建仓库、安装依赖、编译代码或声称完成任何 GPU 测试。**
