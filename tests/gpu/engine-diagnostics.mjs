import assert from 'node:assert/strict';
import { runGpuSample, until } from './browser-harness.mjs';

await runGpuSample('engine-diagnostics', async ({page, pageUrl, evaluate, navigate, screenshot, hardwareAdapter, assertNoUnexpectedErrors}) => {
  await page.send('Page.addScriptToEvaluateOnNewDocument', {source: `if (typeof GPUDevice !== 'undefined') {
    window.hrenderGpuCalls = [];
    const observe = (prototype, name, summarize) => {
      const original = prototype[name];
      prototype[name] = function (...args) {
        const result = original.apply(this, args);
        window.hrenderGpuCalls.push(summarize.call(this, args));
        return result;
      };
    };
    const requestDevice = GPUAdapter.prototype.requestDevice;
    GPUAdapter.prototype.requestDevice = async function (...args) {
      const device = await requestDevice.apply(this, args);
      window.hrenderTestDevice = device;
      window.hrenderGpuCalls.push({kind:'device'});
      return device;
    };
    observe(GPUDevice.prototype, 'createBuffer', args => ({kind:'buffer', size:args[0].size, usage:args[0].usage, mapped:!!args[0].mappedAtCreation}));
    observe(GPUDevice.prototype, 'createTexture', args => ({kind:'texture',format:args[0].format}));
    observe(GPUQueue.prototype, 'writeBuffer', args => ({kind:'write',offset:args[1],size:args[4]??args[2].byteLength}));
    observe(GPUQueue.prototype, 'submit', () => ({kind:'submit'}));
    observe(GPUBuffer.prototype, 'mapAsync', args => ({kind:'map',offset:args[1],size:args[2]}));
    observe(GPUBuffer.prototype, 'unmap', () => ({kind:'unmap'}));
    observe(GPUCanvasContext.prototype, 'configure', function () { return {kind:'configure',width:this.canvas.width,height:this.canvas.height}; });
    observe(GPUCanvasContext.prototype, 'unconfigure', () => ({kind:'unconfigure'}));
  }`});

  await navigate('Page.navigate', {url: pageUrl});
  const result = await until(async () => {
    const report = await evaluate('window.hrenderResult');
    if (report?.status === 'error') throw new Error(report.message);
    assertNoUnexpectedErrors();
    return report?.status === 'pass' ? report : null;
  }, 'Engine lifecycle and asynchronous capture validation', 180_000);
  const adapter = await hardwareAdapter(result.adapter);
  const expected = ['normal-frame-1','normal-frame-2','frame-backpressure','capture-validation','capture-backpressure',
    'sort-old-frame','camera-projection','capture-before-resize','resize-statistics','gaussian.count','gaussian.scan','gaussian.emit',
    'gaussian.range','gaussian.raster','queued-cancellation','old-scene-capture','new-empty-scene','raster-nonbackground','resume','history-capacity',
    'dispose-active-capture','gpu-capacity-error','reinitialize'];
  assert.deepEqual(result.cases.map(item => item.name), expected);
  const cases = new Map(result.cases.map(item => [item.name, item]));
  for (const item of result.cases) {
    assert.equal(item.status, 'pass');
    assert.equal(item.gpuTimeMs, null);
    if (item.frame) {
      assert.ok(item.encodingMs >= 0 && item.submitMs >= 0 && item.completionMs >= 0);
      assert.ok(item.bufferBytes > 0 && item.textureBytes === item.width * item.height * 16);
    }
  }
  const normal1 = cases.get('normal-frame-1'), normal2 = cases.get('normal-frame-2');
  assert.equal(normal1.generation, normal2.generation);
  assert.equal(normal1.visible, null);
  assert.equal(normal2.references, null);
  assert.equal(normal2.gpuStatusFlags, null);
  assert.equal(normal2.diagnosticMs, 0);
  assert.deepEqual([cases.get('sort-old-frame').visible, cases.get('sort-old-frame').references, cases.get('sort-old-frame').records], [13,497,8]);
  assert.equal(cases.get('sort-old-frame').truncated, true);
  assert.equal(cases.get('camera-projection').generation, cases.get('sort-old-frame').generation);
  assert.equal(cases.get('camera-projection').cameraRev, cases.get('sort-old-frame').cameraRev + 1);
  assert.deepEqual([cases.get('capture-before-resize').width,cases.get('capture-before-resize').height], [320,240]);
  assert.deepEqual([cases.get('resize-statistics').width,cases.get('resize-statistics').height], [101,73]);
  assert.equal(cases.get('resize-statistics').generation, cases.get('capture-before-resize').generation + 1);
  assert.equal(cases.get('new-empty-scene').input, 0);
  assert.equal(cases.get('new-empty-scene').references, 0);
  assert.equal(cases.get('new-empty-scene').truncated, false);
  assert.deepEqual([cases.get('raster-nonbackground').width,cases.get('raster-nonbackground').height,cases.get('raster-nonbackground').records],[1,1,1]);
  assert.deepEqual([cases.get('gpu-capacity-error').visible,cases.get('gpu-capacity-error').references,cases.get('gpu-capacity-error').gpuStatusFlags], [13,10,1]);
  assert.equal(cases.get('gpu-capacity-error').records, 0);
  assert.equal(cases.get('gpu-capacity-error').truncated, true);
  assert.deepEqual(await evaluate('[Module.canvas.width, Module.canvas.height]'), [320,240]);

  const calls = await evaluate('window.hrenderGpuCalls');
  const markers = new Map(result.markers.map(marker => [marker.name,marker.callIndex]));
  const segment = (start, end) => calls.slice(markers.get(start), markers.get(end));
  const normal = segment('normal-begin','normal-end');
  assert.equal(normal.filter(call => call.kind === 'submit').length, 2);
  assert.equal(normal.filter(call => ['map','buffer','texture','write','configure'].includes(call.kind)).length, 0,
    'Normal rendering must not recreate buffers, upload or map data');
  const camera = segment('camera-update-begin','camera-update-end');
  const writes = camera.filter(call => call.kind === 'write');
  assert.deepEqual(writes, [{kind:'write',offset:0,size:176}]);
  const storageUsage = await evaluate('GPUBufferUsage.STORAGE');
  const sceneUpload = call => call.kind === 'buffer' && call.size === 18 * 64 && call.usage === storageUsage && call.mapped;
  assert.equal(camera.filter(sceneUpload).length, 0, 'Camera changes reuse immutable Gaussian input');
  const resize = segment('resize-begin','resize-end');
  assert.deepEqual(resize.filter(call => call.kind === 'configure'), [{kind:'configure',width:101,height:73}]);
  assert.equal(resize.filter(sceneUpload).length, 0, 'Resize reuses the static scene allocation');
  const suspended = segment('suspend-begin','suspend-end');
  assert.equal(suspended.filter(call => call.kind === 'submit' || call.kind === 'configure').length, 0);
  const dispose = segment('dispose-begin','dispose-end');
  assert.ok(dispose.some(call => call.kind === 'unconfigure'));
  const maps = calls.filter(call => call.kind === 'map');
  assert.ok(maps.length >= 12 && maps.every(call => call.size <= 4096));
  assert.equal(calls.slice(0,markers.get('normal-end')).filter(call => call.kind === 'map').length,0);
  // Each explicit capture maps after a GPU submission, and no per-frame readback is implicit.
  for (let i = 0; i < calls.length; ++i) if (calls[i].kind === 'map') assert.ok(calls.slice(0, i).some(call => call.kind === 'submit'));
  await screenshot('engine-diagnostics.png', true);

  // Destroy the actual browser GPUDevice, then check Engine error propagation, queue cancellation and idempotent disposal.
  assert.equal(await evaluate('Module.ccall("hrender_queue_loss_capture", "number", [], [])'), 0);
  const reason = await evaluate(`(async () => {
    const device = window.hrenderTestDevice;
    device.destroy();
    const info = await device.lost;
    await new Promise(resolve => requestAnimationFrame(resolve));
    return info.reason;
  })()`);
  assert.equal(reason, 'destroyed');
  assert.equal(await evaluate('Module.ccall("hrender_verify_device_loss", "number", [], [], {async:true})'),0);
  const loss = await evaluate('window.hrenderDeviceLoss');
  assert.deepEqual(loss, {status:'pass',callbacks:1,cancelledCapture:true,rejectedRender:true,disposed:true});
  assertNoUnexpectedErrors();
  const commandCounts = Object.fromEntries(['submit','map','write','configure','unconfigure','buffer','texture','device']
    .map(kind => [kind, calls.filter(call => call.kind === kind).length]));
  return {adapter, cases: result.cases, markers: result.markers, commandCounts, normalFramesReadbackFree:true,
    cameraBufferOnlyUpdate:true, resizeSceneReuse:true, maxObservedMapBytes:Math.max(...maps.map(call => call.size)), deviceLoss:{reason,...loss}, nativeCalls:calls};
});
