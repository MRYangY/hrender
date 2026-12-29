@group(0) @binding(0) var<storage, read> inputRecords: array<RadixRecord>;
@group(0) @binding(1) var<storage, read_write> localRanks: array<u32>;
@group(0) @binding(2) var<storage, read_write> histogram: array<u32>;
@group(0) @binding(3) var<storage, read> params: RadixParams;
@group(0) @binding(4) var<storage, read_write> status: GpuScanStatus;

var<workgroup> digitMasks: array<atomic<u32>, 64>;

@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let block = group.x + group.y * groups.x;
    let blockValid = block < params.blocks;
    let index = block * RADIX_WORKGROUP_SIZE + lane;
    if (lane < 64u) { atomicStore(&digitMasks[lane], 0u); }
    workgroupBarrier();

    var d = RADIX_DIGITS;
    if (status.total > params.capacity) { atomicOr(&status.flags, RADIX_SORT_INVALID); }
    if (blockValid && status.total <= params.capacity && atomicLoad(&status.flags) == 0u && index < status.total) {
        d = digit(inputRecords[index], params);
        atomicOr(&digitMasks[d * 4u + lane / 32u], 1u << (lane % 32u));
    }
    workgroupBarrier();

    if (d < RADIX_DIGITS) {
        // Count bits for earlier lanes, preserving stable order regardless of atomic execution.
        var rank = 0u;
        for (var word = 0u; word < 4u; word += 1u) {
            let bits = atomicLoad(&digitMasks[d * 4u + word]);
            let partial = (1u << (lane % 32u)) - 1u;
            let mask = select(select(0u, partial, word == lane / 32u), 0xffffffffu, word < lane / 32u);
            rank += countOneBits(bits & mask);
        }
        localRanks[index] = rank;
    }
    if (blockValid && lane < RADIX_DIGITS) {
        var count = 0u;
        for (var word = 0u; word < 4u; word += 1u) {
            count += countOneBits(atomicLoad(&digitMasks[lane * 4u + word]));
        }
        histogram[lane * params.blocks + block] = count;
    }
}
