#include <hrender/core/Version.hpp>

namespace hrender {

Version version() noexcept {
    return {
        HRENDER_VERSION_MAJOR,
        HRENDER_VERSION_MINOR,
        HRENDER_VERSION_PATCH,
    };
}

} // namespace hrender
