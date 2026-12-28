struct CaptureParams { count: u32, width: u32, reserved0: u32, reserved1: u32, }
@group(0) @binding(0) var<storage, read> params: CaptureParams;
@group(0) @binding(1) var<storage, read_write> pixels: array<vec4f>;
@group(0) @binding(2) var linearImage: texture_2d<f32>;

@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let block = group.x + group.y * groups.x;
    let id = block * 128u + lane;
    if (id >= params.count) { return; }
    pixels[id] = textureLoad(linearImage, vec2i(i32(id % params.width), i32(id / params.width)), 0);
}
