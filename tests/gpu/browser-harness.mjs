import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { createServer } from 'node:http';
import { access, mkdir, mkdtemp, readFile, writeFile } from 'node:fs/promises';
import { resolve, join } from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';

export async function until(action, description, timeout = 45_000) {
  const deadline = Date.now() + timeout;
  while (Date.now() < deadline) {
    const value = await action();
    if (value) return value;
    await delay(150);
  }
  throw new Error(`Timed out waiting for ${description}`);
}

class Cdp {
  constructor(url) {
    this.socket = new WebSocket(url);
    this.nextId = 0;
    this.pending = new Map();
    this.events = [];
    this.socket.addEventListener('message', event => {
      const message = JSON.parse(event.data);
      if ('id' in message) {
        const request = this.pending.get(message.id);
        if (!request) return;
        this.pending.delete(message.id);
        clearTimeout(request.timer);
        if (message.error) request.reject(new Error(JSON.stringify(message.error)));
        else request.resolve(message.result);
      } else {
        this.events.push(message);
      }
    });
  }

  async open() {
    await until(() => this.socket.readyState === WebSocket.OPEN, 'CDP socket', 10_000);
  }

  async send(method, params = {}) {
    const id = ++this.nextId;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error(`CDP request timed out: ${method}`));
      }, 30_000);
      this.pending.set(id, { resolve, reject, timer });
      this.socket.send(JSON.stringify({ id, method, params }));
    });
  }

  close() { this.socket.close(); }
}

export async function runGpuSample(sampleName, test, options = {}) {
  const [browser, buildRoot = 'build/web-release', outputRoot = 'build/verification'] = process.argv.slice(2);
  if (!browser) throw new Error(`Usage: node tests/gpu/${sampleName}.mjs <Chrome or Edge executable> [build-dir] [output-dir]`);
  await access(resolve(browser));

  const sampleDirectory = options.consumer ? resolve(buildRoot) : resolve(buildRoot, 'samples', sampleName);
  const outputDirectory = resolve(outputRoot);
  const files = new Map(options.files ?? [
    [`${sampleName}.html`, 'text/html; charset=utf-8'],
    [`${sampleName}.js`, 'text/javascript; charset=utf-8'],
    [`${sampleName}.wasm`, 'application/wasm'],
  ]);
  await mkdir(outputDirectory, { recursive: true });
  const profile = await mkdtemp(join(outputDirectory, `${sampleName}-profile-`));
  const server = createServer(async (request, response) => {
    const name = new URL(request.url, 'http://localhost').pathname.slice(1);
    if (name === 'favicon.ico') { response.writeHead(204).end(); return; }
    if (!files.has(name)) { response.writeHead(404).end(); return; }
    try {
      const bytes = await readFile(join(sampleDirectory, name));
      response.writeHead(200, { 'Content-Type': files.get(name) }).end(bytes);
    } catch (error) {
      response.writeHead(500).end(String(error));
    }
  });
  await new Promise((done, fail) => { server.on('error', fail); server.listen(0, '127.0.0.1', done); });
  const pageUrl = `http://127.0.0.1:${server.address().port}/${options.pageFile ?? `${sampleName}.html`}`;

  const child = spawn(resolve(browser), [
    '--headless=new', '--enable-gpu', '--disable-software-rasterizer', '--no-first-run',
    '--no-default-browser-check', '--disable-extensions', '--remote-debugging-port=0',
    `--user-data-dir=${profile}`, '--window-size=1000,768', 'about:blank',
  ], { windowsHide: true, stdio: ['ignore', 'ignore', 'pipe'] });
  let browserLog = '';
  child.stderr.on('data', chunk => { browserLog += String(chunk); });

  let browserCdp, page;
  const evaluate = async expression => {
    const result = await page.send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true });
    if (result.exceptionDetails) throw new Error(JSON.stringify(result.exceptionDetails));
    return result.result.value;
  };
  const navigate = async (method, params = {}) => {
    const start = page.events.length;
    await page.send(method, params);
    await until(() => page.events.slice(start).some(event => event.method === 'Page.loadEventFired'), 'page load');
  };
  const screenshot = async (name, fullPage = false) => {
    await evaluate('new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)))');
    const options = {format: 'png'};
    if (fullPage) {
      const {cssContentSize} = await page.send('Page.getLayoutMetrics');
      options.captureBeyondViewport = true;
      options.clip = {x: 0, y: 0, width: Math.ceil(cssContentSize.width), height: Math.ceil(cssContentSize.height), scale: 1};
    }
    const capture = await page.send('Page.captureScreenshot', options);
    await writeFile(join(outputDirectory, name), Buffer.from(capture.data, 'base64'));
  };
  const hardwareAdapter = async sampleAdapter => {
    const adapter = await evaluate(`(async () => {
      const adapter = await navigator.gpu.requestAdapter({powerPreference: 'high-performance'});
      if (!adapter) return null;
      const info = adapter.info;
      return { vendor: info.vendor, architecture: info.architecture, device: info.device,
        description: info.description, isFallbackAdapter: info.isFallbackAdapter };
    })()`);
    assert.ok(adapter && adapter.isFallbackAdapter === false, `Hardware WebGPU adapter required: ${JSON.stringify(adapter)}`);
    assert.ok(adapter.vendor && sampleAdapter.toLowerCase().includes(adapter.vendor.toLowerCase()), 'HRender and browser adapter must agree');
    assert.doesNotMatch(JSON.stringify(adapter), /swiftshader|llvmpipe|software/i);
    return adapter;
  };
  const assertNoUnexpectedErrors = () => {
    const unexpected = page.events.filter(event => event.method === 'Runtime.exceptionThrown' ||
      (event.method === 'Runtime.consoleAPICalled' && event.params.type === 'error') ||
      (event.method === 'Log.entryAdded' && event.params.entry.level === 'error'));
    assert.deepEqual(unexpected, [], 'Unexpected JavaScript or WebGPU errors');
  };

  try {
    const endpoint = await until(async () => {
      try { return (await readFile(join(profile, 'DevToolsActivePort'), 'utf8')).trim().split(/\r?\n/); }
      catch { return null; }
    }, 'Chrome remote debugging');
    const [port, browserPath] = endpoint;
    browserCdp = new Cdp(`ws://127.0.0.1:${port}${browserPath}`);
    await browserCdp.open();
    const system = await browserCdp.send('SystemInfo.getInfo');
    const version = await browserCdp.send('Browser.getVersion');
    const targets = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
    page = new Cdp(targets.find(target => target.type === 'page').webSocketDebuggerUrl);
    await page.open();
    await page.send('Runtime.enable');
    await page.send('Log.enable');
    await page.send('Page.enable');
    const result = await test({ page, pageUrl, evaluate, navigate, screenshot, hardwareAdapter, assertNoUnexpectedErrors });
    const report = { status: 'pass', browser: version.product, gpu: system.gpu, ...result };
    await writeFile(join(outputDirectory, `${sampleName}-report.json`), JSON.stringify(report, null, 2));
    console.log(JSON.stringify({ status: report.status, browser: report.browser, ...result }, null, 2));
  } catch (error) {
    console.error(browserLog);
    if (page) console.error(JSON.stringify(page.events.slice(-20), null, 2));
    throw error;
  } finally {
    page?.close();
    browserCdp?.close();
    child.kill();
    server.close();
  }
}
