const PREPROCESS_PROJECTION_INVALID: u32 = 2u;
const PREPROCESS_COUNT_INVALID: u32 = 4u;
const PREPROCESS_EMIT_INVALID: u32 = 8u;
const PREPROCESS_WORKGROUP_SIZE: u32 = 128u;

fn preprocessIndex(group: vec3u, groups: vec3u, lane: u32, count: u32) -> u32 {
    if (count == 0u) { return count; }
    let block = group.x + group.y * groups.x;
    // A padded two-dimensional dispatch must not wrap a u32 invocation index.
    if (block > (count - 1u) / PREPROCESS_WORKGROUP_SIZE) { return count; }
    return block * PREPROCESS_WORKGROUP_SIZE + lane;
}

fn finiteF32(value: f32) -> bool {
    return (bitcast<u32>(value) & 0x7f800000u) != 0x7f800000u;
}

fn finite3(value: vec3f) -> bool {
    return finiteF32(value.x) && finiteF32(value.y) && finiteF32(value.z);
}

fn validPixelBounds(bounds: vec4u, extent: vec2u) -> bool {
    return all(bounds.xy < bounds.zw) && all(bounds.zw <= extent);
}

fn tileBounds(pixels: vec4u, tileSize: u32) -> vec4u {
    return vec4u(pixels.xy / tileSize, (pixels.zw - vec2u(1u)) / tileSize + vec2u(1u));
}
