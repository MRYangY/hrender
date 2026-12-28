import assert from 'node:assert/strict';
import { runGpuSample, until } from './browser-harness.mjs';

await runGpuSample('hello-triangle', async ({ page, pageUrl, evaluate, navigate, screenshot, hardwareAdapter, assertNoUnexpectedErrors }) => {
  async function report(width, height) {
    const value = await until(async () => {
      const current = await evaluate('window.hrenderResult');
      if (current?.status === 'error') throw new Error(current.message);
      return current?.status === 'pass' && current.width === width && current.height === height ? current : null;
    }, `WebGPU frame ${width}x${height}`);
    assert.equal(value.backend, 'WebGPU');
    assert.ok(value.trianglePixels / (width * height) > 0.19 && value.trianglePixels / (width * height) < 0.23);
    for (const [pixel, expected] of [[value.center, [242, 64, 26]], [value.corner, [13, 23, 36]]]) {
      assert.ok(pixel.every((channel, index) => Math.abs(channel - expected[index]) <= 2));
    }
    assert.deepEqual(await evaluate('[document.querySelector("canvas").width, document.querySelector("canvas").height]'), [width, height]);
    return value;
  }

  const deviceHook = await page.send('Page.addScriptToEvaluateOnNewDocument', {
    source: `if (typeof GPUAdapter !== 'undefined') {
      const original = GPUAdapter.prototype.requestDevice;
      GPUAdapter.prototype.requestDevice = async function (...args) {
        const device = await original.apply(this, args);
        window.hrenderTestDevice = device;
        return device;
      };
    }`,
  });
  await navigate('Page.navigate', { url: pageUrl });
  const initial = await report(640, 360);
  const adapter = await hardwareAdapter(initial.adapter);
  await screenshot('hello-triangle.png');

  await until(() => evaluate('!document.getElementById("resize").disabled'), 'resize control');
  await evaluate('document.getElementById("resize").click()');
  const resized = await report(384, 256);
  await screenshot('hello-triangle-resized.png');
  await evaluate('Module.ccall("hrender_dispose", null, [], [])');
  await navigate('Page.reload');
  const repeated = await report(640, 360);

  assertNoUnexpectedErrors();

  // Explicit GPUDevice.destroy() exercises the real WebGPU device-lost callback.
  const lossReason = await evaluate(`(async () => {
    const device = window.hrenderTestDevice;
    device.destroy();
    const info = await device.lost;
    await new Promise(resolve => requestAnimationFrame(resolve));
    return info.reason;
  })()`);
  assert.equal(lossReason, 'destroyed');
  const lostResult = await evaluate(`(async () => {
    await Module.ccall('hrender_resize', 'number', ['number', 'number'], [384, 256], {async: true});
    return window.hrenderResult;
  })()`);
  assert.equal(lostResult.status, 'error');
  assert.match(lostResult.message, /WebGPU device lost/);
  await page.send('Page.removeScriptToEvaluateOnNewDocument', { identifier: deviceHook.identifier });

  const unavailableScript = await page.send('Page.addScriptToEvaluateOnNewDocument', {
    source: 'Object.defineProperty(navigator, "gpu", {value: undefined, configurable: true});',
  });
  await navigate('Page.reload');
  const unavailable = await until(async () => {
    const value = await evaluate('window.hrenderResult');
    return value?.status === 'error' ? value : null;
  }, 'explicit unavailable-backend error');
  assert.match(unavailable.message, /WebGPU requires a supported browser/);
  await page.send('Page.removeScriptToEvaluateOnNewDocument', { identifier: unavailableScript.identifier });
  return { adapter, frames: [initial, resized, repeated], deviceLost: { reason: lossReason, ...lostResult }, unavailable };
});
