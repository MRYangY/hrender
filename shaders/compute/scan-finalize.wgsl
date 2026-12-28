@group(0) @binding(0) var<storage, read> counts: array<u32>;
@group(0) @binding(1) var<storage, read_write> offsets: array<u32>;
@group(0) @binding(2) var<storage, read> params: ScanParams;
@group(0) @binding(3) var<storage, read_write> scanStatus: GpuScanStatus;

@compute @workgroup_size(1)
fn csMain() {
    var total = 0u;
    if (params.count > 0u) {
        let last = params.count - 1u;
        total = addCapped(offsets[last], boundValue(counts[last], params.capacity), params.capacity);
    }
    offsets[params.count] = total;
    scanStatus.total = total;
}
