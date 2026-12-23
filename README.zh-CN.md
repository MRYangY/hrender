# HRender

面向实时图形研究与实验的跨平台、可扩展渲染引擎。

[English](README.md)

## 项目状态

目前处于仓库初始化阶段，已提供 C++20 Core 库、原生构建预设与单元测试。RHI、WebGPU、场景渲染与 Web SDK 是 v0.1.0 的规划目标。

## 构建与测试

需要 CMake 3.21 或更高版本、Ninja 和支持 C++20 的编译器。

```sh
cmake --preset native-debug
cmake --build --preset native-debug
ctest --preset native-debug
```

Release 构建及 CMake 集成方式见[构建指南](docs/build-guide.md)。

## 架构与路线图

- [项目总体纲领](docs/00-HRender-Project-Charter.md)
- [引擎技术架构](docs/01-HRender-Engine-Architecture.md)
- [开发路线图](ROADMAP.md)
- [架构决策记录](docs/adr/)
- [变更记录](CHANGELOG.md)

[3DGS Rendering Lab](https://github.com/MRYangY/3dgs-rendering-lab) 是首个计划接入的应用。HRender 独立构建，规划中的 Native 与 Web SDK 共享 C++ 核心。

## 许可证

[MIT](LICENSE)。
