#pragma once

#include <hrender/renderer/gaussian/Reference.hpp>

#include <algorithm>
#include <cmath>

namespace hrender::samples {

// Convert linear colors to display sRGB only at the output boundary.
inline std::vector<uint8_t> toSrgbRgb8(const gaussian::ReferenceImage& image) {
    const auto channel = [](float linear) {
        const double value = std::clamp(double(linear), 0.0, 1.0);
        const double srgb = value <= 0.0031308 ? 12.92 * value : 1.055 * std::pow(value, 1.0 / 2.4) - 0.055;
        return static_cast<uint8_t>(std::lround(srgb * 255.0));
    };
    std::vector<uint8_t> rgb;
    rgb.reserve(image.pixels.size() * 3);
    for (const auto& pixel : image.pixels) {
        rgb.push_back(channel(pixel.linearColor.x));
        rgb.push_back(channel(pixel.linearColor.y));
        rgb.push_back(channel(pixel.linearColor.z));
    }
    return rgb;
}

inline uint32_t imageChecksum(std::span<const uint8_t> bytes) noexcept {
    uint32_t hash = 2166136261u;
    for (const uint8_t byte : bytes) hash = (hash ^ byte) * 16777619u;
    return hash;
}

} // namespace hrender::samples
