import assert from 'node:assert/strict';
import { runGpuSample, until } from './browser-harness.mjs';

const workgroupSize = 64;
const guard = 0xDEADBEEF;
const cases = [
  [0, [0, 1, 1]], [1, [1, 1, 1]], [63, [1, 1, 1]], [64, [1, 1, 1]],
  [65, [2, 1, 1]], [257, [5, 1, 1]], [1025, [3, 3, 2]],
];

function inputValue(index) {
  if (index === 0) return 0;
  if (index === 1) return 0xFFFFFFFF;
  if (index === 2) return 0x80000000;
  return (Math.imul(index, 0x9E3779B9) ^ 0x13579BDF) >>> 0;
}

const reference = value => (Math.imul(value, 3) + 7) >>> 0;

function validateReport(report) {
  assert.equal(report.backend, 'WebGPU');
  assert.equal(report.cases.length, cases.length);
  assert.ok(report.limits.maxInvocations >= workgroupSize && report.limits.maxStorageBuffers >= 2);
  assert.ok(report.limits.maxDispatch >= 5 && report.limits.maxStorageBufferSize >= 1025 * 4);
  for (let i = 0; i < cases.length; ++i) {
    const [count, groups] = cases[i];
    const expected = Array.from({ length: count }, (_, index) => reference(reference(inputValue(index))));
    const checksum = expected.reduce((sum, value) => (sum + value) >>> 0, 0);
    assert.deepEqual(report.cases[i], {
      count, groups, compared: count * 2,
      guardWords: 2 * (report.limits.alignment / 4 + 2 + (count === 0 ? 1 : 0)),
      checksum, first: expected[0] ?? guard, last: expected.at(-1) ?? guard,
    });
  }
}

function validateCalls(calls, report) {
  const kinds = ['copy', 'dispatch', 'dispatch', 'copy', 'copy', 'submit', 'map', 'map'];
  assert.equal(calls.length, cases.length * kinds.length);
  for (let i = 0; i < cases.length; ++i) {
    const actual = calls.slice(i * kinds.length, (i + 1) * kinds.length);
    const [count, groups] = cases[i];
    const alignment = report.limits.alignment;
    const payloadSize = Math.max(count, 1) * 4;
    const storageSize = alignment + payloadSize + 8;
    const firstOffset = 8;
    const secondOffset = Math.ceil((firstOffset + storageSize) / 8) * 8;
    assert.deepEqual(actual.map(call => call.kind), kinds, 'Two GPU passes must execute before readback');
    assert.deepEqual(actual[0].range, [4, alignment, payloadSize]);
    assert.deepEqual(actual[1].groups, groups);
    assert.deepEqual(actual[2].groups, groups);
    assert.deepEqual(actual[3].range, [0, firstOffset, storageSize]);
    assert.deepEqual(actual[4].range, [0, secondOffset, storageSize]);
    assert.deepEqual(actual[6].range, [firstOffset, storageSize]);
    assert.deepEqual(actual[7].range, [secondOffset, storageSize]);
  }
}

await runGpuSample('hello-compute', async ({ page, pageUrl, evaluate, navigate, screenshot, hardwareAdapter, assertNoUnexpectedErrors }) => {
  // Observe calls to the browser's native WebGPU API without replacing their behavior.
  await page.send('Page.addScriptToEvaluateOnNewDocument', { source: `if (typeof GPUComputePassEncoder !== 'undefined') {
    window.hrenderGpuCalls = [];
    const observe = (prototype, name, summarize) => {
      const original = prototype[name];
      prototype[name] = function (...args) {
        const result = original.apply(this, args);
        window.hrenderGpuCalls.push(summarize(args));
        return result;
      };
    };
    observe(GPUComputePassEncoder.prototype, 'dispatchWorkgroups', args => ({kind: 'dispatch', groups: [args[0], args[1] ?? 1, args[2] ?? 1]}));
    observe(GPUCommandEncoder.prototype, 'copyBufferToBuffer', args => ({kind: 'copy', range: [args[1], args[3], args[4]]}));
    observe(GPUQueue.prototype, 'submit', () => ({kind: 'submit'}));
    observe(GPUBuffer.prototype, 'mapAsync', args => ({kind: 'map', range: [args[1], args[2]]}));
  }` });

  const waitForReport = () => until(async () => {
    const result = await evaluate('window.hrenderResult');
    if (result?.status === 'error') throw new Error(result.message);
    assertNoUnexpectedErrors();
    return result?.status === 'pass' ? result : null;
  }, 'GPU compute and readback');
  await navigate('Page.navigate', { url: pageUrl });
  const initial = await waitForReport();
  validateReport(initial);
  const adapter = await hardwareAdapter(initial.adapter);
  const firstCalls = await evaluate('window.hrenderGpuCalls');
  validateCalls(firstCalls, initial);
  await screenshot('hello-compute.png');

  await until(() => evaluate('!document.getElementById("run").disabled'), 'compute run control');
  await evaluate('window.previousResult = window.hrenderResult; window.hrenderGpuCalls = []; document.getElementById("run").click();');
  await until(() => evaluate('window.hrenderResult !== window.previousResult'), 'new compute run');
  const repeated = await waitForReport();
  validateReport(repeated);
  assert.deepEqual(repeated, initial, 'Repeated computation must be deterministic');
  const repeatedCalls = await evaluate('window.hrenderGpuCalls');
  validateCalls(repeatedCalls, repeated);
  assertNoUnexpectedErrors();

  return {adapter, runs: [initial, repeated], nativeCalls: {initial: firstCalls, repeated: repeatedCalls}};
});
