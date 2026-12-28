@group(0) @binding(0) var<storage, read> inputValues: array<u32>;
@group(0) @binding(1) var<storage, read_write> localOffsets: array<u32>;
@group(0) @binding(2) var<storage, read_write> blockSums: array<u32>;
@group(0) @binding(3) var<storage, read> params: ScanParams;
@group(0) @binding(4) var<storage, read_write> scanStatus: GpuScanStatus;

var<workgroup> sums: array<u32, 128>;

// Blelloch exclusive scan per workgroup, with zero padding in the last block.
@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let count = arrayLength(&inputValues);
    let block = group.x + group.y * groups.x;
    let blockValid = block < arrayLength(&blockSums);
    let index = block * SCAN_WORKGROUP_SIZE + lane;
    var value = 0u;
    if (blockValid && index < count) { value = boundValue(inputValues[index], params.capacity); }
    sums[lane] = value;
    workgroupBarrier();

    for (var stride = 1u; stride < SCAN_WORKGROUP_SIZE; stride *= 2u) {
        let treeIndex = (lane + 1u) * stride * 2u - 1u;
        if (treeIndex < SCAN_WORKGROUP_SIZE) {
            sums[treeIndex] = addCapped(sums[treeIndex], sums[treeIndex - stride], params.capacity);
        }
        workgroupBarrier();
    }
    if (lane == 0u) {
        if (blockValid) { blockSums[block] = sums[SCAN_WORKGROUP_SIZE - 1u]; }
        sums[SCAN_WORKGROUP_SIZE - 1u] = 0u;
    }
    workgroupBarrier();

    for (var stride = SCAN_WORKGROUP_SIZE / 2u; stride > 0u; stride /= 2u) {
        let treeIndex = (lane + 1u) * stride * 2u - 1u;
        if (treeIndex < SCAN_WORKGROUP_SIZE) {
            let left = sums[treeIndex - stride];
            let parent = sums[treeIndex];
            sums[treeIndex - stride] = parent;
            sums[treeIndex] = addCapped(parent, left, params.capacity);
        }
        workgroupBarrier();
    }
    if (blockValid && index < count) { localOffsets[index] = sums[lane]; }
}
