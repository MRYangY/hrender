# HRender Web SDK 0.1.0

Install the fixed release tarball using `npm install ./hrender-web-0.1.0.tgz`. The package contains the C++ engine compiled to WASM, ES module loader, TypeScript declarations, shader ABI/build manifest and licenses. The browser must support WebGPU and use HTTPS or localhost.

```ts
import { Engine, Backend } from '@haimiandev/hrender';

const engine = await Engine.create({ backend: Backend.WebGPU, canvas });
engine.loadFixture();
await engine.prepare();
const frameId = await engine.renderFrame();
await engine.waitFrame(frameId);
const capture = await engine.requestDebugCapture({
  pass: 'gaussian.sort', fields: ['tileId', 'depthKey', 'gaussianId'], maxRecords: 16
});
console.log(capture.frameId, capture.fields, capture.truncated);
await engine.dispose();
```

For custom inputs use `engine.createScene()`, `scene.addGaussians(records)` and `engine.setScene(scene)`. Gaussian scale is standard deviation in world units, rotation is quaternion w,x,y,z, color is linear RGB, opacity is [0,1]. Packed Float32Array inputs use 14 floats per record: xyz, scale xyz, rotation wxyz, RGB, opacity. `setCamera` uses right-handed coordinates with local -Z forward. `resize(0,0)` suspends rendering. `cpuReference()` is an explicit CPU calculation with owned linear RGB/T pixels; normal GPU frames do not compute it or perform diagnostic readback.

`renderFrame` completes after submission, not GPU execution. Use `poll` from the application's animation loop or `waitFrame` when completion is explicitly required. `requestDebugCapture` and `requestFrameStatistics` explicitly submit a capture frame and await its bounded readback. Concurrent suspended mutations and full queues report `HRenderError` code `Busy`; device loss, invalid arguments, capacity limits and cancellation have explicit codes. Capture results include target frame IDs, record counts, truncation, optional errors, and owned typed arrays. The Engine must be disposed when no longer needed. No WASM pointer or borrowed memory view is part of the public API. GPU timestamp remains unavailable (`gpuTimeMs: null`).

The WASM loader resolves `hrender-wasm.wasm` next to the SDK module by default. Bundlers or custom asset deployments may provide `wasmUrl` to `Engine.create`. This release targets browser WebGPU; Vulkan, GL and GLES return Unsupported. See `manifest.json`, `LICENSE`, and `licenses/` for build provenance and third-party notices.
