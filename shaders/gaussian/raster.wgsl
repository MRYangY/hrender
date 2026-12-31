const TILE_RASTER_INVALID: u32 = 64u;

@group(0) @binding(0) var<storage, read> projected: array<GpuProjectedGaussian>;
@group(0) @binding(1) var<storage, read> sorted: array<GpuTileReference>;
@group(0) @binding(2) var<storage, read> ranges: array<GpuTileRange>;
@group(0) @binding(3) var<storage, read> params: GpuRenderParams;
@group(0) @binding(4) var<storage, read_write> status: GpuScanStatus;
@group(0) @binding(5) var outputImage: texture_storage_2d<rgba32float, write>;

fn finiteRaster(value: f32) -> bool {
    return (bitcast<u32>(value) & 0x7f800000u) != 0x7f800000u;
}

fn shade(pixel: vec2u, tile: u32) -> vec4f {
    let background = vec4f(params.background.xyz, 1.0);
    if (atomicLoad(&status.flags) != 0u) { return background; }
    let range = ranges[tile].range;
    if (range.y < range.x || range.y > status.total || range.y > arrayLength(&sorted)) {
        atomicOr(&status.flags, TILE_RASTER_INVALID);
        return background;
    }
    let samplePosition = vec2f(pixel) + vec2f(0.5);
    let sigmaSquared = params.thresholds.x * params.thresholds.x;
    var color = vec3f(0.0);
    var transmittance = 1.0;
    for (var i = range.x; i < range.y; i += 1u) {
        let reference = sorted[i].keys;
        if (reference.x != tile || reference.z >= params.limits.y || reference.z >= arrayLength(&projected)) {
            atomicOr(&status.flags, TILE_RASTER_INVALID);
            return background;
        }
        let gaussian = projected[reference.z];
        if (gaussian.metadata.x == 0u || gaussian.metadata.y != reference.y || gaussian.metadata.z != reference.z) {
            atomicOr(&status.flags, TILE_RASTER_INVALID);
            return background;
        }
        if (any(pixel < gaussian.bounds.xy) || any(pixel >= gaussian.bounds.zw)) { continue; }
        let delta = samplePosition - gaussian.centerDepthOpacity.xy;
        let conic = gaussian.conic.xyz;
        let q = max(0.0, conic.x * delta.x * delta.x + 2.0 * conic.y * delta.x * delta.y + conic.z * delta.y * delta.y);
        if (q > sigmaSquared) { continue; }
        if (!finiteRaster(q)) {
            atomicOr(&status.flags, TILE_RASTER_INVALID);
            return background;
        }
        let alpha = min(params.thresholds.w, gaussian.centerDepthOpacity.w * exp(-0.5 * q));
        if (alpha < params.thresholds.z) { continue; }
        color += transmittance * alpha * gaussian.color.xyz;
        transmittance *= 1.0 - alpha;
        if (params.background.w > 0.0 && transmittance <= params.background.w) { break; }
    }
    color += transmittance * params.background.xyz;
    if (!finiteRaster(color.x) || !finiteRaster(color.y) || !finiteRaster(color.z) || !finiteRaster(transmittance)) {
        atomicOr(&status.flags, TILE_RASTER_INVALID);
        return background;
    }
    return vec4f(color, transmittance);
}

// One workgroup per tile. Each lane processes its strided pixel indices in that tile only.
@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let tile = group.x + group.y * groups.x;
    let tileCount = params.grid.w * params.limits.x;
    if (tile >= tileCount) { return; }
    let origin = vec2u(tile % params.grid.w, tile / params.grid.w) * params.grid.z;
    let extent = min(vec2u(params.grid.z), params.grid.xy - origin);
    let area = extent.x * extent.y;
    for (var index = lane; index < area; index += 128u) {
        let pixel = origin + vec2u(index % extent.x, index / extent.x);
        textureStore(outputImage, vec2i(pixel), shade(pixel, tile));
    }
}

// Workgroup data uses its own type, independent of the storage-buffer ABI.
struct CachedGaussian {
    centerDepthOpacity: vec4f,
    conic: vec4f,
    color: vec4f,
    bounds: vec4u,
    visible: u32,
}
var<workgroup> batch: array<CachedGaussian, 64>;
var<workgroup> tileRange: vec2u;
var<workgroup> unfinished: atomic<u32>;
var<workgroup> tileDone: bool;

