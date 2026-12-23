#include <hrender/core/Version.hpp>

#include <iostream>

int main() {
    constexpr hrender::Version expected{
        HRENDER_EXPECTED_VERSION_MAJOR,
        HRENDER_EXPECTED_VERSION_MINOR,
        HRENDER_EXPECTED_VERSION_PATCH,
    };
    static_assert(hrender::Version{1, 2, 3} == hrender::Version{1, 2, 3});
    static_assert(hrender::Version{1, 2, 3} != hrender::Version{1, 2, 4});

    const auto actual = hrender::version();
    if (actual != expected) {
        std::cerr << "Unexpected linked HRender version: "
                  << actual.major << '.' << actual.minor << '.' << actual.patch
                  << '\n';
        return 1;
    }

    return 0;
}
