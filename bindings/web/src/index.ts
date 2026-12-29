import createModule from './hrender-wasm.mjs';

export const Backend = {WebGPU:'WebGPU', Vulkan:'Vulkan', OpenGL:'OpenGL', OpenGLES:'OpenGLES'} as const;
export type Backend = typeof Backend[keyof typeof Backend];
export const VERSION = '0.2.0';
export type Vec3 = readonly [number, number, number];
export type Quaternion = readonly [number, number, number, number]; // w,x,y,z
export interface Extent {width:number; height:number}
export interface Camera {position:Vec3; orientation:Quaternion; verticalFovRadians:number; nearPlane:number; farPlane:number}
export interface Gaussian {position:Vec3; scale:Vec3; rotation:Quaternion; color:Vec3; opacity:number}
export interface EngineOptions {
  canvas:HTMLCanvasElement; backend?:Backend; tileSize?:number; maxReferences?:number; maxPixels?:number;
  sigmaCutoff?:number; minVariance?:number; alphaThreshold?:number; alphaCap?:number; transmittanceCutoff?:number; background?:Vec3;
  maxFramesInFlight?:number; maxPendingCaptures?:number; maxCaptureRecords?:number; maxCaptureBytes?:number; maxFrameHistory?:number;
  wasmUrl?:string | URL; onError?:(error:HRenderError)=>void;
}
export interface Capabilities {backend:Backend; profile:string; adapterDescription:string; maxBufferSize:number; maxStorageBufferBindingSize:number;
  maxTextureDimension2D:number; maxStorageBuffersPerShaderStage:number; maxComputeInvocationsPerWorkgroup:number;
  maxComputeWorkgroupsPerDimension:number; maxStorageTexturesPerShaderStage:number; gpuTimestamps:boolean}
export interface ErrorInfo {code:string; message:string}
export class HRenderError extends Error { constructor(readonly code:string, message:string) { super(message); this.name='HRenderError'; } }
export interface FrameStatistics {
  frameId:number; resourceGeneration:number; sceneRevision:number; cameraRevision:number; backend:Backend; profile:string; extent:Extent;
  inputGaussians:number; tileCount:number; referenceCapacity:number; radixPasses:number; sceneAssetBytes:number; allocatedBufferBytes:number;
  allocatedTextureBytes:number; referenceBufferBytes:number; visibleGaussians:number|null; referenceCount:number|null; gpuStatusFlags:number|null;
  logicalReferenceBytes:number|null; stages:{resetMs:number; projectionMs:number; countMs:number; scanMs:number; emitMs:number; sortMs:number; rangeMs:number; rasterMs:number; displayMs:number};
  prepareWallMs:number; encodingMs:number; presentationEncodingMs:number; diagnosticsEncodingMs:number; submitCpuMs:number;
  submitToCompletionMs:number|null; gpuTimeMs:number|null; complete:boolean; error:ErrorInfo|null;
}
const passes = ['frame.statistics','gaussian.projection','gaussian.count','gaussian.scan','gaussian.emit','gaussian.sort','gaussian.range','gaussian.raster'] as const;
const fields = ['centerX','centerY','depth','opacity','conicA','conicB','conicC','red','green','blue','minX','minY','maxX','maxY','visible','depthKey','gaussianId','count','offset','tileId','begin','end','transmittance'] as const;
export type DebugPass = typeof passes[number];
export type DebugField = typeof fields[number];
export interface DebugCaptureRequest {pass:Exclude<DebugPass,'frame.statistics'>; fields?:readonly DebugField[]; maxRecords?:number}
export interface DebugCapture {requestId:number; frameId:number; pass:DebugPass; totalRecords:number; recordCount:number; truncated:boolean;
  error:ErrorInfo|null; statistics:FrameStatistics|null; fields:ReadonlyArray<{field:DebugField; type:'u32'; values:Uint32Array} | {field:DebugField; type:'f32'; values:Float32Array}>;}
export interface Fixture {gaussianCount:number; camera:Camera; recommendedExtent:Extent; background:Vec3}
export interface GaussianPlyScene {
  gaussianCount:number;
  shDegree:0|1|2|3;
  minimum:Vec3;
  maximum:Vec3;
}
export interface CpuReference {extent:Extent; visibleGaussians:number; referenceCount:number; pixels:Float32Array} // linear RGB, T
type Module = Awaited<ReturnType<typeof createModule>>;
type Envelope<T> = {ok:true;value:T}|{ok:false;error:ErrorInfo};
type RawCapture = Omit<DebugCapture,'fields'> & {fields:{field:DebugField;type:'u32'|'f32';values:number[]}[]};

