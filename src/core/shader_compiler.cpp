#include "shader_compiler.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <dxcapi.h>
#else
#include <dxc/dxcapi.h>
#endif

#include "fs/file.h"
#include "fs/path.h"

#include "core_internal.h"

namespace rookie::rhi {
namespace {

constexpr uint64_t kMaxShaderSourceBytes = 16ull * 1024ull * 1024ull;
constexpr uint32_t kSpirvMagic = 0x07230203u;
constexpr const char* kCacheMagic = "RRHI_HLSL_CACHE_V2";
// DXC register classes are shifted into disjoint SPIR-V binding ranges used by the RHI
// non-bindless descriptor model:
//   b (uniform buffers): [96, 128)
//   t (sampled images / readonly buffers): [0, 32)
//   u (storage images / read-write buffers): [32, 64)
//   s (samplers): [64, 96)
constexpr const char* kDefaultCompileFlags =
    "-spirv -fspv-target-env=vulkan1.3 -O3 "
    "-fvk-b-shift 96 0 -fvk-t-shift 0 0 -fvk-u-shift 32 0 -fvk-s-shift 64 0 "
    "-fvk-b-shift 96 1 -fvk-t-shift 0 1 -fvk-u-shift 32 1 -fvk-s-shift 64 1 "
    "-fvk-b-shift 96 2 -fvk-t-shift 0 2 -fvk-u-shift 32 2 -fvk-s-shift 64 2";

#ifndef RHI_DXC_PACKAGE_VERSION
#define RHI_DXC_PACKAGE_VERSION "unknown"
#endif

// ---------------------------------------------------------------------------
// Small SHA-256 implementation (cache key, source and SPIR-V validation).
// ---------------------------------------------------------------------------

constexpr uint32_t kSha256K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
    0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
    0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
    0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

uint32_t rotate_right(uint32_t value, uint32_t bits) {
    return (value >> bits) | (value << (32u - bits));
}

class Sha256 {
public:
    void update(const uint8_t* data, size_t size) {
        total_bits_ += static_cast<uint64_t>(size) * 8u;
        while (size > 0) {
            const size_t take = std::min(size, sizeof(buffer_) - buffer_size_);
            std::memcpy(buffer_ + buffer_size_, data, take);
            buffer_size_ += take;
            data += take;
            size -= take;
            if (buffer_size_ == sizeof(buffer_)) {
                transform(buffer_);
                buffer_size_ = 0;
            }
        }
    }

