#include <hrender/assets/GaussianFixture.hpp>
#include <hrender/renderer/gaussian/Reference.hpp>
#include "../common/ReferenceImage.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>

namespace {

bool writePpm(const char* path, hrender::Extent2D extent, std::span<const uint8_t> rgb) {
    std::ofstream file(path, std::ios::binary);
    if (!file) return false;
    file << "P6\n" << extent.width << ' ' << extent.height << "\n255\n";
    file.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    return bool(file);
}

} // namespace

int main(int argc, char** argv) {
    using namespace hrender;
    using namespace hrender::gaussian;
    auto fixture = assets::makeGaussianFixture();
    if (!fixture) { std::cerr << fixture.error().message << '\n'; return 1; }
    auto snapshot = fixture.value().scene.snapshot();
    if (!snapshot) { std::cerr << snapshot.error().message << '\n'; return 1; }
    ReferenceSettings settings;
    settings.extent = fixture.value().extent;
    settings.background = fixture.value().background;
    auto frame = renderReference(snapshot.value(), fixture.value().camera, settings);
    if (!frame) { std::cerr << frame.error().message << '\n'; return 1; }
    const auto& result = frame.value();
    const auto rgb = samples::toSrgbRgb8(result.image);
    const char* output = argc > 1 ? argv[1] : "gaussian-reference.ppm";
    if (!writePpm(output, result.image.extent, rgb)) { std::cerr << "Unable to write CPU reference PPM\n"; return 1; }
    const auto visible = std::ranges::count_if(result.projected, [](const auto& projected) { return projected.visible; });
    std::cout << "{\"mode\":\"CPU Reference\",\"width\":" << settings.extent.width << ",\"height\":" << settings.extent.height
              << ",\"gaussians\":" << result.projected.size() << ",\"visible\":" << visible
              << ",\"references\":" << result.sorted.size() << ",\"tiles\":" << result.ranges.size()
              << ",\"imageChecksum\":" << samples::imageChecksum(rgb) << "}\n";
    return 0;
}
