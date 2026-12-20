#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "core/shader_compiler.h"
#include "rhi_c.h"

namespace {

std::string last_error_message() {
    char buf[512] = {};
    rhi_get_last_error(buf, sizeof(buf));
    return std::string(buf);
}

class EnvVarGuard {
public:
    explicit EnvVarGuard(const char* name) : name_(name) {
        const char* current = std::getenv(name_.c_str());
        if (current != nullptr) {
            had_value_ = true;
            old_value_ = current;
        }
    }

    ~EnvVarGuard() {
        if (had_value_) {
            set_env(old_value_);
        } else {
            unset_env();
        }
    }

    void set(const std::string& value) { set_env(value); }

private:
    void set_env(const std::string& value) {
#if defined(_WIN32)
        _putenv_s(name_.c_str(), value.c_str());
#else
        setenv(name_.c_str(), value.c_str(), 1);
#endif
    }

    void unset_env() {
#if defined(_WIN32)
        _putenv_s(name_.c_str(), "");
#else
        unsetenv(name_.c_str());
#endif
    }

    std::string name_;
    bool had_value_ = false;
    std::string old_value_;
};

std::vector<std::filesystem::path> cache_files(const std::filesystem::path& dir) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        return files;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".spv") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

TEST(ShaderCache, Sha256KnownVectors) {
    EXPECT_EQ(rookie::rhi::Sha256Hex(std::string()),
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT_EQ(rookie::rhi::Sha256Hex(std::string("abc")),
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST(ShaderCache, CacheKeyCoversEnvironmentAndShaderContent) {
    using namespace rookie::rhi;

    HlslCompileRequest request{};
    request.source = "float4 PSMain() : SV_Target { return 0; }\n";
    request.entry_point = "PSMain";
    request.profile = "ps_6_0";
    request.compile_flags = "-spirv -O3";

    HlslCompileEnvironment env{};
    env.abi_major = RHI_ABI_VERSION_MAJOR;
    env.abi_minor = RHI_ABI_VERSION_MINOR;
    env.backend = RHI_BACKEND_VULKAN;
    env.api_version = 0x00403000u;
    env.driver_version = 595112070u;
    env.vendor_id = 0x10DEu;
    env.device_id = 0x2684u;
    env.compiler_version = "dxc 1.8.2405";
    env.driver_name = "NVIDIA";
    env.driver_info = "595.112.07";
    env.device_name = "NVIDIA GeForce RTX";

    const std::string base = BuildHlslCacheKey(request, env);
    EXPECT_EQ(base.size(), 64u);
    EXPECT_EQ(base, BuildHlslCacheKey(request, env));

    HlslCompileEnvironment changed = env;
    changed.driver_version += 1;
    EXPECT_NE(base, BuildHlslCacheKey(request, changed));

    changed = env;
    changed.api_version += 1;
    EXPECT_NE(base, BuildHlslCacheKey(request, changed));

    changed = env;
    changed.driver_info = "596.000.00";
    EXPECT_NE(base, BuildHlslCacheKey(request, changed));

    changed = env;
    changed.compiler_version = "dxc 1.8.2406";
    EXPECT_NE(base, BuildHlslCacheKey(request, changed));

    changed = env;
    changed.vendor_id += 1;
    EXPECT_NE(base, BuildHlslCacheKey(request, changed));

    changed = env;
    changed.device_id += 1;
    EXPECT_NE(base, BuildHlslCacheKey(request, changed));

    changed = env;
    changed.device_name = "Another GPU";
    EXPECT_NE(base, BuildHlslCacheKey(request, changed));

    HlslCompileRequest changed_request = request;
    changed_request.source += "// changed shader content\n";
    EXPECT_NE(base, BuildHlslCacheKey(changed_request, env));

    changed_request = request;
    changed_request.entry_point = "PSMain2";
    EXPECT_NE(base, BuildHlslCacheKey(changed_request, env));

    changed_request = request;
    changed_request.compile_flags += " -WX";
    EXPECT_NE(base, BuildHlslCacheKey(changed_request, env));
}

TEST(ShaderCache, CompileApiValidatesAndCachesHlslByPath) {
    namespace fs = std::filesystem;

    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path temp_root =
        fs::temp_directory_path() / ("rookie_rhi_shader_cache_" + std::to_string(nonce));
    const fs::path cache_dir = temp_root / "cache";
    fs::create_directories(cache_dir);
    EnvVarGuard cache_env("RHI_SHADER_CACHE_DIR");
    cache_env.set(cache_dir.string());

    rhi_device_desc_t device_desc{};
    device_desc.struct_size = sizeof(device_desc);
    device_desc.backend = RHI_BACKEND_VULKAN;
    device_desc.flags = RHI_DEVICE_VALIDATION;
    device_desc.adapter_index = 0;
    device_desc.app_name = "rookie_rhi_shader_cache_tests";
    rhi_device_t device = rhi_device_create(&device_desc);
    ASSERT_NE(device, nullptr) << last_error_message();

    EXPECT_EQ(rhi_shader_compile(nullptr, nullptr), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rhi_shader_compile(device, nullptr), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    rhi_shader_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.shader_path = "tests/shaders/pbr.hlsl";
    desc.stage = RHI_SHADER_STAGE_FRAGMENT;

    rhi_shader_desc_t bad = desc;
    bad.struct_size = sizeof(bad) - 1;
    EXPECT_EQ(rhi_shader_compile(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = desc;
    bad.shader_path = "";
    EXPECT_EQ(rhi_shader_compile(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = desc;
    bad.stage = 0;
    EXPECT_EQ(rhi_shader_compile(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = desc;
    bad.stage = RHI_SHADER_STAGE_VERTEX | RHI_SHADER_STAGE_FRAGMENT;
    EXPECT_EQ(rhi_shader_compile(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = desc;
    bad.entry_point = "";
    EXPECT_EQ(rhi_shader_compile(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_INVALID_ARGUMENT);

    bad = desc;
    bad.shader_path = "tests/shaders/missing.hlsl";
    EXPECT_EQ(rhi_shader_compile(device, &bad), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_IO_ERROR);
    EXPECT_FALSE(last_error_message().empty());

    // Default fragment entry point is PSMain; first call compiles and writes one cache file.
    desc.entry_point = nullptr;
    rhi_shader_t first = rhi_shader_compile(device, &desc);
    ASSERT_NE(first, nullptr) << last_error_message();
    EXPECT_EQ(rhi_shader_cache_hit(first), 0u);
    uint64_t first_size_bytes = 0;
    const uint32_t* first_spirv = rhi_shader_get_spirv(first, &first_size_bytes);
    ASSERT_NE(first_spirv, nullptr) << last_error_message();
    ASSERT_GE(first_size_bytes, 20u);
    EXPECT_EQ(first_size_bytes % 4u, 0u);
    EXPECT_EQ(first_spirv[0], 0x07230203u);

    std::vector<fs::path> files = cache_files(cache_dir);
    ASSERT_EQ(files.size(), 1u);
    const fs::path first_cache_path = files[0];
    rhi_device_info_t device_info{};
    device_info.struct_size = sizeof(device_info);
    ASSERT_EQ(rhi_device_get_info(device, &device_info), RHI_OK) << last_error_message();
    {
        std::ifstream cache_file(first_cache_path, std::ios::binary);
        ASSERT_TRUE(cache_file.good());
        const std::string header((std::istreambuf_iterator<char>(cache_file)),
                                 std::istreambuf_iterator<char>());
        EXPECT_NE(header.find("key="), std::string::npos);
        EXPECT_NE(header.find("source_sha256="), std::string::npos);
        EXPECT_NE(header.find("spirv_sha256="), std::string::npos);
        EXPECT_NE(header.find("compiler=dxc-"), std::string::npos);
        EXPECT_NE(header.find("api_version=" + std::to_string(device_info.api_version)),
                  std::string::npos);
        EXPECT_NE(header.find("driver_version=" + std::to_string(device_info.driver_version)),
                  std::string::npos);
        EXPECT_NE(header.find("driver_info=" + std::string(device_info.driver_info)),
                  std::string::npos);
        EXPECT_NE(header.find("entry=PSMain"), std::string::npos);
        EXPECT_NE(header.find("profile=ps_6_0"), std::string::npos);
    }

    rhi_shader_t second = rhi_shader_compile(device, &desc);
    ASSERT_NE(second, nullptr) << last_error_message();
    EXPECT_EQ(rhi_shader_cache_hit(second), 1u);
    uint64_t second_size_bytes = 0;
    const uint32_t* second_spirv = rhi_shader_get_spirv(second, &second_size_bytes);
    ASSERT_NE(second_spirv, nullptr);
    EXPECT_EQ(second_size_bytes, first_size_bytes);
    EXPECT_TRUE(std::equal(first_spirv, first_spirv + first_size_bytes / 4u, second_spirv));
    rhi_shader_destroy(second);

    // Corrupt cached payload: the next call must rebuild instead of loading it.
    {
        std::ofstream corrupt(first_cache_path, std::ios::binary | std::ios::trunc);
        corrupt << "not a valid cache entry";
    }
    rhi_shader_t repaired = rhi_shader_compile(device, &desc);
    ASSERT_NE(repaired, nullptr) << last_error_message();
    EXPECT_EQ(rhi_shader_cache_hit(repaired), 0u);
    uint64_t repaired_size_bytes = 0;
    const uint32_t* repaired_spirv = rhi_shader_get_spirv(repaired, &repaired_size_bytes);
    ASSERT_NE(repaired_spirv, nullptr);
    EXPECT_EQ(repaired_size_bytes, first_size_bytes);
    EXPECT_TRUE(std::equal(first_spirv, first_spirv + first_size_bytes / 4u, repaired_spirv));
    rhi_shader_destroy(repaired);

    // Changed shader content gets a new cache key/file and is compiled on miss.
    std::ifstream source_file("tests/shaders/pbr.hlsl", std::ios::binary);
    ASSERT_TRUE(source_file.good());
    std::string source((std::istreambuf_iterator<char>(source_file)),
                       std::istreambuf_iterator<char>());
    const fs::path changed_path = temp_root / "pbr_changed.hlsl";
    {
        std::ofstream changed_file(changed_path, std::ios::binary | std::ios::trunc);
        changed_file << source << "\n// changed shader content\n";
    }
    const std::string changed_path_string = changed_path.string();
    rhi_shader_desc_t changed_desc = desc;
    changed_desc.shader_path = changed_path_string.c_str();
    rhi_shader_t changed = rhi_shader_compile(device, &changed_desc);
    ASSERT_NE(changed, nullptr) << last_error_message();
    EXPECT_EQ(rhi_shader_cache_hit(changed), 0u);
    EXPECT_EQ(cache_files(cache_dir).size(), 2u);
    rhi_shader_destroy(changed);

    rhi_shader_destroy(first);
    EXPECT_EQ(rhi_shader_get_spirv(first, nullptr), nullptr);
    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_STALE_HANDLE);
    rhi_shader_destroy(nullptr);
    EXPECT_EQ(rhi_shader_get_spirv(nullptr, nullptr), nullptr);
    EXPECT_EQ(rhi_shader_cache_hit(nullptr), 0u);

    rhi_device_destroy(device);
    fs::remove_all(temp_root);
}

}  // namespace
