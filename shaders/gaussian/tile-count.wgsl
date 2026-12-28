@group(0) @binding(0) var<storage, read> projected: array<GpuProjectedGaussian>;
@group(0) @binding(1) var<storage, read> params: GpuRenderParams;
@group(0) @binding(2) var<storage, read_write> counts: array<u32>;
@group(0) @binding(3) var<storage, read_write> scanStatus: GpuScanStatus;

@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let id = preprocessIndex(group, groups, lane, params.limits.y);
    if (id >= params.limits.y) { return; }
    counts[id] = 0u;
    let gaussian = projected[id];
    if (gaussian.metadata.x == 0u) { return; }
    if (!validPixelBounds(gaussian.bounds, params.grid.xy)) {
        atomicOr(&scanStatus.flags, PREPROCESS_COUNT_INVALID);
        return;
    }
    let bounds = tileBounds(gaussian.bounds, params.grid.z);
    let size = bounds.zw - bounds.xy;
    counts[id] = size.x * size.y;
}
