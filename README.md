# HRender

A cross-platform, extensible rendering engine for real-time graphics research and experimentation.

[简体中文](README.zh-CN.md)

## Project status

HRender is in the repository bootstrap stage. The C++20 Core library, native build presets and unit tests are available. WebGPU, the RHI, scene rendering and the Web SDK are planned for the v0.1.0 milestone.

## Build and test

Requirements: CMake 3.21+, Ninja, and a C++20 compiler.

```sh
cmake --preset native-debug
cmake --build --preset native-debug
ctest --preset native-debug
```

See the [build guide](docs/build-guide.md) for Release builds and CMake integration.

## Architecture and roadmap

- [Project charter](docs/00-HRender-Project-Charter.md)
- [Engine architecture](docs/01-HRender-Engine-Architecture.md)
- [Roadmap](ROADMAP.md)
- [Architecture decisions](docs/adr/)
- [Changelog](CHANGELOG.md)

The first planned consumer is [3DGS Rendering Lab](https://github.com/MRYangY/3dgs-rendering-lab). HRender is independently buildable and shares one C++ core across its planned Native and Web SDKs.

## License

[MIT](LICENSE).
