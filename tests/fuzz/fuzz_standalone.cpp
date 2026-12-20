#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "fuzz_engine.h"
#include "rhi_c.h"

namespace {

uint64_t hash_bytes(const std::vector<uint8_t>& data, const std::string& name) {
    uint64_t hash = 0xCBF29CE484222325ull;
    for (uint8_t byte : data) {
        hash ^= byte;
        hash *= 0x100000001B3ull;
    }
    for (char c : name) {
        hash ^= static_cast<uint8_t>(c);
        hash *= 0x100000001B3ull;
    }
    return hash;
}

bool read_file(const char* path, std::vector<uint8_t>* out) {
    std::FILE* file = std::fopen(path, "rb");
    if (file == nullptr) {
        std::fprintf(stderr, "failed to open %s\n", path);
        return false;
    }
    std::fseek(file, 0, SEEK_END);
    const long length = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (length < 0) {
        std::fclose(file);
        return false;
    }
    out->resize(static_cast<size_t>(length));
    const size_t read = length > 0 ? std::fread(out->data(), 1, out->size(), file) : 0;
    std::fclose(file);
    return read == out->size();
}

}  // namespace

int main(int argc, char** argv) {
    uint64_t seeds = 8;
    uint64_t first_seed = 1;
    uint32_t steps = 1500;
    std::vector<const char*> files;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--seeds") == 0 && i + 1 < argc) {
            seeds = std::strtoull(argv[++i], nullptr, 10);
        } else if (std::strcmp(argv[i], "--first-seed") == 0 && i + 1 < argc) {
            first_seed = std::strtoull(argv[++i], nullptr, 10);
        } else if (std::strcmp(argv[i], "--steps") == 0 && i + 1 < argc) {
            steps = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else {
            files.push_back(argv[i]);
        }
    }

    rhi_fuzz::FuzzSession session(RHI_DEVICE_VALIDATION | RHI_DEVICE_PERF_MARKERS);
    if (!session.ok()) {
        std::fprintf(stderr, "SKIP: Vulkan device unavailable: %s\n", session.error().c_str());
        return 77;
    }

    uint32_t failures = 0;
    uint64_t total_steps = 0;
    rhi_fuzz::FuzzConfig config;
    config.max_steps = steps;
    if (!files.empty()) {
        for (const char* path : files) {
            std::vector<uint8_t> data;
            if (!read_file(path, &data)) {
                return 1;
            }
            rhi_fuzz::FuzzConfig file_config = config;
            file_config.max_steps = steps * 4;
            const rhi_fuzz::FuzzResult result =
                session.run_bytes(data.empty() ? nullptr : data.data(), data.size(), file_config);
            total_steps += result.steps;
            if (result.failures > 0) {
                ++failures;
                std::fprintf(stderr, "FAIL %s (bytes=%zu): %s\n", path, data.size(),
                             result.first_failure.c_str());
            }
        }
    }

    for (uint64_t i = 0; i < seeds; ++i) {
        const uint64_t seed = first_seed + i;
        const rhi_fuzz::FuzzResult result = session.run_seed(seed, config);
        total_steps += result.steps;
        if (result.failures > 0) {
            ++failures;
            std::fprintf(stderr, "FAIL seed=%llu: %s\n",
                         static_cast<unsigned long long>(seed), result.first_failure.c_str());
        }
    }

    // Byte-stream mode: hash-derived deterministic corpus, matching libFuzzer-style inputs.
    if (seeds > 0) {
        uint64_t state = first_seed ^ 0xA5A5A5A55A5A5A5Aull;
        for (uint32_t i = 0; i < 32; ++i) {
            const size_t size = static_cast<size_t>((state >> 32) % 2048u) + 1u;
            std::vector<uint8_t> bytes(size);
            for (size_t j = 0; j < size; ++j) {
                state = state * 6364136223846793005ull + 1442695040888963407ull;
                bytes[j] = static_cast<uint8_t>(state >> 56);
            }
            const uint64_t hash = hash_bytes(bytes, std::to_string(i));
            (void)hash;
            rhi_fuzz::FuzzConfig bytes_config = config;
            bytes_config.max_steps = 1024;
            const rhi_fuzz::FuzzResult result =
                session.run_bytes(bytes.data(), bytes.size(), bytes_config);
            total_steps += result.steps;
            if (result.failures > 0) {
                ++failures;
                std::fprintf(stderr, "FAIL byte-stream=%u: %s\n", i,
                             result.first_failure.c_str());
            }
        }
    }

    std::printf("fuzzletest: %llu sequences, %llu steps, %u failures\n",
                static_cast<unsigned long long>(seeds + files.size() + (seeds > 0 ? 32 : 0)),
                static_cast<unsigned long long>(total_steps), failures);
    return failures == 0 ? 0 : 1;
}
