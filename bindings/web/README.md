# HRender Web SDK 0.2.0

Install the fixed release tarball using `npm install ./hrender-web-0.2.0.tgz`. The package contains the C++ engine compiled to WASM, ES module loader, TypeScript declarations, shader ABI/build manifest and licenses. The browser must support WebGPU and use HTTPS or localhost.

## Load a trained Gaussian scene

```ts
import { Engine } from '@haimiandev/hrender';

const engine = await Engine.create({ canvas, maxReferences: 1_500_000 });
const scene = await engine.loadGaussianPly('./20240324_kouen2.ply');
engine.setCamera({
  position: [0, 1, 2], orientation: [1, 0, 0, 0],
  verticalFovRadians: Math.PI / 3, nearPlane: 0.05, farPlane: 250,
});
await engine.prepare();
const firstFrame = await engine.renderFrame();
await engine.waitFrame(firstFrame);
console.log(scene.gaussianCount, scene.shDegree, scene.minimum, scene.maximum);
```

`loadGaussianPly` also accepts a browser `File` or `Blob` and an optional `{ signal }`.
It replaces the active scene after successful validation. The reader supports uncompressed
little-endian PLY 1.0 with float32 Gaussian fields from Graphdeco and Scaniverse
and spherical harmonics of degree 0–3. It preserves the file's coordinates and
returns bounds on Gaussian centers. Set the camera using a scene-specific pose.
The WebGPU path evaluates PLY colors per view. The existing `cpuReference()` is
available for linear RGB fixture or custom Gaussian scenes.

Input is limited to 256 MiB and up to 1,000,000 records, subject to the device's
storage binding and buffer limits. The per-frame Tile reference limit is configurable
with `maxReferences`. For `kouen2`, start with the camera and capacity above.
See the [original CC0 scene](https://www.wakufactory.jp/wxr/splats/sample.html)
and [unmodified PLY download](https://wakufactory.sakura.ne.jp/assets/ply/20240324_kouen2.ply).

## Generated and custom scenes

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
