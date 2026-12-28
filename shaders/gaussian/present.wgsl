struct DisplayParams {
    rowWords: u32,
    bgra: u32,
    reserved0: u32,
    reserved1: u32,
}

@group(0) @binding(0) var<storage, read> params: GpuRenderParams;
@group(0) @binding(1) var<storage, read_write> status: GpuScanStatus;
@group(0) @binding(2) var<storage, read> displayParams: DisplayParams;
@group(0) @binding(3) var<storage, read_write> display: array<u32>;
@group(0) @binding(4) var linearImage: texture_2d<f32>;

fn linearToSrgb(value: vec3f) -> vec3f {
    let color = clamp(value, vec3f(0.0), vec3f(1.0));
    return select(1.055 * pow(color, vec3f(1.0 / 2.4)) - vec3f(0.055), color * 12.92, color <= vec3f(0.0031308));
}

@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let block = group.x + group.y * groups.x;
    let count = params.grid.x * params.grid.y;
    if (block > (count - 1u) / 128u) { return; }
    let index = block * 128u + lane;
    if (index >= count) { return; }
    let pixel = vec2u(index % params.grid.x, index / params.grid.x);
    // A failed frame never presents partially rendered data, even if the error arose during raster.
    var color = params.background.xyz;
    if (atomicLoad(&status.flags) == 0u) { color = textureLoad(linearImage, vec2i(pixel), 0).xyz; }
    var rgb = vec3u(round(linearToSrgb(color) * 255.0));
    if (displayParams.bgra != 0u) { rgb = rgb.zyx; }
    display[pixel.y * displayParams.rowWords + pixel.x] = rgb.x | (rgb.y << 8u) | (rgb.z << 16u) | 0xff000000u;
}
