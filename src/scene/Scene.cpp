#include <hrender/Scene.hpp>

#include <cmath>
#include <limits>

namespace hrender {
namespace {

bool positiveScale(math::Vec3 value) {
    return math::finite(value) && glm::all(glm::greaterThan(value, math::Vec3(0.0f)));
}

glm::dmat3 scaleMatrix(math::Vec3 scale) {
    glm::dmat3 result(0.0);
    result[0][0] = scale.x;
    result[1][1] = scale.y;
    result[2][2] = scale.z;
    return result;
}

} // namespace

bool validWorldGaussian(const WorldGaussian& gaussian) noexcept {
    return math::finite(gaussian.position) && math::positiveDefiniteCovariance(gaussian.covariance) &&
        math::linearColor(gaussian.color) && std::isfinite(gaussian.opacity) && gaussian.opacity >= 0.0f && gaussian.opacity <= 1.0f;
}

Result<GaussianAssetId> Scene::addGaussianAsset(std::vector<Gaussian> gaussians) {
    if (assets_.size() >= std::numeric_limits<uint32_t>::max() || gaussians.size() > std::numeric_limits<uint32_t>::max())
        return Error{ErrorCode::CapacityExceeded, "Gaussian asset exceeds 32-bit capacity"};
    for (auto& gaussian : gaussians) {
        if (!math::finite(gaussian.position) || !positiveScale(gaussian.scale) || !math::linearColor(gaussian.color) ||
            !std::isfinite(gaussian.opacity) || gaussian.opacity < 0.0f || gaussian.opacity > 1.0f)
            return Error{ErrorCode::InvalidArgument, "Invalid Gaussian asset data"};
        auto normalized = math::normalizedRotation(gaussian.rotation);
        if (!normalized) return normalized.error();
        gaussian.rotation = normalized.value();
    }
    const GaussianAssetId id{static_cast<uint32_t>(assets_.size())};
    assets_.push_back(std::move(gaussians));
    return id;
}

Result<void> Scene::addGaussianInstance(GaussianInstance instance) {
    if (instance.asset.value >= assets_.size() || !math::finite(instance.transform.translation) ||
        !positiveScale(instance.transform.scale))
        return Error{ErrorCode::InvalidArgument, "Invalid Gaussian instance"};
    auto normalized = math::normalizedRotation(instance.transform.rotation);
    if (!normalized) return normalized.error();
    instance.transform.rotation = normalized.value();
    instances_.push_back(instance);
    return {};
}

Result<SceneSnapshot> Scene::snapshot() const {
    uint64_t count = 0;
    for (const auto& instance : instances_) {
        count += assets_[instance.asset.value].size();
        if (count > std::numeric_limits<uint32_t>::max())
            return Error{ErrorCode::CapacityExceeded, "Gaussian snapshot exceeds 32-bit capacity"};
    }
    SceneSnapshot result;
    if (count > result.gaussians.max_size()) return Error{ErrorCode::CapacityExceeded, "Gaussian snapshot is too large"};
    result.gaussians.reserve(static_cast<size_t>(count));
    for (const auto& instance : instances_) {
        const glm::dmat3 linear = glm::mat3_cast(glm::normalize(glm::dquat(instance.transform.rotation))) *
            scaleMatrix(instance.transform.scale);
        for (const auto& gaussian : assets_[instance.asset.value]) {
            const glm::dvec3 position = linear * glm::dvec3(gaussian.position) + glm::dvec3(instance.transform.translation);
            const glm::dmat3 basis = linear * glm::mat3_cast(glm::normalize(glm::dquat(gaussian.rotation))) * scaleMatrix(gaussian.scale);
            WorldGaussian world{math::Vec3(position), math::Mat3(basis * glm::transpose(basis)), gaussian.color, gaussian.opacity};
            if (!math::finite(world.position) || !math::positiveDefiniteCovariance(world.covariance))
                return Error{ErrorCode::InvalidArgument, "Transformed Gaussian cannot be represented as finite positive covariance"};
            result.gaussians.push_back(world);
        }
    }
    return result;
}

} // namespace hrender
