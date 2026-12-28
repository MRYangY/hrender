const SCAN_WORKGROUP_SIZE: u32 = 128u;

struct ScanParams {
    count: u32,
    capacity: u32,
    reserved0: u32,
    reserved1: u32,
}

// Both operands are already bounded by capacity. Saturation is associative and cannot wrap u32.
fn addCapped(a: u32, b: u32, capacity: u32) -> u32 {
    if (a > capacity - b) {
        atomicOr(&scanStatus.flags, SCAN_CAPACITY_EXCEEDED);
        return capacity;
    }
    return a + b;
}

fn boundValue(value: u32, capacity: u32) -> u32 {
    if (value > capacity) {
        atomicOr(&scanStatus.flags, SCAN_CAPACITY_EXCEEDED);
        return capacity;
    }
    return value;
}
