#pragma once

#include <hrender/core/Result.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace hrender::math {

using Vec2 = glm::vec2;
using Vec3 = glm::vec3;
using Vec4 = glm::vec4;
using Mat3 = glm::mat3;
using Mat4 = glm::mat4;
using Quat = glm::quat;

[[nodiscard]] bool finite(Vec2 value) noexcept;
[[nodiscard]] bool finite(Vec3 value) noexcept;
[[nodiscard]] bool finite(Vec4 value) noexcept;
[[nodiscard]] bool finite(const Mat3& value) noexcept;
[[nodiscard]] bool finite(const Mat4& value) noexcept;
[[nodiscard]] bool linearColor(Vec3 value) noexcept;
[[nodiscard]] bool positiveDefiniteCovariance(const Mat3& value) noexcept;
Result<Quat> normalizedRotation(Quat value);

} // namespace hrender::math
