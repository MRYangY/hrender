# Changelog

## Unreleased

- Add Windows batch entry points for the Vulkan Viewer, individual test builds, and the native and Web SDKs.

- Add the Vulkan 1.2 RHI backend, offscreen rendering, and a Windows swapchain surface.
- Add a native Vulkan Viewer for local PLY files with orbit, pan, and zoom controls.
- Reuse GPU samples for Vulkan and verify Gaussian stages, Engine diagnostics, SH0–SH3, and window presentation on hardware.

## v0.2.0

- Add Graphdeco and Scaniverse PLY loading through the C++ asset layer and the Web SDK's `Engine.loadGaussianPly` URL and file API.
- Evaluate degree 0–3 spherical harmonics per view with WebGPU. Extend Shader ABI v2 with a separate spherical harmonics binding.
- Reduce stable radix ranking work and reuse projected Gaussian data across lanes during PLY rasterization.
- Add a hardware browser integration test for PLY import, analytic GPU color checks and full-resolution `kouen2` rendering.

## v0.1.0

- Added the WebGPU WASM and TypeScript SDK, independent consumer test, deterministic package metadata and SHA-256 verification.

- Added the project charter, engine architecture baseline, roadmap and initial architecture decision.
- Established a C++20 Core library with linked version information and native CMake presets.
- Added CTest unit tests and GitHub Actions native Debug and Release build configuration.
- Implemented Core `Result` errors, an initial graphics RHI, and the browser WebGPU backend using Emscripten 4.0.20 and Emdawnwebgpu.
- Added Hello Triangle with a real vertex buffer, WGSL pipeline, surface resize, GPU submission and explicitly mapped pixel readback.
- Added native RHI contract tests, WASM build CI and an automated hardware-browser integration test.
- Added storage buffer usage, explicit read-only/read-write compute resource layouts, compute passes, three-dimensional dispatch, buffer-to-buffer copies and ranged asynchronous readback.
- Added Hello Compute with two dependent GPU passes, exact CPU comparison, guarded storage ranges, zero-length and workgroup-boundary cases, and a repeatable hardware WebGPU test. The browser harness is shared with Hello Triangle.
- Added GLM-backed right-handed camera math, validated Gaussian assets and instances, deterministic Scene snapshots and a generated Gaussian fixture.
- Implemented the CPU Gaussian reference pipeline from projection/culling through tile count, checked scan, emit, stable depth/tile sort, tile ranges and Gaussian compositing.
- Defined Gaussian Shader ABI v1 with explicit packing and static layout checks, plus a real WebGPU bitwise ABI probe, analytical CPU tests, a brute-force raster comparison and a native CPU image sample.
- Added reusable GPU exclusive scan using 128-lane Blelloch blocks, hierarchical block sums and downward carry passes, N+1 offsets, and saturated capacity reporting without u32 overflow.
- Implemented Gaussian GPU projection/culling, tile count, scan and deterministic emit through the existing RHI. Prepared GPU buffers and pipelines are reusable; the output remains resident for subsequent GPU stages.
- Added hardware GPU stage-by-stage CPU comparison, overflow/numeric-error checks, repeatability and native WebGPU command-order validation for Gaussian preprocess.
- Added a reusable stable 4-bit LSD radix sort across two full-width u32 keys, with per-block histograms, hierarchical GPU scans, deterministic local rank and guarded ping-pong scatter.
- Added GPU tile range generation, tile-workgroup front-to-back Gaussian rasterization to RGBA32Float, GPU sRGB conversion and direct Canvas texture copy, plus the RHI storage/sampled texture and buffer-to-texture support required for that path.
- Added a complete hardware GPU rendering sample with bitwise stable-order checks, exact tile ranges, all-pixel CPU reference comparisons, invalid-frame protection and byte-identical repeated rendering.
- Added the public C++ Engine with bounded in-flight submissions, shared immutable scene buffers across resource generations, camera-only ordered GPU uploads, resize/suspend/resume, deferred resource retention, device-loss handling and idempotent disposal.
- Added frame statistics, per-stage CPU encoding timings, real GPU-visible/ref counters on demand, and FIFO bounded asynchronous Debug Capture with selected fields, explicit record/byte budgets, frame IDs, truncation and cancellation.
- Added RHI nonblocking submission polling and readback tickets, GPU resource retention, ordered queue writes, plus real-device Engine/Diagnostics lifecycle and capture verification.
