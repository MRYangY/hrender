#pragma once

namespace hrender {

struct Version {
    int major;
    int minor;
    int patch;

    constexpr bool operator==(const Version&) const = default;
};

// Returns the version of the engine library linked by the caller.
[[nodiscard]] Version version() noexcept;

} // namespace hrender
