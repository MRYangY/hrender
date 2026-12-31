# HRender

A cross-platform, extensible rendering engine for real-time graphics research and experimentation.

[简体中文](README.zh-CN.md)

## Project status

The C++20 Core library, RHI and browser WebGPU backend support the full GPU Gaussian rendering pipeline: Projection/Cull, Tile Count, hierarchical Exclusive Scan, Emit, stable two-key Radix Sort, Tile Range, tile rasterization and GPU Canvas presentation. The public C++ Engine manages resource generations, resize, frame statistics and bounded asynchronous GPU capture. The [Web SDK](bindings/web/README.md) loads uncompressed Graphdeco and Scaniverse 3DGS PLY files through WASM and evaluates degree 0–3 spherical harmonics on WebGPU. See the [standalone consumer](samples/web-sdk-consumer) and [build guide](docs/build-guide.md).

## Build and test

Vulkan 1.2 supports native offscreen rendering and Windows swapchain presentation. The Windows Viewer opens local Gaussian PLY files and provides mouse orbit, pan, and zoom. [Vulkan build and validation](docs/build-guide.md#native-vulkan)

Requirements: CMake 3.21+, Ninja, and a C++20 compiler.

```sh
cmake --preset native-debug
cmake --build --preset native-debug
ctest --preset native-debug
```

See the [build guide](docs/build-guide.md) for Release builds and CMake integration.

The Native `gaussian-reference` sample produces a CPU-rendered PPM image and stage statistics. The [Gaussian reference contract](docs/gaussian-reference.md) describes the coordinate conventions and correctness tests.

## Browser samples

Activate Emscripten 4.0.20, then build the sample and serve it from localhost.

```sh
cmake --preset web-release
cmake --build --preset web-release
python -m http.server 8000 --directory build/web-release/samples
```

- `http://localhost:8000/hello-triangle/hello-triangle.html` — render, resize and verify GPU pixels.
- `http://localhost:8000/hello-compute/hello-compute.html` — two dependent compute passes with exact CPU reference comparison for seven input lengths.
- `http://localhost:8000/gaussian-abi/gaussian-abi.html` — named WGSL field reads and bitwise checks of Gaussian ABI structures on hardware WebGPU.
- `http://localhost:8000/gaussian-preprocess/gaussian-preprocess.html` — real GPU preprocessing and scan, with independent CPU stage-by-stage comparisons and capacity/error tests.
- `http://localhost:8000/gaussian-renderer/gaussian-renderer.html` — the complete hardware GPU Gaussian renderer with stable sorting, tile ranges, pixel comparison and actual Canvas output.
- `http://localhost:8000/engine-diagnostics/engine-diagnostics.html` — resource reuse, resize, bounded frame execution, asynchronous GPU capture and frame statistics.

All six browser samples passed hardware validation on NVIDIA GeForce RTX 3060 with Chrome. See the [Engine and Diagnostics validation](docs/validation/engine-diagnostics.md), [complete GPU renderer](docs/validation/gaussian-renderer.md), [GPU preprocess](docs/validation/gaussian-preprocess.md), [Gaussian reference and ABI](docs/validation/gaussian-reference.md), [Hello Triangle](docs/validation/hello-triangle.md), [Hello Compute](docs/validation/hello-compute.md) and [hardware test commands](docs/build-guide.md).

## Architecture and roadmap

- [Project charter](docs/00-HRender-Project-Charter.md)
- [Engine architecture](docs/01-HRender-Engine-Architecture.md)
- [RHI contract](docs/rhi-contract.md)
- [GPU preprocess contract](docs/gpu-preprocess.md)
- [GPU Gaussian renderer contract](docs/gpu-gaussian-renderer.md)
- [Engine and Diagnostics contract](docs/engine-diagnostics.md)
- [Backend capabilities](docs/backend-capabilities.md)
- [Roadmap](ROADMAP.md)
- [Architecture decisions](docs/adr/)
- [Changelog](CHANGELOG.md)

The first planned consumer is [3DGS Rendering Lab](https://github.com/MRYangY/3dgs-rendering-lab). HRender is independently buildable and shares one C++ core across its planned Native and Web SDKs.

## License

[MIT](LICENSE).
