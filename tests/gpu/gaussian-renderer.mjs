import assert from 'node:assert/strict';
import { runGpuSample, until } from './browser-harness.mjs';

const groups = count => [count, 1, 1];
const dispatch = count => ({kind: 'dispatch', groups: groups(count)});
const copy = {kind: 'copy'};

function scanCommands(count) {
  const levels = [];
  while (count) {
    const blocks = Math.ceil(count / 128);
    levels.push(blocks);
    if (blocks === 1) break;
    count = blocks;
  }
  return [...levels, ...levels.slice(0, -1).reverse(), 1].map(dispatch);
}

function sortCommands(capacity, digitPasses) {
  const commands = [copy]; // Copy producer status into the sort result status.
  if (!digitPasses) return [...commands, dispatch(1)];
  const blocks = Math.ceil(capacity / 128);
  const digit = [dispatch(blocks), ...scanCommands(blocks * 16), dispatch(blocks)];
  commands.push(copy); // Reset histogram scan status once per frame.
  for (let i = 0; i < digitPasses; ++i) commands.push(...digit);
  return commands;
}

const extents = new Map([
  ['fixture-first', [320, 240]], ['fixture-repeat', [320, 240]], ['rotated-irregular', [101, 73]],
  ['equal-depth-early-stop', [1, 1]], ['alpha-cap-no-cutoff', [1, 1]], ['empty', [17, 15]],
  ['all-culled', [17, 15]], ['multilevel-16385', [17, 15]], ['capacity-overflow', [320, 240]],
]);

function expectedCommands(item) {
  const sorted = sortCommands(item.capacity, item.radixPasses);
  if (item.kind === 'radix') return [...sorted, copy, copy, {kind: 'submit'}, {kind: 'map'}];
  const scan = scanCommands(item.count);
  const stage = dispatch(Math.ceil(item.count / 128));
  const preprocess = item.count ? [copy, stage, stage, ...scan, stage] : [copy, ...scan];
  const [width, height] = extents.get(item.name);
  const displayRow = Math.ceil(width * 4 / 256) * 256;
  const linearRow = Math.ceil(width * 16 / 256) * 256;
  return [...preprocess, ...sorted, dispatch(Math.ceil(item.tiles / 128)), dispatch(item.tiles), dispatch(Math.ceil(item.pixels / 128)),
    {kind: 'bufferToTexture', extent: [width, height], rowBytes: displayRow},
    ...Array(5).fill(copy),
    {kind: 'textureToBuffer', extent: [width, height], rowBytes: linearRow},
    {kind: 'textureToBuffer', extent: [width, height], rowBytes: displayRow},
    {kind: 'submit'}, {kind: 'map'}, {kind: 'map'}, {kind: 'map'}];
}

function validateCases(cases) {
  const expected = [
    ['radix-mixed-u32', 1025, 0], ['radix-equal-keys', 257, 0], ['radix-empty-prefix', 0, 0], ['radix-invalid-total', 0, 16],
    ['radix-invalid-zero-capacity', 0, 16],
    ['fixture-first', 497, 0], ['rotated-irregular', 335, 0], ['equal-depth-early-stop', 3, 0], ['alpha-cap-no-cutoff', 3, 0],
    ['empty', 0, 0], ['all-culled', 0, 0], ['multilevel-16385', 51068, 0], ['capacity-overflow', 0, 1], ['fixture-repeat', 497, 0],
  ];
  assert.deepEqual(cases.map(item => [item.name, item.refs, item.flags]), expected);
  for (const item of cases) {
    assert.equal(item.status, 'pass');
    assert.equal(item.radixPasses, item.capacity ? 16 : 0);
    assert.ok(Number.isFinite(item.rgbError) && item.rgbError <= 8e-4);
    assert.ok(Number.isFinite(item.transmittanceError) && item.transmittanceError <= 8e-4);
    assert.ok(item.displayError <= 2);
    if (item.kind === 'render') {
      const [width, height] = extents.get(item.name);
      assert.equal(item.pixels, width * height);
    }
  }
  const first = cases.find(item => item.name === 'fixture-first');
  const repeated = cases.find(item => item.name === 'fixture-repeat');
  assert.deepEqual({...first, name: 'fixture-repeat'}, repeated);
}

await runGpuSample('gaussian-renderer', async ({page, pageUrl, evaluate, navigate, screenshot, hardwareAdapter, assertNoUnexpectedErrors}) => {
  await page.send('Page.addScriptToEvaluateOnNewDocument', {source: `if (typeof GPUComputePassEncoder !== 'undefined') {
    window.hrenderGpuCalls = [];
    const observe = (prototype, name, summarize) => {
      const original = prototype[name];
      prototype[name] = function (...args) {
        const result = original.apply(this, args);
        window.hrenderGpuCalls.push(summarize(args));
        return result;
      };
    };
    const extent = size => Array.isArray(size) ? [size[0],size[1]] : [size.width,size.height];
    observe(GPUComputePassEncoder.prototype, 'dispatchWorkgroups', args => ({kind:'dispatch',groups:[args[0],args[1]??1,args[2]??1]}));
    observe(GPUCommandEncoder.prototype, 'copyBufferToBuffer', () => ({kind:'copy'}));
    observe(GPUCommandEncoder.prototype, 'copyBufferToTexture', args => ({kind:'bufferToTexture',extent:extent(args[2]),rowBytes:args[0].bytesPerRow}));
    observe(GPUCommandEncoder.prototype, 'copyTextureToBuffer', args => ({kind:'textureToBuffer',extent:extent(args[2]),rowBytes:args[1].bytesPerRow}));
    observe(GPUQueue.prototype, 'submit', () => ({kind:'submit'}));
    observe(GPUBuffer.prototype, 'mapAsync', () => ({kind:'map'}));
  }`});
  await navigate('Page.navigate', {url: pageUrl});
  const result = await until(async () => {
    const report = await evaluate('window.hrenderResult');
    if (report?.status === 'error') throw new Error(report.message);
    assertNoUnexpectedErrors();
    return report?.status === 'pass' ? report : null;
  }, 'complete GPU Gaussian render and CPU comparison', 180_000);
  const adapter = await hardwareAdapter(result.adapter);
  validateCases(result.cases);
  assert.equal(result.fixtureRepeatIdentical, true);
  assert.deepEqual(await evaluate('[Module.canvas.width, Module.canvas.height]'), [320, 240]);
  const actual = await evaluate('window.hrenderGpuCalls');
  assert.deepEqual(actual, result.cases.flatMap(expectedCommands), 'All sorting, raster and presentation work must precede diagnostic maps in each submission');
  const commandCounts = Object.fromEntries(['dispatch', 'copy', 'bufferToTexture', 'textureToBuffer', 'submit', 'map']
    .map(kind => [kind, actual.filter(call => call.kind === kind).length]));
  assertNoUnexpectedErrors();
  await screenshot('gaussian-renderer.png', true);
  return {adapter, cases: result.cases, fixtureRepeatIdentical: true, commandCounts, commandOrderVerified: true, nativeCalls: actual};
});
