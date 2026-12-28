// Matches compute::GpuScanStatus. Additional flags belong to the caller.
struct GpuScanStatus {
    flags: atomic<u32>,
    total: u32,
    reserved0: u32,
    reserved1: u32,
}

const SCAN_CAPACITY_EXCEEDED: u32 = 1u;
