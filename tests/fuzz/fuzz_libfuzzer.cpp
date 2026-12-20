// Optional libFuzzer entry point. Build with clang and -fsanitize=fuzzer,address,undefined:
//   clang++ -std=c++20 -DRHI_ENABLE_PERF_MARKERS=1 -Isrc -Itests/fuzz \
//       tests/fuzz/fuzz_engine.cpp tests/fuzz/fuzz_libfuzzer.cpp \
//       build/linux/x86_64/release/librookie_rhi.so \
//       -Wl,-rpath,$PWD/build/linux/x86_64/release \
//       -fsanitize=fuzzer,address,undefined -o rhi_fuzzer
// The xmake target `rookie_rhi_fuzzletest` is the deterministic standalone runner for GCC.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "fuzz_engine.h"
#include "rhi_c.h"

namespace {

rhi_fuzz::FuzzSession& persistent_session() {
    static rhi_fuzz::FuzzSession session(RHI_DEVICE_VALIDATION | RHI_DEVICE_PERF_MARKERS);
    return session;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    rhi_fuzz::FuzzSession& session = persistent_session();
    if (!session.ok()) {
        return 0;
    }
    rhi_fuzz::FuzzConfig config;
    config.max_steps = 2048;
    const rhi_fuzz::FuzzResult result = session.run_bytes(data, size, config);
    if (result.failures > 0) {
        std::fprintf(stderr, "rhi fuzz invariant failure: %s\n", result.first_failure.c_str());
        std::abort();
    }
    return 0;
}