    std::string finish_hex() {
        const uint64_t bit_length = total_bits_;
        buffer_[buffer_size_++] = 0x80u;
        if (buffer_size_ > 56) {
            while (buffer_size_ < 64) {
                buffer_[buffer_size_++] = 0;
            }
            transform(buffer_);
            buffer_size_ = 0;
        }
        while (buffer_size_ < 56) {
            buffer_[buffer_size_++] = 0;
        }
        for (int i = 7; i >= 0; --i) {
            buffer_[buffer_size_++] = static_cast<uint8_t>((bit_length >> (i * 8)) & 0xFFu);
        }
        transform(buffer_);
        std::string hex;
        hex.reserve(64);
        for (uint32_t word : state_) {
            char part[9] = {};
            std::snprintf(part, sizeof(part), "%08x", word);
            hex += part;
        }
        return hex;
    }

private:
    void transform(const uint8_t block[64]) {
        uint32_t w[64] = {};
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
                   (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
                   static_cast<uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotate_right(w[i - 15], 7) ^ rotate_right(w[i - 15], 18) ^
                                (w[i - 15] >> 3);
            const uint32_t s1 = rotate_right(w[i - 2], 17) ^ rotate_right(w[i - 2], 19) ^
                                (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = state_[0];
        uint32_t b = state_[1];
        uint32_t c = state_[2];
        uint32_t d = state_[3];
        uint32_t e = state_[4];
        uint32_t f = state_[5];
        uint32_t g = state_[6];
        uint32_t h = state_[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t s1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t temp1 = h + s1 + ch + kSha256K[i] + w[i];
            const uint32_t s0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = s0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    uint32_t state_[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                          0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    uint8_t buffer_[64] = {};
    size_t buffer_size_ = 0;
    uint64_t total_bits_ = 0;
};

// ---------------------------------------------------------------------------
// Minimal COM pointer helpers for the DXC C++ interfaces.
// ---------------------------------------------------------------------------

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) { other.ptr_ = nullptr; }
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    T* get() const { return ptr_; }
    T* operator->() const { return ptr_; }
    explicit operator bool() const { return ptr_ != nullptr; }

    void reset() {
        if (ptr_ != nullptr) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

    void attach(T* ptr) {
        reset();
        ptr_ = ptr;
    }

private:
    T* ptr_ = nullptr;
};

std::wstring widen_ascii(const std::string& text) {
    std::wstring out;
    out.reserve(text.size());
    for (char ch : text) {
        out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

std::string default_cache_dir() {
    const char* override_dir = std::getenv("RHI_SHADER_CACHE_DIR");
    if (override_dir != nullptr && override_dir[0] != '\0') {
        return base::normalize_path(override_dir);
    }
    const char* xdg_cache = std::getenv("XDG_CACHE_HOME");
    if (xdg_cache != nullptr && xdg_cache[0] != '\0') {
        return base::join_path(base::join_path(xdg_cache, "rookie_rhi"), "shaders");
    }
    const char* home = std::getenv("HOME");
    if (home != nullptr && home[0] != '\0') {
        return base::join_path(base::join_path(base::join_path(home, ".cache"), "rookie_rhi"),
                               "shaders");
    }
    const auto cwd = base::current_directory();
    if (cwd.ok()) {
        return base::join_path(cwd.value().string(), ".rookie_rhi_shader_cache");
    }
    return ".rookie_rhi_shader_cache";
}

bool read_file(const std::string& path, std::string* out, std::string* error) {
    const auto file_size = base::file_size_of(std::filesystem::path(path));
    if (!file_size.ok() || file_size.value() == 0 ||
        file_size.value() > kMaxShaderSourceBytes) {
        if (error != nullptr) {
            *error = "shader source is not a readable regular file, or is empty/too large: " +
                     path;
        }
        return false;
    }
    auto content = base::read_file(std::filesystem::path(path));
    if (!content.ok()) {
        if (error != nullptr) {
            *error = content.status().message();
        }
        return false;
    }
    if (content.value().size() > kMaxShaderSourceBytes) {
        if (error != nullptr) {
            *error = "shader source is too large: " + path;
        }
        return false;
    }
    *out = std::move(content.value());
    return true;
}

void append_key_field(std::string* material, const char* name, const std::string& value) {
    *material += name;
    *material += '=';
    *material += std::to_string(value.size());
    *material += ':';
    *material += value;
    *material += '\n';
}

std::string compiler_version_string(IDxcCompiler3* compiler) {
    IDxcVersionInfo* version_raw = nullptr;
    HRESULT hr = compiler->QueryInterface(IID_PPV_ARGS(&version_raw));
    if (FAILED(hr) || version_raw == nullptr) {
        return "dxc-unknown";
    }
    ComPtr<IDxcVersionInfo> version;
    version.attach(version_raw);
    UINT32 major = 0;
    UINT32 minor = 0;
    UINT32 flags = 0;
    if (FAILED(version->GetVersion(&major, &minor))) {
        return "dxc-unknown";
    }
    (void)version->GetFlags(&flags);
    return "dxc-" + std::to_string(major) + "." + std::to_string(minor) + "." +
           std::to_string(flags) + "+pkg-" + RHI_DXC_PACKAGE_VERSION;
}

bool create_dxc_objects(ComPtr<IDxcUtils>* utils_out, ComPtr<IDxcCompiler3>* compiler_out,
                        std::string* error) {
    IDxcUtils* utils_raw = nullptr;
    HRESULT hr = DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&utils_raw));
    if (FAILED(hr) || utils_raw == nullptr) {
        if (error != nullptr) {
            *error = "DxcCreateInstance(IDxcUtils) failed";
        }
        return false;
    }
    ComPtr<IDxcUtils> utils;
    utils.attach(utils_raw);

    IDxcCompiler3* compiler_raw = nullptr;
    hr = DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&compiler_raw));
    if (FAILED(hr) || compiler_raw == nullptr) {
        if (error != nullptr) {
            *error = "DxcCreateInstance(IDxcCompiler3) failed";
        }
        return false;
    }
    ComPtr<IDxcCompiler3> compiler;
    compiler.attach(compiler_raw);
    *utils_out = std::move(utils);
    *compiler_out = std::move(compiler);
    return true;
}

bool cache_lookup(const std::string& cache_path, const std::string& expected_key,
                  const std::string& source_sha256, std::vector<uint8_t>* spirv_bytes) {
    std::string file_bytes;
    std::string ignored;
    if (!read_file(cache_path, &file_bytes, &ignored)) {
        return false;
    }
    const size_t header_end = file_bytes.find("\n\n");
    if (header_end == std::string::npos) {
        return false;
    }
    std::map<std::string, std::string> fields;
    size_t line_start = 0;
    size_t line_no = 0;
    while (line_start < header_end) {
        size_t line_end = file_bytes.find('\n', line_start);
        if (line_end == std::string::npos || line_end > header_end) {
            line_end = header_end;
        }
        const std::string line = file_bytes.substr(line_start, line_end - line_start);
        if (line_no == 0) {
            if (line != kCacheMagic) {
                return false;
            }
        } else {
            const size_t eq = line.find('=');
            if (eq == std::string::npos) {
                return false;
            }
            fields[line.substr(0, eq)] = line.substr(eq + 1);
        }
        ++line_no;
        line_start = line_end + 1;
    }
    const auto key_it = fields.find("key");
    const auto source_it = fields.find("source_sha256");
    const auto spirv_hash_it = fields.find("spirv_sha256");
    const auto spirv_size_it = fields.find("spirv_size");
    if (key_it == fields.end() || source_it == fields.end() ||
        spirv_hash_it == fields.end() || spirv_size_it == fields.end()) {
        return false;
    }
    if (key_it->second != expected_key || source_it->second != source_sha256) {
        return false;
    }
    const size_t payload_offset = header_end + 2;
    const size_t payload_size = file_bytes.size() - payload_offset;
    if (std::to_string(payload_size) != spirv_size_it->second || payload_size == 0 ||
        (payload_size % 4) != 0) {
        return false;
    }
    const uint8_t* payload =
        reinterpret_cast<const uint8_t*>(file_bytes.data() + payload_offset);
    const std::string payload_hash = Sha256Hex(payload, payload_size);
    if (payload_hash != spirv_hash_it->second) {
        return false;
    }
    uint32_t magic = 0;
    std::memcpy(&magic, payload, sizeof(magic));
    if (magic != kSpirvMagic) {
        return false;
    }
    spirv_bytes->assign(payload, payload + payload_size);
    return true;
}

bool cache_store(const std::string& cache_path, const std::string& key,
                 const std::string& source_sha256, const std::string& compiler_version,
                 const HlslCompileEnvironment& env, const HlslCompileRequest& request,
                 const std::vector<uint8_t>& spirv_bytes) {
    const std::string parent = base::parent_path(cache_path);
    if (!parent.empty() && !base::ensure_directory(parent).ok()) {
        return false;
    }
    std::string header;
    header += kCacheMagic;
    header += '\n';
    header += "key=" + key + "\n";
    header += "source_sha256=" + source_sha256 + "\n";
    header += "spirv_sha256=" + Sha256Hex(spirv_bytes.data(), spirv_bytes.size()) + "\n";
    header += "spirv_size=" + std::to_string(spirv_bytes.size()) + "\n";
    header += "compiler=" + compiler_version + "\n";
    header += "abi=" + std::to_string(env.abi_major) + "." + std::to_string(env.abi_minor) + "\n";
    header += "backend=" + std::to_string(env.backend) + "\n";
    header += "api_version=" + std::to_string(env.api_version) + "\n";
    header += "driver_version=" + std::to_string(env.driver_version) + "\n";
    header += "vendor_id=" + std::to_string(env.vendor_id) + "\n";
    header += "device_id=" + std::to_string(env.device_id) + "\n";
    header += "driver_name=" + env.driver_name + "\n";
    header += "driver_info=" + env.driver_info + "\n";
    header += "device_name=" + env.device_name + "\n";
    header += "entry=" + request.entry_point + "\n";
    header += "profile=" + request.profile + "\n";
    header += "flags=" + request.compile_flags + "\n";
    header += '\n';

    static std::atomic<uint64_t> temp_counter{0};
    const std::string temp_path =
        cache_path + ".tmp." + std::to_string(temp_counter.fetch_add(1));
    std::string content = std::move(header);
    content.append(reinterpret_cast<const char*>(spirv_bytes.data()), spirv_bytes.size());
    if (!base::write_file(temp_path, content).ok()) {
        return false;
    }
    if (!base::rename_path(temp_path, cache_path).ok()) {
        (void)base::remove_file(cache_path);
        if (!base::rename_path(temp_path, cache_path).ok()) {
            (void)base::remove_file(temp_path);
            return false;
        }
    }
    return true;
}

bool compile_hlsl_entry(IDxcCompiler3* compiler, const HlslCompileRequest& request,
                        const HlslCompileEnvironment& env, const std::string& cache_dir,
                        const std::string& source_sha256, CompiledShader* out,
                        std::string* error) {
    const std::string key = BuildHlslCacheKey(request, env);
    const std::string cache_path = base::join_path(cache_dir, key + ".spv");
    out->cache_key = key;
    out->cache_path = cache_path;
    out->cache_hit = false;
    out->spirv.clear();

    std::vector<uint8_t> cached_bytes;
    if (cache_lookup(out->cache_path, key, source_sha256, &cached_bytes)) {
        out->spirv.resize(cached_bytes.size() / sizeof(uint32_t));
        std::memcpy(out->spirv.data(), cached_bytes.data(), cached_bytes.size());
        out->cache_hit = true;
        return true;
    }

    std::vector<std::wstring> args;
    std::istringstream flag_stream(request.compile_flags);
    std::string flag;
    while (flag_stream >> flag) {
        args.push_back(widen_ascii(flag));
    }
    args.push_back(L"-T");
    args.push_back(widen_ascii(request.profile));
    args.push_back(L"-E");
    args.push_back(widen_ascii(request.entry_point));
    std::vector<LPCWSTR> arg_ptrs;
    arg_ptrs.reserve(args.size());
    for (const std::wstring& arg : args) {
        arg_ptrs.push_back(arg.c_str());
    }

    DxcBuffer source_buffer{};
    source_buffer.Ptr = request.source.data();
    source_buffer.Size = request.source.size();
    source_buffer.Encoding = DXC_CP_UTF8;
    IDxcResult* result_raw = nullptr;
    const HRESULT compile_hr = compiler->Compile(
        &source_buffer, arg_ptrs.data(), static_cast<UINT32>(arg_ptrs.size()), nullptr,
        IID_PPV_ARGS(&result_raw));
    if (FAILED(compile_hr) || result_raw == nullptr) {
        if (error != nullptr) {
            *error = "IDxcCompiler3::Compile failed for entry " + request.entry_point;
        }
        return false;
    }
    ComPtr<IDxcResult> result;
    result.attach(result_raw);

    HRESULT status = S_OK;
    if (FAILED(result->GetStatus(&status)) || FAILED(status)) {
        std::string diagnostics;
        IDxcBlobUtf8* errors_raw = nullptr;
        if (SUCCEEDED(result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors_raw), nullptr)) &&
            errors_raw != nullptr) {
            ComPtr<IDxcBlobUtf8> errors;
            errors.attach(errors_raw);
            const char* text = errors->GetStringPointer();
            const size_t length = errors->GetStringLength();
            if (text != nullptr) {
                diagnostics.assign(text, length);
            }
        }
        if (error != nullptr) {
            *error = "DXC compile failed for entry " + request.entry_point;
            if (!diagnostics.empty()) {
                *error += ": " + diagnostics;
            }
        }
        return false;
    }

