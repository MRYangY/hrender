# HRender 开发规范

工作前阅读 [项目总体纲领](docs/00-HRender-Project-Charter.md)、[引擎技术架构](docs/01-HRender-Engine-Architecture.md) 和 [ROADMAP.md](ROADMAP.md)，以当前阶段的真实实现为准。

## 架构边界

- HRender 是独立的 C++20 渲染引擎。禁止依赖 3DGS Rendering Lab 的源码、教学 UI 或私有资源。
- Native 与 Web 共享核心、场景、渲染器及 GPU 算法。平台适配与具体图形 API 位于对应 Platform、Backend 模块。
- Renderer 通过 RHI 访问具体 GPU 后端，公共头文件不依赖原生图形 API。
- 浏览器 WebGPU 是当前第一后端，Vulkan 随后验证 RHI。未实现或不满足能力要求的功能应返回明确错误。
- 根据实际功能增加目录、target 和抽象。保持 Core、Math 对平台和后端的独立性。

## 正确性与验证

- 修改资源生命周期、坐标约定、Shader ABI 或绑定布局时同步更新契约及测试。
- GPU 算法使用 CPU Reference 和阶段级正确性测试。在 GPU 模式下，各核心阶段应实际由 GPU 执行，调试读回应显式、有界、异步。
- 未经过实际 GPU 验证的后端和功能标记为 Planned 或 Unsupported；单元测试结果与 GPU 实机结果分别记录。
- 示例应最小、可复现，并使用真实公开 API。
- 依赖固定具体版本或 commit，记录许可证。保持 README、文档、测试与实现一致，重要架构决策记录在 `docs/adr/`。

## 构建

使用 [构建指南](docs/build-guide.md) 中的 CMake Presets。提交前运行适用的构建和测试，更新 ROADMAP 与 CHANGELOG 中受影响的内容。

新增独立测试项目或 GPU 验收示例时，在项目旁提供 Windows `.bat` 编译入口。CMake 项目复用 `tools/windows/build-target.bat` 和对应的 preset。SDK 保有独立编译入口，并在构建指南中记录产物位置。

如果仓库根目录存在 `.codegraph/`，优先使用 `codegraph_explore` 或 `codegraph explore` 理解现有代码；没有索引时直接使用常规工具。
