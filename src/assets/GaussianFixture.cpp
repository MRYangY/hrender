#include <hrender/assets/GaussianFixture.hpp>

namespace hrender::assets {

Result<GaussianFixture> makeGaussianFixture() {
    using namespace math;
    GaussianFixture fixture;
    fixture.camera.farPlane = 30.0f;
    const auto roll = [](float degrees) { return glm::angleAxis(glm::radians(degrees), Vec3(0, 0, 1)); };

    auto asset = fixture.scene.addGaussianAsset({
        {{-0.40f, 0.28f, 0.00f}, {0.36f, 0.13f, 0.18f}, roll(38), {0.98f, 0.18f, 0.07f}, 0.88f},
        {{ 0.03f, 0.55f,-0.10f}, {0.23f, 0.13f, 0.12f}, roll(-25), {1.0f, 0.62f, 0.08f}, 0.82f},
        {{ 0.38f, 0.12f,-0.30f}, {0.33f, 0.16f, 0.22f}, roll(65), {0.05f, 0.69f, 0.91f}, 0.83f},
        {{-0.24f,-0.28f,-0.06f}, {0.33f, 0.15f, 0.15f}, roll(-30), {0.24f, 0.32f, 0.95f}, 0.86f},
        {{ 0.24f,-0.38f,-0.15f}, {0.21f, 0.28f, 0.13f}, roll(20), {0.70f, 0.11f, 0.83f}, 0.79f},
        {{ 0.00f, 0.00f,-0.10f}, {0.26f, 0.25f, 0.18f}, roll(0), {0.12f, 0.89f, 0.46f}, 0.80f},
    });
    if (!asset) return asset.error();
    if (auto added = fixture.scene.addGaussianInstance({asset.value(), {{-0.60f, 0.02f, -4.0f}, roll(0), Vec3(1)}}); !added)
        return added.error();
    if (auto added = fixture.scene.addGaussianInstance({asset.value(), {{0.70f, 0.17f, -5.0f},
            roll(-24) * glm::angleAxis(glm::radians(18.0f), Vec3(0, 1, 0)), {0.9f, 1.15f, 0.85f}}}); !added)
        return added.error();

    auto edges = fixture.scene.addGaussianAsset({
        {{-2.65f, -0.70f, -4.0f}, {0.35f, 0.25f, 0.20f}, roll(15), {0.15f, 0.70f, 0.94f}, 0.75f},
        {{-20.0f, 0.0f, -4.0f}, Vec3(0.1f), roll(0), Vec3(1), 1.0f},
        {{0.0f, 0.0f, 1.0f}, Vec3(0.1f), roll(0), Vec3(1), 1.0f},
        {{0.0f, 0.0f, -0.02f}, Vec3(0.1f), roll(0), Vec3(1), 1.0f},
        {{0.0f, 0.0f, -40.0f}, Vec3(0.1f), roll(0), Vec3(1), 1.0f},
        {{0.0f, 0.0f, -3.0f}, Vec3(0.2f), roll(0), Vec3(1), 0.0f},
    });
    if (!edges) return edges.error();
    if (auto added = fixture.scene.addGaussianInstance({edges.value(), {}}); !added) return added.error();
    return fixture;
}

} // namespace hrender::assets
