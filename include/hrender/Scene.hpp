#pragma once

#include <hrender/math/Math.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace hrender {

// Local coordinates and standard deviations, linear RGB and opacity in [0, 1].
struct Gaussian {
    math::Vec3 position{0.0f};
    math::Vec3 scale{1.0f};
    math::Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    math::Vec3 color{1.0f};
    float opacity = 1.0f;
};

struct Transform {
    math::Vec3 translation{0.0f};
    math::Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    math::Vec3 scale{1.0f};
};

struct GaussianAssetId { uint32_t value; };
struct GaussianInstance { GaussianAssetId asset; Transform transform{}; };

struct WorldGaussian {
    math::Vec3 position;
    math::Mat3 covariance;
    math::Vec3 color;
    float opacity;
};

[[nodiscard]] bool validWorldGaussian(const WorldGaussian& gaussian) noexcept;

struct SceneSnapshot {
    // Stable Gaussian ID = index in this sequence (instance insertion order, then asset order).
    std::vector<WorldGaussian> gaussians;
};

class Scene {
public:
    Result<GaussianAssetId> addGaussianAsset(std::vector<Gaussian> gaussians);
    Result<void> addGaussianInstance(GaussianInstance instance);
    Result<SceneSnapshot> snapshot() const;

private:
    std::vector<std::vector<Gaussian>> assets_;
    std::vector<GaussianInstance> instances_;
};

} // namespace hrender