    IDxcBlob* object_raw = nullptr;
    if (FAILED(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&object_raw), nullptr)) ||
        object_raw == nullptr) {
        if (error != nullptr) {
            *error = "DXC produced no SPIR-V object for entry " + request.entry_point;
        }
        return false;
    }
    ComPtr<IDxcBlob> object;
    object.attach(object_raw);
    const size_t object_size = object->GetBufferSize();
    const void* object_data = object->GetBufferPointer();
    if (object_size == 0 || (object_size % 4) != 0 || object_data == nullptr) {
        if (error != nullptr) {
            *error = "DXC SPIR-V object has an invalid size for entry " + request.entry_point;
        }
        return false;
    }
    uint32_t magic = 0;
    std::memcpy(&magic, object_data, sizeof(magic));
    if (magic != kSpirvMagic) {
        if (error != nullptr) {
            *error = "DXC output is not SPIR-V for entry " + request.entry_point;
        }
        return false;
    }

    std::vector<uint8_t> bytes(object_size);
    std::memcpy(bytes.data(), object_data, object_size);
    out->spirv.resize(object_size / sizeof(uint32_t));
    std::memcpy(out->spirv.data(), bytes.data(), object_size);
    (void)cache_store(out->cache_path, key, source_sha256, env.compiler_version, env, request,
                      bytes);
    return true;
}

}  // namespace

