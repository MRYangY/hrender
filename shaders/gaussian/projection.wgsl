@group(0) @binding(0) var<storage, read> gaussians: array<GpuGaussian>;
@group(0) @binding(1) var<storage, read> camera: GpuCamera;
@group(0) @binding(2) var<storage, read> params: GpuRenderParams;
@group(0) @binding(3) var<storage, read_write> projected: array<GpuProjectedGaussian>;
@group(0) @binding(4) var<storage, read_write> scanStatus: GpuScanStatus;

@compute @workgroup_size(128)
fn csMain(@builtin(workgroup_id) group: vec3u, @builtin(num_workgroups) groups: vec3u,
          @builtin(local_invocation_index) lane: u32) {
    let id = preprocessIndex(group, groups, lane, params.limits.y);
    if (id >= params.limits.y) { return; }
    projected[id] = GpuProjectedGaussian(vec4f(0.0), vec4f(0.0), vec4f(0.0), vec4u(0u), vec4u(0u, 0u, id, 0u));
    let gaussian = gaussians[id];
    if (gaussian.positionOpacity.w == 0.0) { return; }

    let position = (camera.view * vec4f(gaussian.positionOpacity.xyz, 1.0)).xyz;
    if (!finite3(position)) {
        atomicOr(&scanStatus.flags, PREPROCESS_PROJECTION_INVALID);
        return;
    }
    let depth = -position.z;
    if (depth < camera.clipping.x || depth > camera.clipping.y) { return; }

    let focal = camera.intrinsics.xy;
    let center = camera.intrinsics.zw + vec2f(focal.x * position.x / depth, -focal.y * position.y / depth);
    let c0 = gaussian.covariance0;
    let c1 = gaussian.covariance1;
    let worldCovariance = mat3x3f(vec3f(c0.x, c0.y, c0.z), vec3f(c0.y, c1.x, c1.y), vec3f(c0.z, c1.y, c1.z));
    let rotation = mat3x3f(camera.view[0].xyz, camera.view[1].xyz, camera.view[2].xyz);
    let covariance = rotation * worldCovariance * transpose(rotation);
    let jx = vec3f(focal.x / depth, 0.0, (focal.x * position.x / depth) / depth);
    let jy = vec3f(0.0, -focal.y / depth, (-focal.y * position.y / depth) / depth);
    let xx = dot(jx, covariance * jx) + params.thresholds.y;
    let xy = dot(jx, covariance * jy);
    let yy = dot(jy, covariance * jy) + params.thresholds.y;
    let determinant = fma(xx, yy, -xy * xy);
    if (!finiteF32(center.x) || !finiteF32(center.y) || !finite3(vec3f(xx, xy, yy)) ||
        !finiteF32(determinant) || xx <= 0.0 || yy <= 0.0 || determinant <= 0.0) {
        atomicOr(&scanStatus.flags, PREPROCESS_PROJECTION_INVALID);
        return;
    }

    let radius = params.thresholds.x * sqrt(vec2f(xx, yy));
    if (!finiteF32(radius.x) || !finiteF32(radius.y)) {
        atomicOr(&scanStatus.flags, PREPROCESS_PROJECTION_INVALID);
        return;
    }
    let lower = center - radius;
    let upper = center + radius;
    if (!finiteF32(lower.x) || !finiteF32(lower.y) || !finiteF32(upper.x) || !finiteF32(upper.y)) {
        atomicOr(&scanStatus.flags, PREPROCESS_PROJECTION_INVALID);
        return;
    }
    let viewport = vec2f(params.grid.xy);
    let minimum = vec2u(clamp(floor(lower), vec2f(0.0), viewport));
    let maximum = vec2u(clamp(ceil(upper), vec2f(0.0), viewport));
    if (any(minimum >= maximum)) { return; }

    let conic = vec3f(yy, -xy, xx) / determinant;
    if (!finite3(conic) || conic.x <= 0.0 || conic.z <= 0.0 || abs(conic.y) / sqrt(conic.x) / sqrt(conic.z) >= 1.0) {
        atomicOr(&scanStatus.flags, PREPROCESS_PROJECTION_INVALID);
        return;
    }
    projected[id] = GpuProjectedGaussian(vec4f(center, depth, gaussian.positionOpacity.w), vec4f(conic, 0.0),
        gaussian.color, vec4u(minimum, maximum), vec4u(1u, bitcast<u32>(depth), id, 0u));
}
