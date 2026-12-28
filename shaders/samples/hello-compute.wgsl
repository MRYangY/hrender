@group(0) @binding(0) var<storage, read> inputValues: array<u32>;
@group(0) @binding(1) var<storage, read_write> outputValues: array<u32>;

@compute @workgroup_size(64, 1, 1)
fn csMain(@builtin(global_invocation_id) id: vec3u,
          @builtin(num_workgroups) groups: vec3u) {
    let rowLength = groups.x * 64u;
    let index = id.x + id.y * rowLength + id.z * rowLength * groups.y;
    if (index >= arrayLength(&inputValues) || index >= arrayLength(&outputValues)) {
        return;
    }
    outputValues[index] = inputValues[index] * 3u + 7u;
}