std::string Sha256Hex(const void* data, size_t size) {
    Sha256 sha;
    if (data != nullptr && size > 0) {
        sha.update(static_cast<const uint8_t*>(data), size);
    }
    return sha.finish_hex();
}

std::string Sha256Hex(const std::string& data) {
    return Sha256Hex(data.data(), data.size());
}

std::string BuildHlslCacheKey(const HlslCompileRequest& request,
                              const HlslCompileEnvironment& env) {
    std::string material;
    append_key_field(&material, "format", "rookie_rhi_hlsl_cache_v1");
    append_key_field(&material, "abi", std::to_string(env.abi_major) + "." +
                                            std::to_string(env.abi_minor));
    append_key_field(&material, "backend", std::to_string(env.backend));
    append_key_field(&material, "api_version", std::to_string(env.api_version));
    append_key_field(&material, "driver_version", std::to_string(env.driver_version));
    append_key_field(&material, "vendor_id", std::to_string(env.vendor_id));
    append_key_field(&material, "device_id", std::to_string(env.device_id));
    append_key_field(&material, "compiler_version", env.compiler_version);
    append_key_field(&material, "driver_name", env.driver_name);
    append_key_field(&material, "driver_info", env.driver_info);
    append_key_field(&material, "device_name", env.device_name);
    append_key_field(&material, "entry_point", request.entry_point);
    append_key_field(&material, "profile", request.profile);
    append_key_field(&material, "compile_flags", request.compile_flags);
    append_key_field(&material, "source_sha256", Sha256Hex(request.source));
    return Sha256Hex(material.data(), material.size());
}