const invalid=(message:string)=>new HRenderError('InvalidArgument',message);
function integer(value:number, name:string, zero=false):number {if(!Number.isSafeInteger(value)||value<(zero?0:1)||value>0xffffffff) throw invalid(`${name} must be ${zero?'nonnegative':'positive'} u32`); return value;}
function finite(value:number,name:string):number {if(!Number.isFinite(value)||!Number.isFinite(Math.fround(value))) throw invalid(`${name} must be finite f32`);return value;}
function tuple(value:readonly number[], length:number,name:string):number[] {if(value.length!==length) throw invalid(`${name} must contain ${length} values`);return Array.from(value,v=>finite(v,name));}
function parse<T>(raw:unknown):T {const result=JSON.parse(String(raw)) as Envelope<T>;if(!result.ok) throw new HRenderError(result.error.code,result.error.message);return result.value;}
const canvasOwners=new WeakSet<HTMLCanvasElement>();
const pause=()=>new Promise<void>(resolve=>setTimeout(resolve,8));

/** Host scene data. Inputs are copied and remain independent of WASM memory. */
export class Scene {
  #records:Float32Array[]=[];
  addGaussians(gaussians:readonly Gaussian[]|Float32Array):this {
    const packed=gaussians instanceof Float32Array?new Float32Array(gaussians):new Float32Array(gaussians.flatMap(g=>[...tuple(g.position,3,'position'),...tuple(g.scale,3,'scale'),...tuple(g.rotation,4,'rotation'),...tuple(g.color,3,'color'),finite(g.opacity,'opacity')]));
    if(packed.length%14) throw invalid('Packed Gaussian array must have 14 f32 values per record');
    for(let i=0;i<packed.length;i+=14){const v=packed.subarray(i,i+14); if(!v.every(Number.isFinite)||v.slice(3,6).some(x=>x<=0)||v.slice(6,10).every(x=>x===0)||v.slice(10,14).some(x=>x<0||x>1)) throw invalid('Invalid Gaussian record');}
    this.#records.push(packed);return this;
  }
  get gaussianCount():number{return this.#records.reduce((n,v)=>n+v.length/14,0);}
  /** Returns an owned copy in position, scale, wxyz rotation, linear RGB, opacity order. */
  packed():Float32Array {const out=new Float32Array(this.gaussianCount*14);let offset=0;for(const records of this.#records){out.set(records,offset);offset+=records.length;}return out;}
}

export class Engine {
  #module:Module; #canvas:HTMLCanvasElement; #attribute:string|null; #busy=false; #disposed=false; #onError?:EngineOptions['onError'];
  private constructor(module:Module,canvas:HTMLCanvasElement,attribute:string|null,onError?:EngineOptions['onError']){this.#module=module;this.#canvas=canvas;this.#attribute=attribute;this.#onError=onError;}
  static async create(options:EngineOptions):Promise<Engine> {
    const canvas=options.canvas;
    if(!(canvas instanceof HTMLCanvasElement)||!document.contains(canvas))throw invalid('Canvas must be attached to the document');
    if(canvasOwners.has(canvas))throw new HRenderError('Busy','Canvas already belongs to an Engine');
    const backend=Object.values(Backend).indexOf(options.backend??Backend.WebGPU);if(backend<0)throw invalid('Unknown backend');
    const values=[backend,integer(canvas.width,'width'),integer(canvas.height,'height'),integer(options.tileSize??16,'tileSize'),integer(options.maxReferences??4194304,'maxReferences',true),integer(options.maxPixels??16777216,'maxPixels'),
      finite(options.sigmaCutoff??3,'sigmaCutoff'),finite(options.minVariance??0.3,'minVariance'),finite(options.alphaThreshold??1/255,'alphaThreshold'),finite(options.alphaCap??0.99,'alphaCap'),finite(options.transmittanceCutoff??0.0001,'transmittanceCutoff'),
      ...tuple(options.background??[0.015,0.025,0.045],3,'background'),integer(options.maxFramesInFlight??2,'maxFramesInFlight'),integer(options.maxPendingCaptures??2,'maxPendingCaptures'),integer(options.maxCaptureRecords??4096,'maxCaptureRecords'),integer(options.maxCaptureBytes??1048576,'maxCaptureBytes'),integer(options.maxFrameHistory??64,'maxFrameHistory')];
    const attribute=canvas.getAttribute('data-hrender-canvas'); const key=crypto.randomUUID();canvas.setAttribute('data-hrender-canvas',key);canvasOwners.add(canvas);
    try{
      const module=await createModule({canvas,locateFile:name=>name.endsWith('.wasm')?String(options.wasmUrl??new URL('./hrender-wasm.wasm',import.meta.url)):new URL(name,import.meta.url).href});
      const selector=`[data-hrender-canvas="${key}"]`;const args=[values[0],selector,...values.slice(1)];
      const types=['number','string',...values.slice(1).map(()=> 'number')];
      parse(await module.ccall('hr_create','string',types,args,{async:true}));
      return new Engine(module,canvas,attribute,options.onError);
    }catch(error){canvasOwners.delete(canvas);if(attribute===null)canvas.removeAttribute('data-hrender-canvas');else canvas.setAttribute('data-hrender-canvas',attribute);throw error;}
  }
  #check(){if(this.#disposed)throw new HRenderError('InvalidState','Engine is disposed');if(this.#busy)throw new HRenderError('Busy','Engine operation in progress');}
  #call<T>(name:string,types:string[]=[],args:unknown[]=[]):T{return parse<T>(this.#module.ccall(name,'string',types,args));}
  async #asyncCall<T>(name:string,types:string[]=[],args:unknown[]=[]):Promise<T>{return parse<T>(await this.#module.ccall(name,'string',types,args,{async:true}));}
  #drainErrors(){const errors=this.#call<ErrorInfo[]>('hr_errors');for(const error of errors)this.#onError?.(new HRenderError(error.code,error.message));}
  #sync<T>(fn:()=>T):T{this.#check();this.#busy=true;try{return fn();}finally{try{this.#drainErrors();}finally{this.#busy=false;}}}
  async #operation<T>(fn:()=>Promise<T>):Promise<T>{this.#check();this.#busy=true;try{return await fn();}finally{try{this.#drainErrors();}finally{this.#busy=false;}}}
  #withArray<T>(data:Float32Array|Uint32Array,fn:(pointer:number)=>T):T {
    const pointer=data.byteLength?this.#module._malloc(data.byteLength):0;if(data.byteLength&&!pointer)throw new HRenderError('CapacityExceeded','WASM allocation failed');
    try{if(data.length){if(data instanceof Float32Array)this.#module.HEAPF32.set(data,pointer/4);else this.#module.HEAPU32.set(data,pointer/4);}return fn(pointer);}finally{if(pointer)this.#module._free(pointer);}
  }
  createScene():Scene{return new Scene();}
  setScene(scene:Scene):void{this.#sync(()=>{const data=scene.packed();this.#withArray(data,p=>this.#call('hr_scene',['number','number'],[p,scene.gaussianCount]));});}
  /** Replaces the scene with a binary little-endian 3DGS PLY. Set the camera after loading. */
  async loadGaussianPly(source:Blob|URL|string, options:{signal?:AbortSignal}={}):Promise<GaussianPlyScene> {
    return this.#operation(async()=>{
      const maxBytes=256*1024*1024;
      const tooLarge=()=>new HRenderError('CapacityExceeded','PLY exceeds the 256 MiB input limit');
      let bytes:Uint8Array;
      options.signal?.throwIfAborted();
      if(source instanceof Blob){
        if(source.size>maxBytes)throw tooLarge();
        bytes=new Uint8Array(await source.arrayBuffer());
      }else{
        const response=await fetch(source,{signal:options.signal});
        if(!response.ok||!response.body)throw new HRenderError('BackendError',`Unable to fetch PLY (HTTP ${response.status})`);
        if(Number(response.headers.get('content-length'))>maxBytes){
          await response.body.cancel();
          throw tooLarge();
        }
        const reader=response.body.getReader();
        const chunks:Uint8Array[]=[];
        let size=0;
        try{
          for(;;){
            const {done,value}=await reader.read();
            if(done)break;
            size+=value.byteLength;
            if(size>maxBytes){await reader.cancel();throw tooLarge();}
            chunks.push(value);
          }
        }finally{reader.releaseLock();}
        bytes=new Uint8Array(size);
        let offset=0;
        for(const chunk of chunks){bytes.set(chunk,offset);offset+=chunk.byteLength;}
      }
      options.signal?.throwIfAborted();
      if(!bytes.length)throw invalid('Empty Gaussian PLY');
      const pointer=this.#module._malloc(bytes.length);
      if(!pointer)throw tooLarge();
      try{
        this.#module.HEAPU8.set(bytes,pointer);
        return this.#call<GaussianPlyScene>('hr_ply',['number','number'],[pointer,bytes.length]);
      }finally{this.#module._free(pointer);}
    });
  }
  loadFixture():Fixture{return this.#sync(()=>this.#call<Fixture>('hr_fixture'));}
  setCamera(camera:Camera):void{this.#sync(()=>this.#withArray(new Float32Array([...tuple(camera.position,3,'position'),...tuple(camera.orientation,4,'orientation'),finite(camera.verticalFovRadians,'FOV'),finite(camera.nearPlane,'near'),finite(camera.farPlane,'far')]),p=>this.#call('hr_camera',['number'],[p])));}
  capabilities():Capabilities{return this.#sync(()=>this.#call('hr_capabilities'));}
  version():{version:string;shaderAbi:number}{return this.#sync(()=>this.#call('hr_version'));}
  async prepare():Promise<void>{await this.#operation(()=>this.#asyncCall('hr_prepare'));}
  async renderFrame():Promise<number>{return this.#operation(()=>this.#asyncCall<number>('hr_render'));}
  async resize(width:number,height:number):Promise<void>{await this.#operation(()=>this.#asyncCall('hr_resize',['number','number'],[integer(width,'width',true),integer(height,'height',true)]));}
  poll():void{this.#sync(()=>this.#call('hr_poll'));}
  frameStatistics(frameId=0):FrameStatistics|null{return this.#sync(()=>this.#call('hr_statistics',['number'],[frameId]));}
  async waitFrame(frameId:number):Promise<FrameStatistics>{for(;;){if(this.#disposed)throw new HRenderError('Cancelled','Engine disposed');if(!this.#busy){this.poll();const stats=this.frameStatistics(frameId);if(!stats)throw invalid('Frame not in history');if(stats.complete)return stats;}await pause();}}
  async #capture(pass:DebugPass,requested:readonly DebugField[],maxRecords:number):Promise<DebugCapture>{
    const passId=passes.indexOf(pass);if(passId<0)throw invalid('Unknown capture pass');const indices=requested.map(field=>{const i=fields.indexOf(field);if(i<0)throw invalid('Unknown field');return i;});
    let id=0;
    try{
      await this.#operation(async()=>{id=this.#withArray(new Uint32Array(indices),p=>this.#call<number>('hr_request',['number','number','number','number'],[passId,p,indices.length,maxRecords]));await this.#asyncCall('hr_render');});
      for(;;){if(this.#disposed)throw new HRenderError('Cancelled','Engine disposed');if(!this.#busy){this.poll();const result=this.#sync(()=>this.#call<RawCapture|null>('hr_take',['number'],[id]));if(result)return {...result,fields:result.fields.map(field=>field.type==='u32'?{field:field.field,type:'u32',values:new Uint32Array(field.values)}:{field:field.field,type:'f32',values:new Float32Array(field.values)})};}await pause();}
    }catch(error){if(id&&!this.#disposed&&!this.#busy){try{this.#sync(()=>{this.#call('hr_cancel',['number'],[id]);this.#call('hr_take',['number'],[id]);});}catch{/* original error */}}throw error;}
  }
  /** Explicitly submits one capture frame and asynchronously resolves its bounded GPU readback. */
  requestDebugCapture(request:DebugCaptureRequest):Promise<DebugCapture>{return this.#capture(request.pass,request.fields??[],integer(request.maxRecords??4096,'maxRecords'));}
  requestFrameStatistics():Promise<DebugCapture>{return this.#capture('frame.statistics',[],0);}
  /** Explicit CPU reference computation, with an independently owned pixel array. */
  cpuReference():CpuReference{return this.#sync(()=>{const raw=this.#call<Omit<CpuReference,'pixels'>&{address:number;length:number}>('hr_reference');try{const {address,length,...metadata}=raw;return {...metadata,pixels:this.#module.HEAPF32.slice(address/4,address/4+length)};}finally{this.#module.ccall('hr_clear_reference',null,[],[]);}});}
  async dispose():Promise<void>{if(this.#disposed)return;this.#check();try{await this.#operation(()=>this.#asyncCall('hr_dispose'));}finally{this.#disposed=true;canvasOwners.delete(this.#canvas);if(this.#attribute===null)this.#canvas.removeAttribute('data-hrender-canvas');else this.#canvas.setAttribute('data-hrender-canvas',this.#attribute);}}
}
