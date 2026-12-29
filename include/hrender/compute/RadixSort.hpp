#pragma once

#include <hrender/compute/ExclusiveScan.hpp>

namespace hrender::compute {

inline constexpr uint32_t radixSortInvalid = 16u;
inline constexpr uint32_t radixRecordBytes = 16;

// Stable lexicographic u32 sort of 16-byte records: primary key, secondary key, two payload words.
// The GPU status supplies the active prefix length; sorting never reads it on the host.
class RadixSortPlan {
public:
    ~RadixSortPlan();
    Result<void> record(rhi::CommandEncoder& encoder) const;
    const rhi::Buffer& sorted() const noexcept;
    const rhi::Buffer& status() const noexcept;
    uint32_t digitPasses() const noexcept;
    uint64_t allocatedBufferBytes() const noexcept;

private:
    struct State;
    explicit RadixSortPlan(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
    friend class GpuRadixSort;
};

class GpuRadixSort {
public:
    ~GpuRadixSort();
    static Result<std::unique_ptr<GpuRadixSort>> create(rhi::Device& device);
    // Bits above primaryBits must be zero for all primary keys.
    Result<std::unique_ptr<RadixSortPlan>> prepare(const rhi::Buffer& input, const rhi::Buffer& inputStatus,
        uint32_t capacity, uint32_t primaryBits = 32) const;

private:
    struct State;
    explicit GpuRadixSort(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace hrender::compute
