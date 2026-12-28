import {Engine, Backend, HRenderError, VERSION, type DebugCapture} from '@haimiandev/hrender';

const canvas = document.querySelector<HTMLCanvasElement>('#canvas')!;
const status = document.querySelector<HTMLElement>('#status')!;
const output = document.querySelector<HTMLElement>('#results')!;
const host = window as unknown as {hrenderResult:unknown; hrenderEngine?:Engine; hrenderDeviceLoss?:unknown};
const cases: string[] = [];
function check(value:unknown, message:string): asserts value { if(!value) throw new Error(message); }
function pass(name:string){cases.push(name);output.textContent=cases.map(value=>`PASS  ${value}`).join('\n');}
async function rejected(work:()=>unknown|Promise<unknown>,code:string){try{await work();throw new Error(`Expected ${code}`);}catch(error){check(error instanceof HRenderError&&error.code===code,`Expected ${code}: ${error}`);}}
function field(capture:DebugCapture,name:string){const value=capture.fields.find(item=>item.field===name);check(value,`Missing capture field ${name}`);return value.values;}

async function run(){
  check(VERSION==='0.1.0','package version');
  await rejected(()=>Engine.create({backend:Backend.Vulkan,canvas}),'Unsupported');pass('Unsupported backend returns typed error');
  const engine=await Engine.create({canvas,backend:Backend.WebGPU});
  const version=engine.version();check(version.version===VERSION&&version.shaderAbi===1,'WASM version/ABI');
  const caps=engine.capabilities();check(caps.backend==='WebGPU'&&caps.maxStorageBuffersPerShaderStage>=7,'actual capabilities');pass('WASM version and hardware capabilities');
  const fixture=engine.loadFixture();check(fixture.gaussianCount===18,'fixture count');
  await engine.prepare();const frame=await engine.renderFrame();const stats=await engine.waitFrame(frame);
  check(stats.complete&&stats.visibleGaussians===null&&stats.gpuTimeMs===null&&stats.submitToCompletionMs!==null,'normal frame statistics');pass('Real GPU frame, no implicit readback');
  const sort=await engine.requestDebugCapture({pass:'gaussian.sort',fields:['tileId','depthKey','gaussianId'],maxRecords:8});
  check(!sort.error&&sort.recordCount===8&&sort.totalRecords===497&&sort.truncated&&sort.frameId>frame&&sort.statistics?.visibleGaussians===13,'sort capture');
  check(field(sort,'tileId') instanceof Uint32Array&&field(sort,'gaussianId').length===8,'owned typed capture');const saved=Array.from(field(sort,'tileId'));pass('Bounded asynchronous sort capture');
  await engine.resize(64,48);const reference=engine.cpuReference();check(reference.pixels.length===64*48*4,'CPU image');
  const raster=await engine.requestDebugCapture({pass:'gaussian.raster',fields:['red','green','blue','transmittance'],maxRecords:3072});
  check(!raster.error&&raster.recordCount===3072&&!raster.truncated&&raster.statistics?.referenceCount===reference.referenceCount,'raster metadata');
  let maxError=0;const channelNames=['red','green','blue','transmittance'];
  for(let c=0;c<4;c++){const values=field(raster,channelNames[c]);check(values instanceof Float32Array,'raster typed field');for(let i=0;i<values.length;i++){const d=Math.abs(values[i]-reference.pixels[i*4+c]);check(Number.isFinite(d)&&d<=0.0008,`GPU pixel mismatch ${i}/${c}`);maxError=Math.max(maxError,d);}}
  check(saved.every((v,i)=>v===field(sort,'tileId')[i]),'capture remains owned across WASM calls');pass('Resize + 3,072 GPU pixels vs CPU reference');
  await rejected(()=>engine.requestDebugCapture({pass:'gaussian.sort',fields:['red'],maxRecords:8}),'InvalidArgument');
  await rejected(()=>engine.requestDebugCapture({pass:'gaussian.sort',maxRecords:4097}),'CapacityExceeded');pass('Invalid field and capture budget errors');
  const scene=engine.createScene();scene.addGaussians([{position:[0,0,-2],scale:[0.2,0.2,0.2],rotation:[1,0,0,0],color:[1,0,0],opacity:0.5}]);
  check(scene.gaussianCount===1,'custom scene');engine.setScene(scene);engine.setCamera(fixture.camera);await engine.resize(1,1);
  const custom=await engine.requestDebugCapture({pass:'gaussian.raster',maxRecords:1});check(custom.recordCount===1&&Math.abs(field(custom,'transmittance')[0]-0.5)<1e-5,'custom Gaussian');pass('Public Scene + Camera and analytic pixel');
  await engine.resize(0,0);await rejected(()=>engine.renderFrame(),'InvalidState');await engine.resize(320,240);await engine.dispose();await engine.dispose();
  await rejected(()=>engine.renderFrame(),'InvalidState');pass('Suspend, resume, idempotent disposal');
  const overflow=await Engine.create({canvas,maxReferences:10});overflow.loadFixture();const bad=await overflow.requestDebugCapture({pass:'gaussian.sort',maxRecords:8});
  check(bad.error?.code==='CapacityExceeded'&&bad.recordCount===0&&bad.statistics?.gpuStatusFlags===1,'real capacity overflow');await overflow.dispose();pass('GPU capacity overflow reports error');
  const final=await Engine.create({canvas});final.loadFixture();await final.prepare();const finalFrame=await final.renderFrame();await final.waitFrame(finalFrame);host.hrenderEngine=final;pass('Reinitialize same Canvas and present');
  host.hrenderResult={status:'pass',backend:'WebGPU',adapter:caps.adapterDescription,version:version.version,shaderAbi:version.shaderAbi,pixelsCompared:3072,maxError,cases};
  status.textContent=`PASS · ${cases.length} independent SDK checks · ${caps.adapterDescription}`;
}
void run().catch(error=>{host.hrenderResult={status:'error',message:String(error)};status.textContent=String(error);console.error(error);});
