@group(0) @binding(0) var<storage, read> inputRecords: array<RadixRecord>;
@group(0) @binding(1) var<storage, read_write> localRanks: array<u32>;
@group(0) @binding(2) var<storage, read_write> histogram: array<u32>;
@group(0) @binding(3) var<storage, read> params: RadixParams;
@group(0) @binding(4) var<storage, read_write> status: GpuScanStatus;

var<workgroup> digits: array<u32, 128>;
var<workgroup> digitCounts: array<atomic<u32>, 16>;

@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let block = group.x + group.y * groups.x;
    let blockValid = block < params.blocks;
    let index = block * RADIX_WORKGROUP_SIZE + lane;
    if (lane < RADIX_DIGITS) { atomicStore(&digitCounts[lane], 0u); }
    digits[lane] = RADIX_DIGITS;
    workgroupBarrier();

    if (status.total > params.capacity) { atomicOr(&status.flags, RADIX_SORT_INVALID); }
    if (blockValid && status.total <= params.capacity && atomicLoad(&status.flags) == 0u && index < status.total) {
        let d = digit(inputRecords[index], params);
        digits[lane] = d;
        atomicAdd(&digitCounts[d], 1u);
    }
    workgroupBarrier();

    let d = digits[lane];
    if (d < RADIX_DIGITS) {
        // Count only earlier lanes with the same digit: independent of atomic execution order.
        var rank = 0u;
        for (var previous = 0u; previous < lane; previous += 1u) {
            rank += select(0u, 1u, digits[previous] == d);
        }
        localRanks[index] = rank;
    }
    if (blockValid && lane < RADIX_DIGITS) {
        // Digit-major blocks make a single global exclusive scan produce stable bucket bases.
        histogram[lane * params.blocks + block] = atomicLoad(&digitCounts[lane]);
    }
}
