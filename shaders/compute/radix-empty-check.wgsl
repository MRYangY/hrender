@group(0) @binding(0) var<storage, read_write> status: GpuScanStatus;

// Zero-capacity allocations have a dummy record; they cannot contain an active prefix.
@compute @workgroup_size(1)
fn csMain() {
    if (status.total != 0u && atomicLoad(&status.flags) == 0u) {
        atomicOr(&status.flags, RADIX_SORT_INVALID);
    }
}
