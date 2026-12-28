@group(0) @binding(0) var<storage, read> inputRecords: array<RadixRecord>;
@group(0) @binding(1) var<storage, read> localRanks: array<u32>;
@group(0) @binding(2) var<storage, read> offsets: array<u32>;
@group(0) @binding(3) var<storage, read_write> outputRecords: array<RadixRecord>;
@group(0) @binding(4) var<storage, read> params: RadixParams;
@group(0) @binding(5) var<storage, read_write> status: GpuScanStatus;
@group(0) @binding(6) var<storage, read_write> scanStatus: GpuScanStatus;

@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let block = group.x + group.y * groups.x;
    if (block >= params.blocks || atomicLoad(&status.flags) != 0u) { return; }
    if (atomicLoad(&scanStatus.flags) != 0u || scanStatus.total != status.total || status.total > params.capacity) {
        atomicOr(&status.flags, RADIX_SORT_INVALID);
        return;
    }
    let index = block * RADIX_WORKGROUP_SIZE + lane;
    if (index >= status.total) { return; }
    let record = inputRecords[index];
    let slot = digit(record, params) * params.blocks + block;
    let begin = offsets[slot];
    let end = offsets[slot + 1u];
    let rank = localRanks[index];
    if (end < begin || end > status.total || rank >= end - begin) {
        atomicOr(&status.flags, RADIX_SORT_INVALID);
        return;
    }
    outputRecords[begin + rank] = record;
}
