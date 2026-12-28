const TILE_RANGE_INVALID: u32 = 32u;

@group(0) @binding(0) var<storage, read> sorted: array<GpuTileReference>;
@group(0) @binding(1) var<storage, read> params: GpuRenderParams;
@group(0) @binding(2) var<storage, read_write> ranges: array<GpuTileRange>;
@group(0) @binding(3) var<storage, read_write> status: GpuScanStatus;

fn lowerBound(tile: u32, count: u32) -> u32 {
    var first = 0u;
    var last = count;
    while (first < last) {
        let middle = first + (last - first) / 2u;
        if (sorted[middle].keys.x < tile) { first = middle + 1u; }
        else { last = middle; }
    }
    return first;
}

// One writer per tile produces both endpoints together, including the empty-tile value.
@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let block = group.x + group.y * groups.x;
    let tileCount = params.grid.w * params.limits.x;
    if (block > (tileCount - 1u) / 128u) { return; }
    let tile = block * 128u + lane;
    if (tile >= tileCount) { return; }
    ranges[tile] = GpuTileRange(vec2u(0u));
    if (atomicLoad(&status.flags) != 0u || status.total == 0u) { return; }
    if (status.total > params.limits.z || status.total > arrayLength(&sorted)) {
        atomicOr(&status.flags, TILE_RANGE_INVALID);
        return;
    }
    if (sorted[status.total - 1u].keys.x >= tileCount) {
        atomicOr(&status.flags, TILE_RANGE_INVALID);
        return;
    }
    let begin = lowerBound(tile, status.total);
    let end = lowerBound(tile + 1u, status.total);
    if (begin < end) { ranges[tile] = GpuTileRange(vec2u(begin, end)); }
}