bool DefaultHlslEntryForStage(uint32_t stage, const char** out_entry, const char** out_profile) {
    if (out_entry == nullptr || out_profile == nullptr) {
        return false;
    }
    switch (stage) {
        case RHI_SHADER_STAGE_VERTEX:
            *out_entry = RHI_SHADER_DEFAULT_VERTEX_ENTRY;
            *out_profile = "vs_6_0";
            return true;
        case RHI_SHADER_STAGE_FRAGMENT:
            *out_entry = RHI_SHADER_DEFAULT_FRAGMENT_ENTRY;
            *out_profile = "ps_6_0";
            return true;
        case RHI_SHADER_STAGE_COMPUTE:
            *out_entry = RHI_SHADER_DEFAULT_COMPUTE_ENTRY;
            *out_profile = "cs_6_0";
            return true;
        default:
            return false;
    }
}

rhi_status_t CompileHlslFromFile(rhi_device* device, const char* shader_path, uint32_t stage,
                                 const char* entry_point, CompiledShader* out,
                                 std::string* error) {
    if (out == nullptr) {
        if (error != nullptr) {
            *error = "compiled shader output is null";
        }
        return RHI_ERR_INVALID_ARGUMENT;
    }
    *out = CompiledShader{};
    if (error != nullptr) {
        error->clear();
    }
    if (!device_alive(device) || device->impl == nullptr) {
        if (error != nullptr) {
            *error = "device is null or destroyed";
        }
        return RHI_ERR_INVALID_ARGUMENT;
    }
    if (device->backend != RHI_BACKEND_VULKAN && device->backend != RHI_BACKEND_GL) {
        if (error != nullptr) {
            *error = "runtime HLSL compilation is only supported on Vulkan/GL backends";
        }
        return RHI_ERR_UNSUPPORTED;
    }
    if (shader_path == nullptr || shader_path[0] == '\0') {
        if (error != nullptr) {
            *error = "shader_path is null or empty";
        }
        return RHI_ERR_INVALID_ARGUMENT;
    }
    const char* default_entry = nullptr;
    const char* profile = nullptr;
    if (!DefaultHlslEntryForStage(stage, &default_entry, &profile)) {
        if (error != nullptr) {
            *error = "shader stage must be exactly one of vertex/fragment/compute";
        }
        return RHI_ERR_INVALID_ARGUMENT;
    }
    if (entry_point != nullptr && entry_point[0] == '\0') {
        if (error != nullptr) {
            *error = "shader entry_point is empty";
        }
        return RHI_ERR_INVALID_ARGUMENT;
    }
    const std::string effective_entry = entry_point != nullptr ? entry_point : default_entry;

    std::string source;
    if (!read_file(shader_path, &source, error)) {
        return RHI_ERR_IO_ERROR;
    }

    ComPtr<IDxcUtils> utils;
    ComPtr<IDxcCompiler3> compiler;
    if (!create_dxc_objects(&utils, &compiler, error)) {
        return RHI_ERR_BACKEND;
    }
    const std::string compiler_version = compiler_version_string(compiler.get());

    const BackendDeviceInfo backend_info = device->impl->info();
    HlslCompileEnvironment env{};
    env.abi_major = RHI_ABI_VERSION_MAJOR;
    env.abi_minor = RHI_ABI_VERSION_MINOR;
    env.backend = device->backend;
    env.api_version = backend_info.api_version;
    env.driver_version = backend_info.driver_version;
    env.vendor_id = backend_info.vendor_id;
    env.device_id = backend_info.device_id;
    env.compiler_version = compiler_version;
    env.driver_name = backend_info.driver_name;
    env.driver_info = backend_info.driver_info;
    env.device_name = device->name;

    const std::string cache_dir = default_cache_dir();
    const std::string source_sha256 = Sha256Hex(source);

    HlslCompileRequest request{};
    request.source = std::move(source);
    request.entry_point = effective_entry;
    request.profile = profile;
    request.compile_flags = kDefaultCompileFlags;

    CompiledShader compiled;
    if (!compile_hlsl_entry(compiler.get(), request, env, cache_dir, source_sha256, &compiled,
                            error)) {
        return RHI_ERR_VALIDATION;
    }
    *out = std::move(compiled);
    return RHI_OK;
}

}  // namespace rookie::rhi
