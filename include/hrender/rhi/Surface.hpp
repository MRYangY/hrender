#pragma once

#include <hrender/rhi/Device.hpp>

namespace hrender::rhi {

class Surface {
public:
    virtual ~Surface() = default;
    virtual Extent2D extent() const noexcept = 0;
    virtual TextureFormat format() const noexcept = 0;
    virtual Result<void> resize(Extent2D extent) = 0;
    virtual Result<std::unique_ptr<Texture>> acquire() = 0;
    // Present the acquired frame after its commands have been submitted.
    virtual Result<void> present() = 0;
    // End an acquired frame after a recording failure. Queued work is not cancelled.
    virtual Result<void> discard() = 0;
};

} // namespace hrender::rhi
