#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "rhi_c.h"

namespace rhi_fuzz {

struct FuzzConfig {
    uint32_t max_steps{1200};
    uint32_t max_failures{4};
};

struct FuzzResult {
    uint32_t steps{0};
    uint32_t failures{0};
    bool skipped{false};
    std::string first_failure{};
};

// Owns a device for a group of fuzz runs so fuzzing does not pay device creation cost per input.
// Opaque handles returned by the API are tokens owned by this device; each run cleans up all
// objects it tracked.
class FuzzSession {
public:
    explicit FuzzSession(uint32_t flags = RHI_DEVICE_VALIDATION | RHI_DEVICE_PERF_MARKERS);
    ~FuzzSession();

    FuzzSession(const FuzzSession&) = delete;
    FuzzSession& operator=(const FuzzSession&) = delete;

    [[nodiscard]] bool ok() const noexcept { return device_ != nullptr; }
    [[nodiscard]] const std::string& error() const noexcept { return error_; }
    [[nodiscard]] rhi_device_t device() const noexcept { return device_; }

    // Consumes exactly the provided byte stream (stops when the input is exhausted).
    FuzzResult run_bytes(const uint8_t* data, size_t size, FuzzConfig config = {});
    // Drives the same state machine from a deterministic PRNG stream.
    FuzzResult run_seed(uint64_t seed, FuzzConfig config = {});

private:
    rhi_device_t device_{nullptr};
    std::string error_{};
};

}  // namespace rhi_fuzz
