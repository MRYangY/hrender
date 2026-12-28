#pragma once

#include <hrender/rhi/Device.hpp>

#include <memory>

namespace hrender::compute {

inline constexpr uint32_t scanWorkgroupSize = 128;
inline constexpr uint32_t scanCapacityExceeded = 1u;

// GPU layout: flags (atomic OR), saturated total, two reserved u32 words.
// The caller initializes/reset the status buffer. Scan preserves existing flags.
struct alignas(16) GpuScanStatus {
    uint32_t flags = 0;
    uint32_t total = 0;
    uint32_t reserved0 = 0;
    uint32_t reserved1 = 0;
};
static_assert(sizeof(GpuScanStatus) == 16 && alignof(GpuScanStatus) == 16);
static_assert(offsetof(GpuScanStatus, flags) == 0 && offsetof(GpuScanStatus, total) == 4);

class ExclusiveScanPlan {
public:
    ~ExclusiveScanPlan();
    Result<void> record(rhi::CommandEncoder& encoder) const;
    uint32_t levels() const noexcept;
    uint64_t allocatedBufferBytes() const noexcept;

private:
    struct State;
    explicit ExclusiveScanPlan(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
    friend class GpuExclusiveScan;
};

class GpuExclusiveScan {
public:
    ~GpuExclusiveScan();
    static Result<std::unique_ptr<GpuExclusiveScan>> create(rhi::Device& device);

    // Counts contains count u32 elements (a dummy word for count == 0).
    // Offsets contains count+1 u32 elements. The status allocation is at least 16 bytes.
    // All resources belong to the same device and support Storage usage.
    Result<std::unique_ptr<ExclusiveScanPlan>> prepare(const rhi::Buffer& counts, const rhi::Buffer& offsets,
        const rhi::Buffer& status, uint32_t count, uint32_t capacity) const;

private:
    struct State;
    explicit GpuExclusiveScan(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace hrender::compute
