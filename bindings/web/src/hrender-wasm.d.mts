declare const createModule: (options: {canvas: HTMLCanvasElement; locateFile: (name: string) => string}) => Promise<{
  ccall(name: string, result: string | null, types: string[], args: unknown[], options?: {async: boolean}): unknown;
  HEAPF32: Float32Array;
  HEAPU32: Uint32Array;
  HEAPU8: Uint8Array;
  _malloc(size: number): number;
  _free(address: number): void;
}>;
export default createModule;
