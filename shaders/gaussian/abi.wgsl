// HRender Gaussian Shader ABI v1. Keep in sync with ShaderAbi.hpp.
struct GpuGaussian {
    positionOpacity: vec4f,
    covariance0: vec4f,
    covariance1: vec4f,
    color: vec4f,
}

struct GpuCamera {
    view: mat4x4f,
    projection: mat4x4f,
    intrinsics: vec4f,
    clipping: vec4f,
    viewport: vec4u,
}

struct GpuRenderParams {
    grid: vec4u,
    limits: vec4u,
    thresholds: vec4f,
    background: vec4f,
}

struct GpuProjectedGaussian {
    centerDepthOpacity: vec4f,
    conic: vec4f,
    color: vec4f,
    bounds: vec4u,
    metadata: vec4u,
}

struct GpuTileReference { keys: vec4u, }
struct GpuTileRange { range: vec2u, }
