@group(0) @binding(0) var<storage, read> gaussians: array<GpuGaussian>;
@group(0) @binding(1) var<storage, read> cameras: array<GpuCamera>;
@group(0) @binding(2) var<storage, read> parameters: array<GpuRenderParams>;
@group(0) @binding(3) var<storage, read> projected: array<GpuProjectedGaussian>;
@group(0) @binding(4) var<storage, read> references: array<GpuTileReference>;
@group(0) @binding(5) var<storage, read> ranges: array<GpuTileRange>;
@group(0) @binding(6) var<storage, read_write> output: array<u32>;

fn put4u(offset: u32, value: vec4u) {
    output[offset] = value.x;
    output[offset + 1u] = value.y;
    output[offset + 2u] = value.z;
    output[offset + 3u] = value.w;
}

fn put4f(offset: u32, value: vec4f) { put4u(offset, bitcast<vec4u>(value)); }

// Read all named fields and both records of each array. Output words preserve their bit patterns.
@compute @workgroup_size(1)
fn csMain() {
    for (var i = 0u; i < 2u; i += 1u) {
        let g = gaussians[i];
        let gOffset = i * 16u;
        put4f(gOffset, g.positionOpacity);
        put4f(gOffset + 4u, g.covariance0);
        put4f(gOffset + 8u, g.covariance1);
        put4f(gOffset + 12u, g.color);

        let c = cameras[i];
        let cOffset = 32u + i * 44u;
        for (var column = 0u; column < 4u; column += 1u) {
            put4f(cOffset + column * 4u, c.view[column]);
            put4f(cOffset + 16u + column * 4u, c.projection[column]);
        }
        put4f(cOffset + 32u, c.intrinsics);
        put4f(cOffset + 36u, c.clipping);
        put4u(cOffset + 40u, c.viewport);

        let p = parameters[i];
        let pOffset = 120u + i * 16u;
        put4u(pOffset, p.grid);
        put4u(pOffset + 4u, p.limits);
        put4f(pOffset + 8u, p.thresholds);
        put4f(pOffset + 12u, p.background);

        let pg = projected[i];
        let pgOffset = 152u + i * 20u;
        put4f(pgOffset, pg.centerDepthOpacity);
        put4f(pgOffset + 4u, pg.conic);
        put4f(pgOffset + 8u, pg.color);
        put4u(pgOffset + 12u, pg.bounds);
        put4u(pgOffset + 16u, pg.metadata);
        put4u(192u + i * 4u, references[i].keys);
        output[200u + i * 2u] = ranges[i].range.x;
        output[201u + i * 2u] = ranges[i].range.y;
    }
}
