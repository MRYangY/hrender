#include <hrender/assets/GaussianPly.hpp>

#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <limits>
#include <sstream>
#include <string_view>
#include <unordered_map>

namespace hrender::assets {
namespace {

constexpr size_t maxHeaderBytes = 64 * 1024;
constexpr size_t maxProperties = 256;

float readFloat(std::span<const std::byte> bytes, size_t index) {
    const auto floatBytes = bytes.subspan(index * sizeof(float), sizeof(float));
    uint32_t bits = 0;
    for (unsigned i = 0; i < sizeof(float); ++i)
        bits |= std::to_integer<uint32_t>(floatBytes[i]) << (8 * i);
    return std::bit_cast<float>(bits);
}

Error invalid(std::string message) {
    return {ErrorCode::InvalidArgument, std::move(message)};
}

} // namespace

Result<GaussianPly> loadGaussianPly(std::span<const std::byte> bytes, uint32_t maxGaussians, uint64_t maxShBytes) {
    if (bytes.empty()) return invalid("Empty Gaussian PLY");
    std::string_view header(reinterpret_cast<const char*>(bytes.data()), std::min(bytes.size(), maxHeaderBytes));
    size_t offset = 0;
    auto nextLine = [&]() -> std::string_view {
        const auto end = header.find('\n', offset);
        if (end == std::string_view::npos) return {};
        auto line = header.substr(offset, end - offset);
        offset = end + 1;
        if (line.ends_with('\r')) line.remove_suffix(1);
        return line;
    };
    if (nextLine() != "ply") return invalid("Missing PLY signature");
    if (nextLine() != "format binary_little_endian 1.0")
        return Error{ErrorCode::Unsupported, "Expected binary little-endian PLY 1.0"};

    uint32_t count = 0;
    std::unordered_map<std::string, size_t> properties;
    for (auto line = nextLine(); line != "end_header"; line = nextLine()) {
        if (line.empty()) return invalid("Missing PLY header terminator");
        std::istringstream tokens{std::string(line)};
        std::string kind, type, name, extra;
        tokens >> kind;
        if (kind == "comment" || kind == "obj_info") continue;
        tokens >> type >> name;
        if (kind == "element" && count == 0 && type == "vertex" && !(tokens >> extra)) {
            const auto parsed = std::from_chars(name.data(), name.data() + name.size(), count);
            if (parsed.ec != std::errc{} || parsed.ptr != name.data() + name.size() || count == 0)
                return invalid("Invalid PLY vertex count");
            if (count > maxGaussians)
                return Error{ErrorCode::CapacityExceeded, "PLY vertex count exceeds the Gaussian limit"};
            continue;
        }
        if (kind != "property" || count == 0 || (type != "float" && type != "float32"))
            return Error{ErrorCode::Unsupported, "Expected one PLY vertex element with float32 properties"};
        if (name.empty() || (tokens >> extra) || properties.size() == maxProperties ||
            !properties.emplace(name, properties.size()).second)
            return invalid("Invalid or duplicate PLY vertex property");
    }
    const std::array<const char*, 14> required{"x", "y", "z", "scale_0", "scale_1", "scale_2",
        "rot_0", "rot_1", "rot_2", "rot_3", "opacity", "f_dc_0", "f_dc_1", "f_dc_2"};
    std::array<size_t, required.size()> indices{};
    for (size_t i = 0; i < required.size(); ++i) {
        const auto found = properties.find(required[i]);
        if (found == properties.end()) return invalid(std::string("Missing PLY property ") + required[i]);
        indices[i] = found->second;
    }
    size_t higher = 0;
    for (const auto& [name, index] : properties)
        if (name.starts_with("f_rest_")) ++higher;
    if (higher != 0 && higher != 9 && higher != 24 && higher != 45)
        return Error{ErrorCode::Unsupported, "PLY spherical harmonics must have degree 0 through 3"};
    std::array<size_t, 45> shIndices{};
    for (size_t i = 0; i < higher; ++i) {
        const auto found = properties.find("f_rest_" + std::to_string(i));
        if (found == properties.end()) return invalid("Noncontiguous PLY spherical harmonics");
        shIndices[i] = found->second;
    }
    const size_t recordBytes = properties.size() * sizeof(float);
    if (uint64_t(count) * recordBytes != bytes.size() - offset)
        return invalid("PLY vertex payload length does not match the header");
    const auto stride = static_cast<uint32_t>(higher + 3);
    if (uint64_t(count) * stride * sizeof(float) > maxShBytes)
        return Error{ErrorCode::CapacityExceeded, "PLY spherical harmonics exceed the storage buffer limit"};

    GaussianPly asset{};
    asset.scene.shStride = stride;
    asset.scene.gaussians.reserve(count);
    asset.scene.sh.reserve(size_t(count) * stride);
    asset.minimum = math::Vec3(std::numeric_limits<float>::infinity());
    asset.maximum = -asset.minimum;
    for (uint32_t i = 0; i < count; ++i) {
        const auto record = bytes.subspan(offset + size_t(i) * recordBytes, recordBytes);
        const auto read = [&](size_t field) { return readFloat(record, indices[field]); };
        const math::Vec3 position(read(0), read(1), read(2));
        const glm::dvec3 scale(std::exp(double(read(3))), std::exp(double(read(4))), std::exp(double(read(5))));
        const auto rotation = math::normalizedRotation(math::Quat(read(6), read(7), read(8), read(9)));
        const float opacity = read(10);
        // A saturated Scaniverse alpha may have an infinite logit. Its sigmoid is exactly 0 or 1.
        if (!rotation || std::isnan(opacity)) return invalid("Invalid PLY rotation or opacity at vertex " + std::to_string(i));
        glm::dmat3 basis = glm::mat3_cast(glm::normalize(glm::dquat(rotation.value())));
        for (int axis = 0; axis < 3; ++axis) basis[axis] *= scale[axis];
        const WorldGaussian gaussian{position, math::Mat3(basis * glm::transpose(basis)), math::Vec3(0.0f),
            float(1.0 / (1.0 + std::exp(-double(opacity))))};
        if (!validWorldGaussian(gaussian)) return invalid("Invalid PLY position or covariance at vertex " + std::to_string(i));
        asset.minimum = glm::min(asset.minimum, position);
        asset.maximum = glm::max(asset.maximum, position);
        asset.scene.gaussians.push_back(gaussian);
        const size_t channelTerms = higher / 3;
        for (size_t channel = 0; channel < 3; ++channel) {
            const float dc = read(11 + channel);
            if (!std::isfinite(dc)) return invalid("Invalid PLY spherical harmonic coefficient");
            asset.scene.sh.push_back(dc);
            for (size_t term = 0; term < channelTerms; ++term) {
                const float coefficient = readFloat(record, shIndices[channel * channelTerms + term]);
                if (!std::isfinite(coefficient)) return invalid("Invalid PLY spherical harmonic coefficient");
                asset.scene.sh.push_back(coefficient);
            }
        }
    }
    return asset;
}

} // namespace hrender::assets
