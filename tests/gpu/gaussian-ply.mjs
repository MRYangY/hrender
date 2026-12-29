import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { createReadStream } from 'node:fs';
import { copyFile, writeFile } from 'node:fs/promises';
import { resolve } from 'node:path';
import { runGpuSample } from './browser-harness.mjs';

const sdk = 'node_modules/@haimiandev/hrender/';
const consumer = resolve(process.argv[3] ?? 'build/sdk-consumer');
const assetPath = process.env.HRENDER_KOUEN2_PLY;
await writeFile(resolve(consumer, 'ply.html'), '<!doctype html><title>HRender PLY verification</title><style>body{margin:0}</style><canvas></canvas>');
if (assetPath) {
  const hash = createHash('sha256');
  for await (const chunk of createReadStream(assetPath)) hash.update(chunk);
  assert.equal(hash.digest('hex'), '0a56aad617f2542428fb7e5c99d104627ba8b7de06d623e92e719956ffce253f');
  await copyFile(assetPath, resolve(consumer, 'kouen2.ply'));
}

await runGpuSample('gaussian-ply', async ({ page, pageUrl, evaluate, navigate, hardwareAdapter, screenshot, assertNoUnexpectedErrors }) => {
  await page.send('Page.addScriptToEvaluateOnNewDocument',{source:`
    window.hrenderWasmPeak=0;
    const originalGrow=WebAssembly.Memory.prototype.grow;
    WebAssembly.Memory.prototype.grow=function(pages){
      const previous=originalGrow.call(this,pages);
      window.hrenderWasmPeak=Math.max(window.hrenderWasmPeak,this.buffer.byteLength);
      return previous;
    };
  `});
  await navigate('Page.navigate', { url: pageUrl });
  const result = await evaluate(`(async () => {
    const { Engine } = await import('/${sdk}index.js');
    const canvas = document.querySelector('canvas');
    canvas.width = canvas.height = 64;
    const engine = await Engine.create({canvas, maxReferences:${assetPath ? 1500000 : 256}});
    const position = x => ({position:[x,0,0], orientation:[1,0,0,0], verticalFovRadians:1, nearPlane:0.1, farPlane:100});
    function makePly(degree, graphdeco) {
      const fields = new Map(Object.entries({x:0,y:0,z:-3,scale_0:-2,scale_1:-2,scale_2:-2,
        rot_0:1,rot_1:0,rot_2:0,rot_3:0,opacity:Infinity,f_dc_0:0,f_dc_1:0,f_dc_2:0}));
      const higherCount=3*((degree+1)**2-1);
      for(let i=0;i<higherCount;i++)fields.set('f_rest_'+i,i===2?1:0);
      const names=[...fields.keys()];
      if(graphdeco)names.splice(3,0,'nx','ny','nz');
      if(graphdeco)names.push(...names.splice(6,8));
      const header='ply\\nformat binary_little_endian 1.0\\nelement vertex 1\\n'+names.map(n=>'property float '+n+'\\n').join('')+'end_header\\n';
      return new Blob([header,new Float32Array(names.map(n=>fields.get(n)??0))]);
    }
    for(const degree of [0,2,3,1]){
      const scene=await engine.loadGaussianPly(makePly(degree,degree!==1));
      if(scene.gaussianCount!==1||scene.shDegree!==degree||scene.minimum[2]!==-3)throw Error('Incorrect PLY scene metadata');
    }
    const file=makePly(1,false);
    let truncatedError;
    try { await engine.loadGaussianPly(file.slice(0,file.size-1)); } catch (error) { truncatedError=error.code; }
    const reds=[];
    for (const x of [-0.5,0.5]) {
      engine.setCamera(position(x));
      const result = await engine.requestDebugCapture({pass:'gaussian.projection',fields:['red','visible','depth'],maxRecords:1});
      if(result.error)throw Error(result.error.message);
      const fields=Object.fromEntries(result.fields.map(field=>[field.field,field.values[0]]));
      if(fields.visible!==1 || Math.abs(fields.depth-3)>0.0001)throw Error('Unexpected PLY projection');
      reds.push(fields.red);
    }
    engine.setCamera(position(0));
    const composite=await engine.requestDebugCapture({pass:'gaussian.raster',fields:['red','transmittance'],maxRecords:4096});
    if(composite.error)throw Error(composite.error.message);
    const center=31*64+31;
    const centerPixel=Object.fromEntries(composite.fields.map(field=>[field.field,field.values[center]]));
    const info={adapter:engine.capabilities().adapterDescription,reds,truncatedError,centerPixel};
    if (${Boolean(assetPath)}) {
      await engine.resize(1920,1080);
      const start=performance.now();
      const real=await engine.loadGaussianPly('/kouen2.ply');
      info.loadMs=performance.now()-start;
      info.wasmPeakBytes=window.hrenderWasmPeak;
      if(real.gaussianCount!==687800||real.shDegree!==3)throw Error('Incomplete kouen2 import');
      info.asset=real;
      const camera={position:[0,1,2],orientation:[1,0,0,0],verticalFovRadians:Math.PI/3,nearPlane:0.05,farPlane:250};
      engine.setCamera(camera);
      await engine.prepare();
      const capture=await engine.requestFrameStatistics();
      if(capture.error)throw Error(capture.error.message+' '+JSON.stringify(capture.statistics));
      info.frameStats=capture.statistics;
      window.hrenderDrawAt=async function(progress){
        const angle=0.12*Math.sin(progress*Math.PI);
        const distance=0.3*Math.sin(progress*Math.PI);
        engine.setCamera({...camera,position:[distance*0.35,1,2-distance*0.5],orientation:[Math.cos(angle),0,Math.sin(angle),0]});
        const frameId=await engine.renderFrame();
        await engine.waitFrame(frameId);
      };
      const times=[];
      const warmup=8;
      let previous=performance.now();
      const pending=[];
      async function finished({frameId,index}) {
        const frame=await engine.waitFrame(frameId);
        if(frame.error)throw Error(frame.error.message);
        const now=performance.now();
        if(index>=warmup)times.push(now-previous);
        previous=now;
      }
      for(let i=0;i<warmup+36;i++){
        const progress=Math.max(0,i-warmup)/35;
        const angle=0.12*Math.sin(progress*Math.PI);
        const distance=0.3*Math.sin(progress*Math.PI);
        engine.setCamera({...camera,position:[distance*0.35,1,2-distance*0.5],orientation:[Math.cos(angle),0,Math.sin(angle),0]});
        pending.push({frameId:await engine.renderFrame(),index:i});
        if(pending.length===2)await finished(pending.shift());
      }
      await finished(pending.shift());
      info.frameTimesMs=times;
      info.averageFps=1000*times.length/times.reduce((a,b)=>a+b,0);
    const ordered=[...times].sort((a,b)=>a-b);
    info.frameP50Ms=ordered[Math.ceil(ordered.length*0.50)-1];
    info.frameP95Ms=ordered[Math.ceil(ordered.length*0.95)-1];
      window.hrenderPlyTest=engine;
    }else await engine.dispose();
    return info;
  })()`);
  assert.equal(result.truncatedError, 'InvalidArgument');
  const expectedReds = [0.5 - 0.4886025119 * 0.5 / Math.hypot(0.5, 3), 0.5 + 0.4886025119 * 0.5 / Math.hypot(0.5, 3)]
    .map(value => ((value + 0.055) / 1.055) ** 2.4);
  for (const [index, red] of result.reds.entries()) assert.ok(Math.abs(red - expectedReds[index]) < 0.0001);
  const focal=32/Math.tan(0.5);
  const projectedVariance=focal*focal*Math.exp(-4)/9+0.3;
  const alpha=Math.min(0.99,Math.exp(-0.25/projectedVariance));
  const linearMidgray=((0.5+0.055)/1.055)**2.4;
  assert.ok(Math.abs(result.centerPixel.transmittance-(1-alpha))<0.0001);
  assert.ok(Math.abs(result.centerPixel.red-(alpha*linearMidgray+(1-alpha)*0.015))<0.0001);
  const adapter = await hardwareAdapter(result.adapter);
  assertNoUnexpectedErrors();
  if (assetPath) {
    await screenshot('gaussian-ply-kouen2.png', true);
    await evaluate('window.hrenderDrawAt(0.5)');
    await screenshot('gaussian-ply-kouen2-midpoint.png', true);
    assert.equal(result.frameStats.gpuStatusFlags, 0);
    assert.ok(result.frameStats.visibleGaussians > 0);
    assert.ok(result.averageFps >= 30, `kouen2 averaged ${result.averageFps.toFixed(2)} FPS; ${JSON.stringify(result.frameStats)}`);
    await evaluate('window.hrenderPlyTest.dispose()');
  }
  return { ...result, adapter };
}, { consumer: true, pageFile: 'ply.html', files: [
  ['ply.html', 'text/html'], [sdk+'index.js', 'text/javascript'], [sdk+'hrender-wasm.mjs', 'text/javascript'],
  [sdk+'hrender-wasm.wasm', 'application/wasm'], ...(assetPath ? [['kouen2.ply', 'application/octet-stream']] : []),
] });
