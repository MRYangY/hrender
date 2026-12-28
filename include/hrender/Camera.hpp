#pragma once

#include <hrender/core/Types.hpp>
#include <hrender/math/Math.hpp>

namespace hrender {

// Right-handed world, +Y up, camera local -Z forward. Quaternion is local-to-world.
struct Camera {
    math::Vec3 position{0.0f};
    math::Quat orientation{1.0f, 0.0f, 0.0f, 0.0f};
    float verticalFovRadians = glm::radians(50.0f);
    float nearPlane = 0.1f;
    float farPlane = 100.0f;
};

struct CameraMatrices {
    math::Mat4 view{1.0f};
    math::Mat4 projection{1.0f};
    math::Vec4 intrinsics{0.0f}; // fx, fy, cx, cy in pixels
    float nearPlane = 0.0f;
    float farPlane = 0.0f;
    Extent2D extent{};
};

Result<CameraMatrices> makeCameraMatrices(const Camera& camera, Extent2D extent);

} // namespace hrender
