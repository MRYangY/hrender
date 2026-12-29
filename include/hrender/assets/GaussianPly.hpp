#pragma once

#include <hrender/Scene.hpp>

namespace hrender::assets {

struct GaussianPly {
    SceneSnapshot scene;
    math::Vec3 minimum;
    math::Vec3 maximum;
};

// Imports the float vertex layouts emitted by Graphdeco and Scaniverse.
Result<GaussianPly> loadGaussianPly(std::span<const std::byte> bytes,
    uint32_t maxGaussians = 1'000'000, uint64_t maxShBytes = 128ull * 1024 * 1024);

} // namespace hrender::assets
