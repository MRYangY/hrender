import assert from 'node:assert/strict';
import {runGpuSample, until} from './browser-harness.mjs';
const sdk='node_modules/@haimiandev/hrender/';
await runGpuSample('web-sdk-consumer',async({page,pageUrl,evaluate,navigate,screenshot,hardwareAdapter,assertNoUnexpectedErrors})=>{
  await page.send('Page.addScriptToEvaluateOnNewDocument',{source:`if(typeof GPUAdapter!=='undefined'){
    const original=GPUAdapter.prototype.requestDevice; GPUAdapter.prototype.requestDevice=async function(...args){const device=await original.apply(this,args);window.hrenderTestDevice=device;return device;};
    window.hrenderGpuCalls=[];for(const [prototype,name,kind] of [[GPUQueue.prototype,'submit','submit'],[GPUBuffer.prototype,'mapAsync','map']]){const method=prototype[name];prototype[name]=function(...args){const result=method.apply(this,args);window.hrenderGpuCalls.push(kind);return result;};}
  }`});
  await navigate('Page.navigate',{url:pageUrl});
  const result=await until(async()=>{const value=await evaluate('window.hrenderResult');if(value?.status==='error')throw new Error(value.message);assertNoUnexpectedErrors();return value?.status==='pass'?value:null;},'independent SDK consumer',180000);
  const adapter=await hardwareAdapter(result.adapter);assert.equal(result.version,'0.2.0');assert.equal(result.shaderAbi,2);assert.equal(result.pixelsCompared,3072);assert.ok(result.maxError<=0.0008);assert.equal(result.cases.length,10);
  const calls=await evaluate('window.hrenderGpuCalls');assert.equal(calls[0],'submit');assert.ok(calls.filter(c=>c==='submit').length>calls.filter(c=>c==='map').length);
  await screenshot('web-sdk-consumer.png',true);
  const loss=await evaluate(`(async()=>{const d=window.hrenderTestDevice;d.destroy();const info=await d.lost;await new Promise(r=>requestAnimationFrame(r));let code='';try{window.hrenderEngine.poll();}catch(e){code=e.code;}await window.hrenderEngine.dispose();return {reason:info.reason,code};})()`);
  assert.equal(loss.reason,'destroyed');assert.equal(loss.code,'DeviceLost');assertNoUnexpectedErrors();
  return {adapter,checks:result.cases,pixelsCompared:result.pixelsCompared,maxError:result.maxError,version:result.version,shaderAbi:result.shaderAbi,deviceLoss:loss,commandCounts:{submit:calls.filter(c=>c==='submit').length,map:calls.filter(c=>c==='map').length}};
},{consumer:true,pageFile:'index.html',files:[['index.html','text/html'],['dist/main.js','text/javascript'],[sdk+'index.js','text/javascript'],[sdk+'hrender-wasm.mjs','text/javascript'],[sdk+'hrender-wasm.wasm','application/wasm']]});
