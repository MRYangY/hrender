const RADIX_WORKGROUP_SIZE: u32 = 128u;
const RADIX_DIGITS: u32 = 16u;
const RADIX_SORT_INVALID: u32 = 16u;

struct RadixRecord { keys: vec4u, }
struct RadixParams {
    capacity: u32,
    blocks: u32,
    shift: u32,
    keyLane: u32,
}

fn digit(record: RadixRecord, params: RadixParams) -> u32 {
    return (record.keys[params.keyLane] >> params.shift) & 15u;
}
