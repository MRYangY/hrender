import assert from 'node:assert/strict';
import { runGpuSample, until } from './browser-harness.mjs';

const workgroupSize = 128;
const maxU32 = 0xFFFFFFFF;

function scanDispatches(count) {
  const levels = [];
  while (count) {
    const blocks = Math.ceil(count / workgroupSize);
    levels.push(blocks);
    if (blocks === 1) break;
    count = blocks;
  }
  const groups = [...levels, ...levels.slice(0, -1).reverse(), 1];
  return groups.map(count => ({kind: 'dispatch', groups: [count, 1, 1]}));
}

function expectedCommands(item) {
  const scan = scanDispatches(item.count);
  let dispatches = scan;
  let sizes;
  if (item.kind === 'preprocess') {
    if (item.count) {
      const stage = {kind: 'dispatch', groups: [Math.ceil(item.count / workgroupSize), 1, 1]};
      dispatches = [stage, stage, ...scan, stage];
    }
    sizes = [Math.max(1, item.count) * 80, Math.max(1, item.count) * 4,
      (item.count + 1) * 4, Math.max(1, item.capacity) * 16, 16];
  } else {
    sizes = [(item.count + 1) * 4, 16];
  }
  const expected = item.kind === 'preprocess' ? [{kind: 'copy', range: [0, 0, 16]}] : [];
  expected.push(...dispatches);
  let offset = 0;
  for (const size of sizes) {
    expected.push({kind: 'copy', range: [0, offset, size]});
    offset += size;
  }
  expected.push({kind: 'submit'}, {kind: 'map', range: [0, offset]});
  return expected;
}

function validateCases(cases) {
  assert.equal(cases.length, 18);
  const byName = new Map(cases.map(item => [item.name, item]));
  for (const item of cases) {
    assert.equal(item.status, 'pass');
    assert.ok(item.depthUlps <= 8);
    assert.ok(Number.isFinite(item.centerError) && Number.isFinite(item.conicError) && Number.isFinite(item.covarianceError));
    assert.ok(item.total <= item.capacity);
  }
  const fixture = byName.get('fixture-repeat');
  assert.deepEqual([fixture.count, fixture.visible, fixture.total, fixture.flags, fixture.runs], [18, 13, 497, 0, 2]);
  assert.equal(fixture.recordsChecked, 497);
  assert.equal(byName.get('rotated-irregular').flags, 0);
  assert.equal(byName.get('analytic-culling').visible, 4);
  assert.deepEqual([byName.get('empty').total, byName.get('empty').levels, byName.get('empty').flags], [0, 0, 0]);
  assert.deepEqual([byName.get('all-culled').count, byName.get('all-culled').total, byName.get('all-culled').levels], [129, 0, 2]);
  assert.equal(byName.get('multilevel-16385').levels, 3);
  assert.ok(byName.get('multilevel-16385').total > 16385);
  assert.deepEqual([byName.get('capacity-10').flags, byName.get('capacity-10').total], [1, 10]);
  assert.deepEqual([byName.get('capacity-zero').flags, byName.get('capacity-zero').total], [1, 0]);
  assert.deepEqual([byName.get('numeric-error').flags, byName.get('numeric-error').total], [2, 0]);
  for (const n of [0, 1, 127, 128, 129, 16385]) {
    const item = byName.get(`scan-${n}`);
    const total = Array.from({length: n}, (_, i) => (i * 13 + 5) % 17).reduce((a, b) => a + b, 0);
    assert.deepEqual([item.total, item.flags, item.recordsChecked], [total, 0, n + 1]);
    assert.equal(item.levels, scanDispatches(n).length === 1 ? 0 : scanDispatches(n).length / 2);
  }
  assert.deepEqual([byName.get('scan-u32-exact').total, byName.get('scan-u32-exact').flags], [maxU32, 0]);
  assert.deepEqual([byName.get('scan-u32-overflow').total, byName.get('scan-u32-overflow').flags], [maxU32, 1]);
  assert.deepEqual([byName.get('scan-budget-overflow').total, byName.get('scan-budget-overflow').flags], [6, 1]);
}

await runGpuSample('gaussian-preprocess', async ({page, pageUrl, evaluate, navigate, screenshot, hardwareAdapter, assertNoUnexpectedErrors}) => {
  // Record the actual browser WebGPU calls; execute their original methods unchanged.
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
    observe(GPUComputePassEncoder.prototype, 'dispatchWorkgroups', args => ({kind:'dispatch', groups:[args[0],args[1]??1,args[2]??1]}));
    observe(GPUCommandEncoder.prototype, 'copyBufferToBuffer', args => ({kind:'copy',range:[args[1],args[3],args[4]]}));
    observe(GPUQueue.prototype, 'submit', () => ({kind:'submit'}));
    observe(GPUBuffer.prototype, 'mapAsync', args => ({kind:'map',range:[args[1],args[2]]}));
  }`});
  await navigate('Page.navigate', {url: pageUrl});
  const result = await until(async () => {
    const report = await evaluate('window.hrenderResult');
    if (report?.status === 'error') throw new Error(report.message);
    assertNoUnexpectedErrors();
    return report?.status === 'pass' ? report : null;
  }, 'Gaussian preprocess and CPU stage validation', 90_000);
  const adapter = await hardwareAdapter(result.adapter);
  validateCases(result.cases);
  const actual = await evaluate('window.hrenderGpuCalls');
  const expected = result.cases.flatMap(item => Array.from({length: item.runs}, () => expectedCommands(item)).flat());
  assert.deepEqual(actual, expected, 'All GPU preprocess/scan passes must execute in order before one submission and diagnostic map per run');
  const commandCounts = Object.fromEntries(['dispatch', 'copy', 'submit', 'map'].map(kind => [kind, actual.filter(call => call.kind === kind).length]));
  assertNoUnexpectedErrors();
  await screenshot('gaussian-preprocess.png', true);
  return {adapter, cases: result.cases, commandCounts, commandOrderVerified: true, nativeCalls: actual};
});
