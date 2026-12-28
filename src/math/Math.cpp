#include <hrender/math/Math.hpp>

#include <cmath>

namespace hrender::math {

bool finite(Vec2 value) noexcept { return std::isfinite(value.x) && std::isfinite(value.y); }
bool finite(Vec3 value) noexcept { return finite(Vec2(value)) && std::isfinite(value.z); }
bool finite(Vec4 value) noexcept { return finite(Vec3(value)) && std::isfinite(value.w); }
bool finite(const Mat3& value) noexcept { return finite(value[0]) && finite(value[1]) && finite(value[2]); }
bool finite(const Mat4& value) noexcept { return finite(value[0]) && finite(value[1]) && finite(value[2]) && finite(value[3]); }

bool linearColor(Vec3 value) noexcept {
    return finite(value) && glm::all(glm::greaterThanEqual(value, Vec3(0.0f))) &&
        glm::all(glm::lessThanEqual(value, Vec3(1.0f)));
}

bool positiveDefiniteCovariance(const Mat3& value) noexcept {
    if (!finite(value) || value[0][1] != value[1][0] || value[0][2] != value[2][0] || value[1][2] != value[2][1])
        return false;
    const double xx = value[0][0], xy = value[0][1], xz = value[0][2];
    const double yy = value[1][1], yz = value[1][2], zz = value[2][2];
    if (xx <= 0.0) return false;
    const double pivotY = yy - xy * xy / xx;
    if (pivotY <= 0.0) return false;
    const double cross = yz - xy * xz / xx;
    const double pivotZ = zz - xz * xz / xx - cross * cross / pivotY;
    return pivotZ > 0.0;
}

Result<Quat> normalizedRotation(Quat value) {
    if (!finite(Vec4(value.x, value.y, value.z, value.w)))
        return Error{ErrorCode::InvalidArgument, "Rotation must be finite"};
    const glm::dquat precise(value);
    const double length = glm::length(precise);
    if (length == 0.0 || !std::isfinite(length))
        return Error{ErrorCode::InvalidArgument, "Rotation quaternion must be nonzero"};
    return Quat(precise / length);
}

} // namespace hrender::math
