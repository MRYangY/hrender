#include <hrender/Camera.hpp>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

#include <cmath>
#include <numbers>

namespace hrender {

Result<CameraMatrices> makeCameraMatrices(const Camera& camera, Extent2D extent) {
    if (!extent.width || !extent.height || !math::finite(camera.position) || !std::isfinite(camera.verticalFovRadians) ||
        camera.verticalFovRadians <= 0.0f || camera.verticalFovRadians >= std::numbers::pi_v<float> ||
        !std::isfinite(camera.nearPlane) || !std::isfinite(camera.farPlane) ||
        camera.nearPlane <= 0.0f || camera.farPlane <= camera.nearPlane)
        return Error{ErrorCode::InvalidArgument, "Invalid camera or viewport"};
    auto orientation = math::normalizedRotation(camera.orientation);
    if (!orientation) return orientation.error();

    const glm::dquat rotation = glm::normalize(glm::dquat(orientation.value()));
    const glm::dmat4 view = glm::mat4_cast(glm::conjugate(rotation)) *
        glm::translate(glm::dmat4(1.0), -glm::dvec3(camera.position));
    const double aspect = double(extent.width) / extent.height;
    const double fov = camera.verticalFovRadians;
    const double focal = (0.5 * extent.height) / std::tan(0.5 * fov);
    const auto projection = glm::perspectiveRH_ZO(fov, aspect, double(camera.nearPlane), double(camera.farPlane));
    CameraMatrices result{math::Mat4(view), math::Mat4(projection),
        math::Vec4(float(focal), float(focal), float(0.5 * extent.width), float(0.5 * extent.height)),
        camera.nearPlane, camera.farPlane, extent};
    if (!math::finite(result.view) || !math::finite(result.projection) || !math::finite(result.intrinsics) || result.intrinsics.x <= 0.0f)
        return Error{ErrorCode::InvalidArgument, "Camera projection cannot be represented"};
    return result;
}

} // namespace hrender
