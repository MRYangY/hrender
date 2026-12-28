@group(0) @binding(0) var<storage, read> projected: array<GpuProjectedGaussian>;
@group(0) @binding(1) var<storage, read> params: GpuRenderParams;
@group(0) @binding(2) var<storage, read> offsets: array<u32>;
@group(0) @binding(3) var<storage, read_write> references: array<GpuTileReference>;
@group(0) @binding(4) var<storage, read_write> scanStatus: GpuScanStatus;

@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let id = preprocessIndex(group, groups, lane, params.limits.y);
    if (id >= params.limits.y || atomicLoad(&scanStatus.flags) != 0u) { return; }
    let gaussian = projected[id];
    if (gaussian.metadata.x == 0u) { return; }
    if (!validPixelBounds(gaussian.bounds, params.grid.xy)) {
        atomicOr(&scanStatus.flags, PREPROCESS_EMIT_INVALID);
        return;
    }
    let bounds = tileBounds(gaussian.bounds, params.grid.z);
    let size = bounds.zw - bounds.xy;
    let begin = offsets[id];
    let end = offsets[id + 1u];
    let count = size.x * size.y;
    if (end < begin || end - begin != count || end > params.limits.z || end > arrayLength(&references)) {
        atomicOr(&scanStatus.flags, PREPROCESS_EMIT_INVALID);
        return;
    }
    var index = begin;
    for (var y = bounds.y; y < bounds.w; y += 1u) {
        for (var x = bounds.x; x < bounds.z; x += 1u) {
            references[index] = GpuTileReference(vec4u(y * params.grid.w + x, gaussian.metadata.y, id, 0u));
            index += 1u;
        }
    }
}
