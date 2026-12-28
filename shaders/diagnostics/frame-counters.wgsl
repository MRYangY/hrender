// The producer wrote an atomic status field; at a later pass it is read as its u32 ABI word.
struct StatusWords { flags: u32, total: u32, reserved0: u32, reserved1: u32, }
struct FrameCounters { visible: atomic<u32>, references: u32, flags: u32, reserved: u32, }

@group(0) @binding(0) var<storage, read> projected: array<GpuProjectedGaussian>;
@group(0) @binding(1) var<storage, read> params: GpuRenderParams;
@group(0) @binding(2) var<storage, read> status: StatusWords;
@group(0) @binding(3) var<storage, read_write> counters: FrameCounters;

var<workgroup> blockVisible: atomic<u32>;

@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let block = group.x + group.y * groups.x;
    let id = block * 128u + lane;
    if (lane == 0u) { atomicStore(&blockVisible, 0u); }
    workgroupBarrier();
    if (id < params.limits.y && projected[id].metadata.x != 0u) { atomicAdd(&blockVisible, 1u); }
    workgroupBarrier();
    if (lane == 0u) {
        atomicAdd(&counters.visible, atomicLoad(&blockVisible));
        if (block == 0u) {
            counters.references = status.total;
            counters.flags = status.flags;
        }
    }
}