fn blend(pixel: vec2u, gaussian: CachedGaussian, accumulated: vec4f) -> vec4f {
    if (gaussian.visible == 0u || any(pixel < gaussian.bounds.xy) || any(pixel >= gaussian.bounds.zw)) {
        return accumulated;
    }
    let delta = vec2f(pixel) + 0.5 - gaussian.centerDepthOpacity.xy;
    let conic = gaussian.conic.xyz;
    let q = max(0.0, conic.x * delta.x * delta.x + 2.0 * conic.y * delta.x * delta.y + conic.z * delta.y * delta.y);
    if (q > params.thresholds.x * params.thresholds.x) { return accumulated; }
    let alpha = min(params.thresholds.w, gaussian.centerDepthOpacity.w * exp(-0.5 * q));
    if (alpha < params.thresholds.z) { return accumulated; }
    return vec4f(accumulated.xyz + accumulated.w * alpha * gaussian.color.xyz, accumulated.w * (1.0 - alpha));
}

fn storeBlend(pixel: vec2u, color: vec4f) {
    textureStore(outputImage, vec2i(pixel), vec4f(color.xyz + color.w * params.background.xyz, color.w));
}

// Tiles up to 16x16 use one workgroup-local fetch of each Gaussian for both
// pixels per lane. Storage traffic no longer scales with the number of pixels.
@compute @workgroup_size(128)
fn tiledMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
             @builtin(local_invocation_index) lane: u32) {
    let tile = group.x + group.y * groups.x;
    if (tile >= params.grid.w * params.limits.x) { return; }
    if (lane == 0u) {
        tileRange = vec2u(0u);
        if (atomicLoad(&status.flags) == 0u) {
            let range = ranges[tile].range;
            if (range.y >= range.x && range.y <= status.total && range.y <= arrayLength(&sorted)) {
                tileRange = range;
            } else {
                atomicOr(&status.flags, TILE_RASTER_INVALID);
            }
        }
    }
    let range = workgroupUniformLoad(&tileRange);
    let origin = vec2u(tile % params.grid.w, tile / params.grid.w) * params.grid.z;
    let extent = min(vec2u(params.grid.z), params.grid.xy - origin);
    let area = extent.x * extent.y;
    let pixel0 = origin + vec2u(lane % extent.x, lane / extent.x);
    let pixel1 = origin + vec2u((lane + 128u) % extent.x, (lane + 128u) / extent.x);
    var color0 = vec4f(0.0, 0.0, 0.0, 1.0);
    var color1 = color0;
    var active0 = lane < area;
    var active1 = lane + 128u < area;
    for (var base = range.x; base < range.y; base += 64u) {
        if (lane == 0u) { atomicStore(&unfinished, 0u); }
        let size = min(64u, range.y - base);
        if (lane < size) {
            let key = sorted[base + lane].keys;
            let data = projected[key.z];
            if (key.x != tile || key.z >= params.limits.y || data.metadata.x == 0u ||
                data.metadata.y != key.y || data.metadata.z != key.z) {
                atomicOr(&status.flags, TILE_RASTER_INVALID);
            }
            batch[lane] = CachedGaussian(data.centerDepthOpacity, data.conic, data.color, data.bounds, data.metadata.x);
        }
        workgroupBarrier();
        for (var i = 0u; i < size && (active0 || active1); i += 1u) {
            if (active0) {
                color0 = blend(pixel0, batch[i], color0);
                active0 = params.background.w == 0.0 || color0.w > params.background.w;
            }
            if (active1) {
                color1 = blend(pixel1, batch[i], color1);
                active1 = params.background.w == 0.0 || color1.w > params.background.w;
            }
        }
        if (active0 || active1) { atomicOr(&unfinished, 1u); }
        workgroupBarrier();
        if (lane == 0u) { tileDone = atomicLoad(&unfinished) == 0u; }
        if (workgroupUniformLoad(&tileDone)) { break; }
    }
    if (lane < area) { storeBlend(pixel0, color0); }
    if (lane + 128u < area) { storeBlend(pixel1, color1); }
}
