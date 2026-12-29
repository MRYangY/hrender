import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { resolve } from 'node:path';
import { runGpuSample, until } from './browser-harness.mjs';

await runGpuSample('gaussian-abi', async ({ pageUrl, evaluate, navigate, screenshot, hardwareAdapter, assertNoUnexpectedErrors }) => {
  await navigate('Page.navigate', { url: pageUrl });
  const result = await until(async () => {
    const report = await evaluate('window.hrenderResult');
    if (report?.status === 'error') throw new Error(report.message);
    assertNoUnexpectedErrors();
    return report?.status === 'pass' ? report : null;
  }, 'Gaussian Shader ABI bitwise readback');
  assert.equal(result.backend, 'WebGPU');
  assert.equal(result.abiVersion, 2);
  assert.equal(result.records, 12);
  assert.equal(result.words, 204);
  assert.equal(result.cpuReference.gaussians, 18);
  assert.equal(result.cpuReference.visible, 13);
  assert.equal(result.cpuReference.tiles, 300);
  assert.equal(result.cpuReference.references, 497);
  assert.ok(Number.isInteger(result.cpuReference.imageChecksum));
  let nativeComparison = 'notRun';
  try {
    const native = JSON.parse(await readFile(resolve(process.argv[4] ?? 'build/verification', 'gaussian-reference.json'), 'utf8'));
    const {gaussians, visible, references, tiles, imageChecksum} = native;
    assert.deepEqual(result.cpuReference, {gaussians, visible, references, tiles, imageChecksum});
    nativeComparison = 'pass';
  } catch (error) {
    if (error.code !== 'ENOENT') throw error;
  }
  const adapter = await hardwareAdapter(result.adapter);
  await screenshot('gaussian-abi.png');
  return { adapter, probe: result, nativeComparison };
});
