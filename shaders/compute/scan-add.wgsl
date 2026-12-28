@group(0) @binding(0) var<storage, read_write> offsets: array<u32>;
@group(0) @binding(1) var<storage, read> parentOffsets: array<u32>;
@group(0) @binding(2) var<storage, read> params: ScanParams;
@group(0) @binding(3) var<storage, read_write> scanStatus: GpuScanStatus;

@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let block = group.x + group.y * groups.x;
    let index = block * SCAN_WORKGROUP_SIZE + lane;
    if (block >= arrayLength(&parentOffsets) || index >= arrayLength(&offsets)) { return; }
    offsets[index] = addCapped(offsets[index], parentOffsets[block], params.capacity);
}
