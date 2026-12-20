#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "rhi_c.h"

namespace rookie::rhi {

struct HlslCompileRequest {
    std::string source;
    std::string entry_point;
    std::string profile;
    std::string compile_flags;
};

struct HlslCompileEnvironment {
    uint32_t abi_major = 0;
    uint32_t abi_minor = 0;
    uint32_t backend = 0;
    uint32_t api_version = 0;
    uint32_t driver_version = 0;
    uint32_t vendor_id = 0;
    uint32_t device_id = 0;
    std::string compiler_version;
    std::string driver_name;
    std::string driver_info;
    std::string device_name;
};

struct CompiledShader {
    std::vector<uint32_t> spirv;
    bool cache_hit = false;
    std::string cache_key;
    std::string cache_path;
};

std::string Sha256Hex(const void* data, size_t size);
std::string Sha256Hex(const std::string& data);

// Cache key material covers RHI ABI, backend API version, driver/device details,
// DXC version, entry/profile/compile flags, and the full HLSL source content.
std::string BuildHlslCacheKey(const HlslCompileRequest& request,
                              const HlslCompileEnvironment& env);

bool DefaultHlslEntryForStage(uint32_t stage, const char** out_entry, const char** out_profile);

// Compiles one HLSL entry point from a source file path using the device's cache
// environment. On success `out` owns the SPIR-V words and cache metadata. On failure
// `error` contains the diagnostics and a matching rhi_status_t is returned.
rhi_status_t CompileHlslFromFile(rhi_device* device, const char* shader_path, uint32_t stage,
                                 const char* entry_point, CompiledShader* out,
                                 std::string* error);

}  // namespace rookie::rhi
