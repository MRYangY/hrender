#pragma once

#include <hrender/Camera.hpp>
#include <hrender/Scene.hpp>

namespace hrender::assets {

struct GaussianFixture {
    Scene scene;
    Camera camera;
    Extent2D extent{320, 240};
    math::Vec3 background{0.015f, 0.025f, 0.045f};
};

// Procedural, reproducible input including anisotropic and overlapping splats, a clipped footprint and culled entries.
Result<GaussianFixture> makeGaussianFixture();

} // namespace hrender::assets
