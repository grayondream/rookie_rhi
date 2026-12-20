#include "fuzz_engine.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

namespace rhi_fuzz {
namespace {

constexpr uint32_t kInvalidBindless = RHI_BINDLESS_HANDLE_INVALID;
constexpr uint32_t kNoFrame = 0xFFFFFFFFu;
constexpr uint32_t kNoIndex = 0xFFFFFFFFu;

bool is_known_status(int value) noexcept {
    return (value >= RHI_OK && value <= RHI_ERR_INTERNAL) ||
           (value >= RHI_ERR_OUT_OF_MEMORY && value <= RHI_ERR_BACKEND);
}

bool is_valid_resource_kind(uint32_t kind) noexcept {
    return kind <= RHI_RESOURCE_VIDEO_FRAME_PLANE;
}

const char* const kMarkerNames[] = {"fuzz", "pass", "", "scope/name", nullptr};

class Runner {
public:
    Runner(rhi_device_t device, const uint8_t* data, size_t size, uint64_t seed,
           bool memory_mode, FuzzConfig config)
        : device_(device), data_(data), size_(size), pos_(0), memory_mode_(memory_mode),
          rng_state_(seed * 0x9E3779B97F4A7C15ull + 0x123456789ABCDEFull), config_(config) {}

    FuzzResult run() {
        while (steps_ < config_.max_steps && !exhausted() && failures_ < config_.max_failures) {
            ++steps_;
            const uint8_t op = next_u8() % kOpCount;
            current_op_ = kOpNames[op];
            if (std::getenv("RHI_FUZZ_TRACE") != nullptr) {
                std::fprintf(stderr, "[fuzz] step=%u op=%s\n", steps_, current_op_);
            }
            dispatch(op);
        }
        cleanup();
        FuzzResult result;
        result.steps = steps_;
        result.failures = failures_;
        result.first_failure = first_failure_;
        return result;
    }

private:
    enum Op : uint8_t {
        kOpQueryCaps = 0,
        kOpLastError,
        kOpSubgroup,
        kOpCreateTexture,
        kOpCreateBuffer,
        kOpCreateSampler,
        kOpDestroyResource,
        kOpResourceInfo,
        kOpBufferMap,
        kOpBindless,
        kOpMemoryCreate,
        kOpMemoryDestroy,
        kOpAliasedTexture,
        kOpAliasedBuffer,
        kOpMakeAliasable,
        kOpMemoryRequirements,
        kOpTextureImport,
        kOpTextureExport,
        kOpVideoFrameImport,
        kOpVideoFrameOps,
        kOpTimelineCreate,
        kOpTimelineOps,
        kOpExternalTimelineImport,
        kOpTimelineExport,
        kOpQueueCreate,
        kOpQueueDestroy,
        kOpQueueGetId,
        kOpCmdCreate,
        kOpCmdDestroy,
        kOpCmdLifecycle,
        kOpCmdTimeline,
        kOpCmdBarrier,
        kOpCmdBindlessIndices,
        kOpCmdBindResource,
        kOpCmdIndirect,
        kOpCmdTimestamp,
        kOpCmdMarkers,
        kOpCmdPerf,
        kOpQueueSubmit,
        kOpQueueSubmitBatch,
        kOpQueueFrameStats,
        kOpQueryPoolCreate,
        kOpQueryPoolDestroy,
        kOpQueryPoolBegin,
        kOpQueryPoolResolve,
        kOpStructuredSubmit,
        kOpStructuredPerf,
        kOpCount
    };

    static constexpr const char* kOpNames[kOpCount] = {
        "query_caps",          "last_error",       "subgroup",
        "create_texture",      "create_buffer",    "create_sampler",
        "destroy_resource",    "resource_info",    "buffer_map",
        "bindless",            "memory_create",    "memory_destroy",
        "aliased_texture",     "aliased_buffer",   "make_aliasable",
        "memory_requirements", "texture_import",   "texture_export",
        "video_frame_import",  "video_frame_ops",  "timeline_create",
        "timeline_ops",        "external_timeline_import", "timeline_export",
        "queue_create",        "queue_destroy",    "queue_get_id",
        "cmd_create",          "cmd_destroy",      "cmd_lifecycle",
        "cmd_timeline",        "cmd_barrier",      "cmd_bindless_indices",
        "cmd_bind_resource",   "cmd_indirect",     "cmd_timestamp",
        "cmd_markers",         "cmd_perf",         "queue_submit",
        "queue_submit_batch",  "queue_frame_stats", "query_pool_create",
        "query_pool_destroy",  "query_pool_begin", "query_pool_resolve",
        "structured_submit",   "structured_perf",
    };

    template <typename T>
    struct HandlePool {
        std::vector<T> live{};
        std::vector<T> stale{};
    };

    uint8_t next_u8() {
        if (memory_mode_) {
            if (pos_ >= size_ || data_ == nullptr) {
                return 0;
            }
            return data_[pos_++];
        }
        uint64_t z = (rng_state_ += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return static_cast<uint8_t>(z >> 56);
    }

    uint32_t next_u32() {
        uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            value = (value << 8) | next_u8();
        }
        return value;
    }

    uint64_t next_u64() {
        uint64_t value = 0;
        for (int i = 0; i < 8; ++i) {
            value = (value << 8) | next_u8();
        }
        return value;
    }

    bool exhausted() const noexcept {
        return memory_mode_ && (data_ == nullptr || pos_ >= size_);
    }

    bool chance(int percent) { return static_cast<int>(next_u8() % 100u) < percent; }

    uint32_t range(uint32_t lo, uint32_t hi) {
        if (hi <= lo) {
            return lo;
        }
        return lo + (next_u32() % (hi - lo + 1u));
    }

    template <typename T>
    T pick(const std::vector<T>& values) {
        if (values.empty()) {
            return nullptr;
        }
        return values[next_u32() % values.size()];
    }

    template <typename T>
    static bool contains(const std::vector<T>& values, T needle) {
        return std::find(values.begin(), values.end(), needle) != values.end();
    }

    template <typename T>
    void add_live(HandlePool<T>& pool, T handle, std::vector<T>& cleanup) {
        if (handle == nullptr) {
            return;
        }
        pool.live.push_back(handle);
        cleanup.push_back(handle);
        all_live_.push_back(static_cast<void*>(handle));
    }

    template <typename T>
    void detach_live(HandlePool<T>& pool, T handle) {
        const auto it = std::find(pool.live.begin(), pool.live.end(), handle);
        if (it != pool.live.end()) {
            pool.live.erase(it);
        }
        const auto vit = std::find(all_live_.begin(), all_live_.end(),
                                   static_cast<void*>(handle));
        if (vit != all_live_.end()) {
            all_live_.erase(vit);
        }
    }

    template <typename T>
    void remember_stale(HandlePool<T>& pool, T handle) {
        if (handle == nullptr) {
            return;
        }
        pool.stale.push_back(handle);
        constexpr size_t kMaxStale = 96;
        if (pool.stale.size() > kMaxStale) {
            pool.stale.erase(pool.stale.begin());
        }
    }

    template <typename T>
    T pick_maybe(const HandlePool<T>& pool) {
        const uint32_t choice = range(0, 99);
        if (choice < 8u) {
            return nullptr;
        }
        if (choice < 72u) {
            return pick(pool.live);
        }
        if (choice < 88u) {
            const uint32_t stale_choice = range(0, 99);
            if (stale_choice < 75u) {
                return pick(pool.stale);
            }
            return pick_wrong_type<T>();
        }
        if (choice < 95u) {
            return pick_wrong_type<T>();
        }
        return pick(pool.live);
    }

    template <typename T>
    T pick_wrong_type() {
        for (int attempt = 0; attempt < 4; ++attempt) {
            const uint8_t category = next_u8() % 7u;
            void* candidate = nullptr;
            switch (category) {
                case 0:
                    if (!resources_.live.empty()) {
                        candidate = static_cast<void*>(pick(resources_.live));
                    }
                    break;
                case 1:
                    if (!memories_.live.empty()) {
                        candidate = static_cast<void*>(pick(memories_.live));
                    }
                    break;
                case 2:
                    if (!timelines_.live.empty()) {
                        candidate = static_cast<void*>(pick(timelines_.live));
                    }
                    break;
                case 3:
                    if (!queues_.live.empty()) {
                        candidate = static_cast<void*>(pick(queues_.live));
                    }
                    break;
                case 4:
                    if (!commands_.live.empty()) {
                        candidate = static_cast<void*>(pick(commands_.live));
                    }
                    break;
                case 5:
                    if (!pools_.live.empty()) {
                        candidate = static_cast<void*>(pick(pools_.live));
                    }
                    break;
                default:
                    if (!frames_.live.empty()) {
                        candidate = static_cast<void*>(pick(frames_.live));
                    }
                    break;
            }
            if (candidate == nullptr) {
                continue;
            }
            if constexpr (std::is_same_v<T, rhi_resource_t>) {
                if (category == 0) {
                    continue;
                }
            } else if constexpr (std::is_same_v<T, rhi_memory_t>) {
                if (category == 1) {
                    continue;
                }
            } else if constexpr (std::is_same_v<T, rhi_timeline_t>) {
                if (category == 2) {
                    continue;
                }
            } else if constexpr (std::is_same_v<T, rhi_queue_t>) {
                if (category == 3) {
                    continue;
                }
            } else if constexpr (std::is_same_v<T, rhi_cmd_t>) {
                if (category == 4) {
                    continue;
                }
            } else if constexpr (std::is_same_v<T, rhi_query_pool_t>) {
                if (category == 5) {
                    continue;
                }
            } else if constexpr (std::is_same_v<T, rhi_video_frame_t>) {
                if (category == 6) {
                    continue;
                }
            }
            return static_cast<T>(candidate);
        }
        return nullptr;
    }

    void fail(const std::string& message) {
        ++failures_;
        if (first_failure_.empty()) {
            first_failure_ = "step " + std::to_string(steps_) + " op " + current_op_ + ": " +
                             message;
        }
    }

    void check(bool condition, const char* message) {
        if (!condition) {
            fail(message);
        }
    }

    void check_status(rhi_status_t status, const char* context) {
        if (!is_known_status(static_cast<int>(status))) {
            fail(std::string(context) + ": unknown status " + std::to_string(status));
        }
    }

    void check_error_known(const char* context) {
        check_status(rhi_get_last_error(nullptr, 0), context);
    }

    rhi_status_t last_error_status() { return rhi_get_last_error(nullptr, 0); }

    rhi_status_t call_status(rhi_status_t status, const char* context) {
        check_status(status, context);
        return status;
    }

    // ---------------------------------------------------------------------
    // Descriptor generators (biased mostly-valid with occasional corruption)
    // ---------------------------------------------------------------------
    void maybe_corrupt_struct_size(uint32_t* field, uint32_t expected) {
        if (chance(12)) {
            switch (next_u8() % 4u) {
                case 0:
                    *field = 0;
                    break;
                case 1:
                    *field = expected > 0 ? expected - 1u : 0;
                    break;
                case 2:
                    *field = expected + 4u;
                    break;
                default:
                    *field = next_u32();
                    break;
            }
        } else {
            *field = expected;
        }
    }

    rhi_texture_desc_t random_texture_desc() {
        rhi_texture_desc_t desc{};
        maybe_corrupt_struct_size(&desc.struct_size, sizeof(desc));
        const uint32_t geometry = range(0, 99);
        if (geometry < 86u) {
            desc.width = range(1, 128);
            desc.height = range(1, 128);
        } else if (geometry < 90u) {
            desc.width = 0;
            desc.height = range(1, 64);
        } else if (geometry < 95u) {
            desc.width = range(32769, 40000);
            desc.height = range(1, 64);
        } else {
            desc.width = next_u32();
            desc.height = next_u32();
        }
        if (chance(86)) {
            desc.depth = 1;
        } else if (chance(50)) {
            desc.depth = 0;
        } else {
            desc.depth = range(1, 4);
        }
        if (chance(84)) {
            desc.mip_levels = 1;
        } else if (chance(50)) {
            desc.mip_levels = 0;
        } else {
            desc.mip_levels = range(1, 4);
        }
        if (chance(88)) {
            desc.array_layers = 1;
        } else if (chance(50)) {
            desc.array_layers = 0;
        } else {
            desc.array_layers = range(1, 4);
        }
        static constexpr uint32_t kSampleCounts[] = {1, 1, 1, 1, 1, 1, 2, 4, 8, 0, 3, 16};
        desc.sample_count = kSampleCounts[next_u8() % std::size(kSampleCounts)];
        if (chance(84)) {
            desc.format = range(RHI_FORMAT_R8_UNORM, RHI_FORMAT_D24_UNORM_S8_UINT);
        } else {
            static constexpr uint32_t kBadFormats[] = {
                RHI_FORMAT_UNKNOWN, RHI_FORMAT_NV12, RHI_FORMAT_P010, RHI_FORMAT_YUV420P, 21u,
                0xFFFFFFFFu};
            desc.format = kBadFormats[next_u8() % std::size(kBadFormats)];
        }
        if (chance(78)) {
            uint32_t usage = 0;
            for (uint32_t bit = 1; bit <= RHI_USAGE_HOST_MAPPED; bit <<= 1) {
                if (chance(24)) {
                    usage |= bit;
                }
            }
            if (usage == 0) {
                usage = RHI_USAGE_SAMPLED | RHI_USAGE_TRANSFER_DST;
            }
            desc.usage = usage;
        } else if (chance(50)) {
            desc.usage = 0;
        } else {
            desc.usage = next_u32();
        }
        if (chance(86)) {
            desc.flags = 0;
        } else if (chance(60)) {
            desc.flags = RHI_TEXTURE_SHARE_EXTERNAL;
        } else {
            desc.flags = next_u32();
        }
        if (chance(86)) {
            desc.plane_group = 0;
        } else {
            desc.plane_group = range(0, 4);
        }
        return desc;
    }

    rhi_buffer_desc_t random_buffer_desc() {
        rhi_buffer_desc_t desc{};
        maybe_corrupt_struct_size(&desc.struct_size, sizeof(desc));
        const uint32_t kind = range(0, 99);
        if (kind < 88u) {
            desc.size = range(1, 4096);
        } else if (kind < 94u) {
            desc.size = 0;
        } else {
            static constexpr uint64_t kBigSizes[] = {1ull << 50, 1ull << 60,
                                                     std::numeric_limits<uint64_t>::max()};
            desc.size = kBigSizes[next_u8() % std::size(kBigSizes)];
        }
        if (chance(86)) {
            uint32_t usage = 0;
            for (uint32_t bit = 1; bit <= RHI_USAGE_HOST_MAPPED; bit <<= 1) {
                if (chance(28)) {
                    usage |= bit;
                }
            }
            if (usage == 0) {
                usage = RHI_USAGE_STORAGE;
            }
            desc.usage = usage;
        } else if (chance(50)) {
            desc.usage = 0;
        } else {
            desc.usage = next_u32();
        }
        static constexpr uint32_t kMemoryTypes[] = {0, 0, 1, 2, 0xFFFFFFFFu};
        desc.memory_type = kMemoryTypes[next_u8() % std::size(kMemoryTypes)];
        return desc;
    }

    rhi_sampler_desc_t random_sampler_desc() {
        rhi_sampler_desc_t desc{};
        maybe_corrupt_struct_size(&desc.struct_size, sizeof(desc));
        auto filter = [&]() -> uint32_t {
            if (chance(90)) {
                return range(RHI_FILTER_NEAREST, RHI_FILTER_LINEAR_MIPMAP_LINEAR);
            }
            return range(4, 8);
        };
        auto address = [&]() -> uint32_t {
            if (chance(90)) {
                return range(RHI_ADDRESS_REPEAT, RHI_ADDRESS_MIRROR_CLAMP_TO_EDGE);
            }
            return range(5, 8);
        };
        desc.min_filter = filter();
        desc.mag_filter = filter();
        desc.mip_filter = filter();
        desc.address_u = address();
        desc.address_v = address();
        desc.address_w = address();
        desc.anisotropy = chance(85) ? range(0, 16) : range(17, 1000);
        desc.lod_bias = static_cast<float>(range(0, 8)) * 0.25f - 1.0f;
        desc.min_lod = 0.0f;
        desc.max_lod = static_cast<float>(range(0, 8)) * 0.25f;
        return desc;
    }

    rhi_memory_desc_t random_memory_desc() {
        rhi_memory_desc_t desc{};
        maybe_corrupt_struct_size(&desc.struct_size, sizeof(desc));
        if (chance(86)) {
            desc.size = range(4096, 65536);
        } else if (chance(50)) {
            desc.size = 0;
        } else {
            desc.size = chance(50) ? (1ull << 50) : std::numeric_limits<uint64_t>::max();
        }
        static constexpr uint32_t kMemoryTypes[] = {0, 0, 1, 1, 2, 0xFFFFFFFFu};
        desc.memory_type = kMemoryTypes[next_u8() % std::size(kMemoryTypes)];
        if (chance(75)) {
            desc.flags = RHI_MEMORY_ALIASABLE;
        } else if (chance(50)) {
            desc.flags = 0;
        } else if (chance(50)) {
            desc.flags = RHI_MEMORY_SHARE_EXTERNAL;
        } else {
            desc.flags = next_u32();
        }
        return desc;
    }

    rhi_plane_layout_t random_plane_layout(uint32_t width = 0, uint32_t height = 0,
                                           uint32_t format = 0) {
        rhi_plane_layout_t plane{};
        maybe_corrupt_struct_size(&plane.struct_size, sizeof(plane));
        plane.width = width != 0 ? width : range(1, 64);
        plane.height = height != 0 ? height : range(1, 64);
        plane.format = format != 0 ? format : range(RHI_FORMAT_R8_UNORM, RHI_FORMAT_D24_UNORM_S8_UINT);
        plane.row_pitch = range(0, 256);
        plane.plane_offset = range(0, 256);
        plane.modifier = chance(70) ? 0ull : next_u64();
        if (chance(8)) {
            plane.width = 0;
        }
        if (chance(6)) {
            plane.format = RHI_FORMAT_NV12;
        }
        return plane;
    }

    rhi_external_memory_desc_t random_external_desc() {
        rhi_external_memory_desc_t desc{};
        maybe_corrupt_struct_size(&desc.struct_size, sizeof(desc));
        static constexpr uint32_t kHandleTypes[] = {RHI_HANDLE_D3D12_SHARED, RHI_HANDLE_VULKAN_FD,
                                                     RHI_HANDLE_IOSURFACE, RHI_HANDLE_AHB,
                                                     RHI_HANDLE_EGL_IMAGE, 0u, 6u};
        desc.handle_type = kHandleTypes[next_u8() % std::size(kHandleTypes)];
        const uint32_t native_choice = range(0, 99);
        if (native_choice < 35u) {
            desc.native_handle = nullptr;
        } else if (native_choice < 65u) {
            desc.native_handle = reinterpret_cast<void*>(static_cast<intptr_t>(-1));
        } else {
            desc.native_handle = reinterpret_cast<void*>(static_cast<intptr_t>(0x7FFFFFFF));
        }
        desc.plane = random_plane_layout();
        if (chance(10)) {
            desc.external_fence = pick_maybe(timelines_);
        } else {
            desc.external_fence = nullptr;
        }
        desc.wait_value = next_u64();
        desc.plane_index = range(0, 2);
        return desc;
    }

    // ---------------------------------------------------------------------
    // Operation handlers
    // ---------------------------------------------------------------------
    void dispatch(uint8_t op) {
        switch (op) {
            case kOpQueryCaps:
                op_query_caps();
                break;
            case kOpLastError:
                op_last_error();
                break;
            case kOpSubgroup:
                op_subgroup();
                break;
            case kOpCreateTexture:
                op_create_texture();
                break;
            case kOpCreateBuffer:
                op_create_buffer();
                break;
            case kOpCreateSampler:
                op_create_sampler();
                break;
            case kOpDestroyResource:
                op_destroy_resource();
                break;
            case kOpResourceInfo:
                op_resource_info();
                break;
            case kOpBufferMap:
                op_buffer_map();
                break;
            case kOpBindless:
                op_bindless();
                break;
            case kOpMemoryCreate:
                op_memory_create();
                break;
            case kOpMemoryDestroy:
                op_memory_destroy();
                break;
            case kOpAliasedTexture:
                op_aliased_texture();
                break;
            case kOpAliasedBuffer:
                op_aliased_buffer();
                break;
            case kOpMakeAliasable:
                op_make_aliasable();
                break;
            case kOpMemoryRequirements:
                op_memory_requirements();
                break;
            case kOpTextureImport:
                op_texture_import();
                break;
            case kOpTextureExport:
                op_texture_export();
                break;
            case kOpVideoFrameImport:
                op_video_frame_import();
                break;
            case kOpVideoFrameOps:
                op_video_frame_ops();
                break;
            case kOpTimelineCreate:
                op_timeline_create();
                break;
            case kOpTimelineOps:
                op_timeline_ops();
                break;
            case kOpExternalTimelineImport:
                op_external_timeline_import();
                break;
            case kOpTimelineExport:
                op_timeline_export();
                break;
            case kOpQueueCreate:
                op_queue_create();
                break;
            case kOpQueueDestroy:
                op_queue_destroy();
                break;
            case kOpQueueGetId:
                op_queue_get_id();
                break;
            case kOpCmdCreate:
                op_cmd_create();
                break;
            case kOpCmdDestroy:
                op_cmd_destroy();
                break;
            case kOpCmdLifecycle:
                op_cmd_lifecycle();
                break;
            case kOpCmdTimeline:
                op_cmd_timeline();
                break;
            case kOpCmdBarrier:
                op_cmd_barrier();
                break;
            case kOpCmdBindlessIndices:
                op_cmd_bindless_indices();
                break;
            case kOpCmdBindResource:
                op_cmd_bind_resource();
                break;
            case kOpCmdIndirect:
                op_cmd_indirect();
                break;
            case kOpCmdTimestamp:
                op_cmd_timestamp();
                break;
            case kOpCmdMarkers:
                op_cmd_markers();
                break;
            case kOpCmdPerf:
                op_cmd_perf();
                break;
            case kOpQueueSubmit:
                op_queue_submit();
                break;
            case kOpQueueSubmitBatch:
                op_queue_submit_batch();
                break;
            case kOpQueueFrameStats:
                op_queue_frame_stats();
                break;
            case kOpQueryPoolCreate:
                op_query_pool_create();
                break;
            case kOpQueryPoolDestroy:
                op_query_pool_destroy();
                break;
            case kOpQueryPoolBegin:
                op_query_pool_begin();
                break;
            case kOpQueryPoolResolve:
                op_query_pool_resolve();
                break;
            case kOpStructuredSubmit:
                op_structured_submit();
                break;
            case kOpStructuredPerf:
                op_structured_perf();
                break;
            default:
                break;
        }
    }

    void op_query_caps() {
        const rhi_device_t device = chance(8) ? nullptr : device_;
        const uint32_t bindless = rhi_device_get_bindless_caps(device);
        const uint32_t modern = rhi_device_get_modern_caps(device);
        const uint32_t subgroup = rhi_device_get_subgroup_caps(device);
        const uint32_t timestamp = rhi_device_get_timestamp_caps(device);
        const uint32_t external = rhi_device_get_external_caps(device);
        const uint32_t indirect = rhi_device_get_indirect_caps(device);
        (void)bindless;
        (void)modern;
        (void)subgroup;
        (void)timestamp;
        (void)external;
        (void)indirect;
        if (device != nullptr) {
            check(rhi_device_get_backend(device) == RHI_BACKEND_VULKAN, "unexpected backend");
            check(rhi_device_get_name(device) != nullptr, "device name is null");
            const double period = rhi_device_get_timestamp_period_ns(device);
            check(period >= 0.0, "negative timestamp period");
            for (uint32_t kind = 0; kind <= 5; ++kind) {
                (void)rhi_device_get_bindless_slot_limit(device, kind);
            }
        } else {
            check(bindless == 0 && modern == 0 && subgroup == 0 && timestamp == 0 &&
                      external == 0 && indirect == 0,
                  "null device returned non-zero caps");
            check(rhi_device_get_backend(nullptr) == 0, "null device backend");
            check(rhi_device_get_name(nullptr) == nullptr, "null device name");
            check(rhi_device_get_timestamp_period_ns(nullptr) == 0.0, "null period");
        }
    }

    void op_last_error() {
        char buf[64];
        std::memset(buf, 0xA5, sizeof(buf));
        const uint32_t size_choice = range(0, 6);
        uint32_t buf_size = 0;
        switch (size_choice) {
            case 0:
                buf_size = 0;
                break;
            case 1:
                buf_size = 1;
                break;
            case 2:
                buf_size = 8;
                break;
            case 3:
                buf_size = 17;
                break;
            case 4:
                buf_size = 64;
                break;
            default:
                buf_size = range(0, 64);
                break;
        }
        char* target = chance(12) ? nullptr : buf;
        const rhi_status_t status = rhi_get_last_error(target, buf_size);
        check_status(status, "rhi_get_last_error");
        if (target != nullptr && buf_size > 0) {
            check(std::memchr(target, '\0', buf_size) != nullptr,
                  "last error buffer is not NUL terminated");
        }
        // Also check the size-only query path.
        check_status(rhi_get_last_error(nullptr, 1000), "rhi_get_last_error(size-only)");
    }

    void op_subgroup() {
        rhi_subgroup_size_t out{};
        if (chance(85)) {
            out.struct_size = sizeof(out);
        } else {
            out.struct_size = chance(50) ? 0 : sizeof(out) - 1;
        }
        const rhi_device_t device = chance(5) ? nullptr : device_;
        const rhi_status_t status = call_status(
            rhi_device_get_subgroup_size(device, next_u32(), chance(5) ? nullptr : &out),
            "rhi_device_get_subgroup_size");
        if (status == RHI_OK) {
            check(out.struct_size == sizeof(out), "subgroup out struct_size changed");
            check(out.min_size >= 1 && out.max_size >= out.min_size,
                  "invalid subgroup size range");
        }
    }

    void op_create_texture() {
        trim_resources();
        rhi_device_t device = chance(3) ? nullptr : device_;
        if (chance(5)) {
            rhi_resource_t r = rhi_texture_create(device, nullptr);
            check(r == nullptr, "texture_create(nullptr desc) returned a handle");
            if (device != nullptr) {
                check(last_error_status() == RHI_ERR_INVALID_ARGUMENT,
                      "null texture desc did not set INVALID_ARGUMENT");
            }
            return;
        }
        const rhi_texture_desc_t desc = random_texture_desc();
        rhi_resource_t r = rhi_texture_create(device, &desc);
        if (r != nullptr) {
            check(device != nullptr, "null device returned a texture");
            add_live(resources_, r, cleanup_resources_);
        } else {
            const rhi_status_t status = last_error_status();
            check_status(status, "texture_create failure");
            if (device != nullptr) {
                check(status != RHI_OK, "failed texture_create left RHI_OK");
            }
        }
    }

    void op_create_buffer() {
        trim_resources();
        rhi_device_t device = chance(3) ? nullptr : device_;
        if (chance(5)) {
            check(rhi_buffer_create(device, nullptr) == nullptr,
                  "buffer_create(nullptr) returned handle");
            return;
        }
        const rhi_buffer_desc_t desc = random_buffer_desc();
        rhi_resource_t r = rhi_buffer_create(device, &desc);
        if (r != nullptr) {
            check(device != nullptr, "null device returned a buffer");
            add_live(resources_, r, cleanup_resources_);
        } else {
            check_status(last_error_status(), "buffer_create failure");
        }
    }

    void op_create_sampler() {
        trim_resources();
        rhi_device_t device = chance(3) ? nullptr : device_;
        if (chance(5)) {
            check(rhi_sampler_create(device, nullptr) == nullptr,
                  "sampler_create(nullptr) returned handle");
            return;
        }
        const rhi_sampler_desc_t desc = random_sampler_desc();
        rhi_resource_t r = rhi_sampler_create(device, &desc);
        if (r != nullptr) {
            check(device != nullptr, "null device returned a sampler");
            add_live(resources_, r, cleanup_resources_);
        } else {
            check_status(last_error_status(), "sampler_create failure");
        }
    }

    void trim_resources() {
        while (resources_.live.size() >= 48) {
            destroy_resource_handle(pick(resources_.live));
        }
    }

    void trim_memories() {
        while (memories_.live.size() >= 12) {
            destroy_memory_handle(pick(memories_.live));
        }
    }

    void destroy_resource_handle(rhi_resource_t resource) {
        if (resource == nullptr) {
            return;
        }
        const bool was_live = contains(resources_.live, resource);
        rhi_resource_destroy(resource);
        check_error_known("resource_destroy");
        if (was_live) {
            detach_live(resources_, resource);
            remember_stale(resources_, resource);
        }
    }

    void destroy_memory_handle(rhi_memory_t memory) {
        if (memory == nullptr) {
            return;
        }
        const bool was_live = contains(memories_.live, memory);
        rhi_memory_destroy(memory);
        check_error_known("memory_destroy");
        if (was_live) {
            detach_live(memories_, memory);
            remember_stale(memories_, memory);
        }
    }

    void op_destroy_resource() {
        rhi_resource_t resource = nullptr;
        if (!resources_.live.empty() && chance(70)) {
            resource = pick(resources_.live);
        } else {
            resource = pick_maybe(resources_);
        }
        if (resource != nullptr && contains(resources_.live, resource)) {
            destroy_resource_handle(resource);
        } else {
            rhi_resource_destroy(resource);
            check_error_known("resource_destroy(stale/null)");
        }
    }

    void op_resource_info() {
        rhi_resource_info_t info{};
        info.struct_size = chance(86) ? sizeof(info) : range(0, 64);
        rhi_resource_t resource = pick_maybe(resources_);
        const bool stale = resource != nullptr && contains(resources_.stale, resource);
        rhi_resource_info_t* out = chance(5) ? nullptr : &info;
        const bool valid_struct = out != nullptr && info.struct_size == sizeof(info);
        const rhi_status_t status =
            call_status(rhi_resource_get_info(resource, out), "rhi_resource_get_info");
        if (status == RHI_OK) {
            check(info.struct_size == sizeof(info), "resource info struct_size changed");
            check(is_valid_resource_kind(info.kind), "invalid resource kind");
        }
        if (stale && valid_struct) {
            check(status == RHI_ERR_STALE_HANDLE, "stale resource did not return STALE_HANDLE");
        }
    }

    void op_buffer_map() {
        rhi_resource_t resource = pick_maybe(resources_);
        void* ptr = nullptr;
        uint64_t offset = range(0, 64);
        uint64_t size = range(0, 128);
        if (chance(10)) {
            offset = 0;
            size = range(1, 16);
        } else if (chance(10)) {
            offset = std::numeric_limits<uint64_t>::max();
        } else if (chance(10)) {
            size = std::numeric_limits<uint64_t>::max();
        }
        void** out = chance(8) ? nullptr : &ptr;
        const rhi_status_t status =
            call_status(rhi_buffer_map(resource, offset, size, out), "rhi_buffer_map");
        if (status == RHI_OK) {
            check(out != nullptr && ptr != nullptr, "map success with null pointer");
            if (ptr != nullptr) {
                static_cast<uint8_t*>(ptr)[0] = static_cast<uint8_t>(next_u8());
            }
            rhi_buffer_unmap(resource);
        }
        if (chance(25)) {
            rhi_buffer_unmap(resource);
            check_error_known("buffer_unmap");
        }
    }

    void op_bindless() {
        rhi_resource_t resource = pick_maybe(resources_);
        const bool use_ex = chance(65);
        const uint32_t kind = chance(75) ? range(1, 4) : range(0, 8);
        const rhi_bindless_handle_t handle =
            use_ex ? rhi_resource_get_bindless_handle_ex(resource, kind)
                   : rhi_resource_get_bindless_handle(resource);
        if (handle != kInvalidBindless) {
            const uint32_t slot = rhi_bindless_handle_get_slot(handle);
            const uint32_t handle_kind = rhi_bindless_handle_get_kind(handle);
            const uint32_t generation = rhi_bindless_handle_get_gen(handle);
            check(slot > 0, "bindless slot 0 returned");
            check(handle_kind >= 1 && handle_kind <= 4, "bindless kind invalid");
            check(generation >= 1, "bindless generation 0 returned");
            if (use_ex && kind >= 1 && kind <= 4) {
                check(handle_kind == kind, "bindless kind mismatch");
            }
            const rhi_bindless_handle_t repeat =
                use_ex ? rhi_resource_get_bindless_handle_ex(resource, kind)
                       : rhi_resource_get_bindless_handle(resource);
            check(repeat == handle, "bindless handle is not idempotent");
        } else {
            check_status(last_error_status(), "bindless failure");
        }
    }

    void op_memory_create() {
        trim_memories();
        rhi_device_t device = chance(3) ? nullptr : device_;
        if (chance(5)) {
            check(rhi_memory_create(device, nullptr) == nullptr, "memory_create(null)");
            return;
        }
        const rhi_memory_desc_t desc = random_memory_desc();
        rhi_memory_t memory = rhi_memory_create(device, &desc);
        if (memory != nullptr) {
            check(device != nullptr, "null device returned memory");
            add_live(memories_, memory, cleanup_memories_);
        } else {
            check_status(last_error_status(), "memory_create failure");
        }
    }

    void op_memory_destroy() {
        rhi_memory_t memory = nullptr;
        if (!memories_.live.empty() && chance(70)) {
            memory = pick(memories_.live);
        } else {
            memory = pick_maybe(memories_);
        }
        if (memory != nullptr && contains(memories_.live, memory)) {
            destroy_memory_handle(memory);
        } else {
            rhi_memory_destroy(memory);
            check_error_known("memory_destroy(stale/null)");
        }
    }

    void op_aliased_texture() {
        trim_resources();
        rhi_memory_t memory = pick_maybe(memories_);
        rhi_texture_desc_t desc = random_texture_desc();
        uint64_t offset = chance(50) ? 0 : static_cast<uint64_t>(range(0, 32)) * 256ull;
        if (chance(8)) {
            offset = next_u64();
        }
        rhi_resource_t r = rhi_texture_create_aliased(device_, &desc, memory, offset);
        if (r != nullptr) {
            add_live(resources_, r, cleanup_resources_);
        } else {
            check_status(last_error_status(), "texture_create_aliased failure");
        }
    }

    void op_aliased_buffer() {
        trim_resources();
        rhi_memory_t memory = pick_maybe(memories_);
        rhi_buffer_desc_t desc = random_buffer_desc();
        uint64_t offset = chance(50) ? 0 : static_cast<uint64_t>(range(0, 32)) * 256ull;
        if (chance(8)) {
            offset = next_u64();
        }
        rhi_resource_t r = rhi_buffer_create_aliased(device_, &desc, memory, offset);
        if (r != nullptr) {
            add_live(resources_, r, cleanup_resources_);
        } else {
            check_status(last_error_status(), "buffer_create_aliased failure");
        }
    }

    void op_make_aliasable() {
        rhi_memory_t memory = pick_maybe(memories_);
        uint64_t offset = chance(70) ? 0 : next_u64();
        uint64_t size = chance(70) ? range(0, 65536) : next_u64();
        rhi_memory_make_aliasable(memory, offset, size);
        check_error_known("memory_make_aliasable");
    }

    void op_memory_requirements() {
        if (chance(50)) {
            rhi_texture_desc_t desc = random_texture_desc();
            rhi_memory_requirements_t out{};
            out.struct_size = chance(85) ? sizeof(out) : range(0, 64);
            const rhi_status_t status = call_status(
                rhi_device_get_texture_memory_requirements(
                    chance(3) ? nullptr : device_, &desc, chance(5) ? nullptr : &out),
                "texture_memory_requirements");
            if (status == RHI_OK) {
                check(out.struct_size == sizeof(out), "texture req struct_size changed");
                check(out.size > 0 && out.alignment > 0, "texture requirements are zero");
                check(out.memory_type <= RHI_MEMORY_HOST_VISIBLE, "bad requirement memory_type");
            }
        } else {
            rhi_buffer_desc_t desc = random_buffer_desc();
            rhi_memory_requirements_t out{};
            out.struct_size = chance(85) ? sizeof(out) : range(0, 64);
            const rhi_status_t status = call_status(
                rhi_device_get_buffer_memory_requirements(
                    chance(3) ? nullptr : device_, &desc, chance(5) ? nullptr : &out),
                "buffer_memory_requirements");
            if (status == RHI_OK) {
                check(out.struct_size == sizeof(out), "buffer req struct_size changed");
                check(out.size > 0 && out.alignment > 0, "buffer requirements are zero");
            }
        }
    }

    void op_texture_import() {
        trim_resources();
        rhi_external_memory_desc_t desc = random_external_desc();
        uint32_t usage = chance(80) ? (RHI_USAGE_SAMPLED | RHI_USAGE_TRANSFER_SRC) : next_u32();
        uint32_t color_space = range(0, 7);
        rhi_resource_t r = chance(5)
                               ? rhi_texture_import(device_, nullptr, usage, color_space)
                               : rhi_texture_import(device_, &desc, usage, color_space);
        if (r != nullptr) {
            add_live(resources_, r, cleanup_resources_);
        } else {
            check_status(last_error_status(), "texture_import failure");
        }
    }

    void op_texture_export() {
        rhi_resource_t resource = pick_maybe(resources_);
        rhi_external_memory_desc_t out{};
        out.struct_size = chance(85) ? sizeof(out) : range(0, 64);
        static constexpr uint32_t kHandleTypes[] = {RHI_HANDLE_D3D12_SHARED, RHI_HANDLE_VULKAN_FD,
                                                     RHI_HANDLE_IOSURFACE, RHI_HANDLE_AHB,
                                                     RHI_HANDLE_EGL_IMAGE, 0u, 9u};
        const uint32_t handle_type = kHandleTypes[next_u8() % std::size(kHandleTypes)];
        rhi_external_memory_desc_t* out_ptr = chance(5) ? nullptr : &out;
        const rhi_status_t status =
            call_status(rhi_texture_export(resource, handle_type, out_ptr), "texture_export");
        if (status == RHI_OK && out_ptr != nullptr) {
            check(out.native_handle != nullptr, "texture export success with null handle");
#if defined(__unix__) || defined(__APPLE__)
            if (handle_type == RHI_HANDLE_VULKAN_FD && out.native_handle != nullptr) {
                const int fd = static_cast<int>(reinterpret_cast<intptr_t>(out.native_handle));
                if (fd >= 0) {
                    close(fd);
                }
            }
#endif
        }
    }

    void op_video_frame_import() {
        trim_frames();
        rhi_external_memory_desc_t planes[4];
        const uint32_t count = range(0, 4);
        for (uint32_t i = 0; i < count; ++i) {
            planes[i] = random_external_desc();
        }
        const uint32_t color_space = range(0, 7);
        const uint32_t color_range = range(0, 4);
        rhi_video_frame_t frame =
            chance(5) ? rhi_video_frame_import(device_, nullptr, count, color_space, color_range)
                      : rhi_video_frame_import(device_, planes, count, color_space, color_range);
        if (frame != nullptr) {
            add_live(frames_, frame, cleanup_frames_);
        } else {
            check_status(last_error_status(), "video_frame_import failure");
        }
    }

    void trim_frames() {
        while (frames_.live.size() >= 12) {
            destroy_frame_handle(pick(frames_.live));
        }
    }

    void trim_queues() {
        while (queues_.live.size() >= 8) {
            destroy_queue_handle(pick(queues_.live));
        }
    }

    void trim_commands() {
        while (commands_.live.size() >= 24) {
            destroy_command_handle(pick(commands_.live));
        }
    }

    void trim_pools() {
        while (pools_.live.size() >= 12) {
            destroy_pool_handle(pick(pools_.live));
        }
    }

    void destroy_frame_handle(rhi_video_frame_t frame) {
        if (frame == nullptr) {
            return;
        }
        const bool was_live = contains(frames_.live, frame);
        rhi_video_frame_destroy(frame);
        check_error_known("video_frame_destroy");
        if (was_live) {
            detach_live(frames_, frame);
            remember_stale(frames_, frame);
        }
    }

    void op_video_frame_ops() {
        if (chance(35)) {
            destroy_frame_handle(chance(80) ? pick(frames_.live) : pick_maybe(frames_));
            return;
        }
        rhi_video_frame_t frame = pick_maybe(frames_);
        if (chance(50)) {
            rhi_video_frame_info_t info{};
            info.struct_size = chance(85) ? sizeof(info) : range(0, 64);
            const rhi_status_t status = call_status(
                rhi_video_frame_get_info(frame, chance(5) ? nullptr : &info),
                "video_frame_get_info");
            if (status == RHI_OK) {
                check(info.struct_size == sizeof(info), "frame info struct_size changed");
                check(info.num_planes >= 1 && info.num_planes <= 3, "frame plane count invalid");
            }
        } else {
            rhi_resource_t plane = rhi_video_frame_get_plane(frame, range(0, 4));
            if (plane != nullptr) {
                rhi_resource_info_t info{};
                info.struct_size = sizeof(info);
                const rhi_status_t status =
                    call_status(rhi_resource_get_info(plane, &info), "frame plane get_info");
                check(status == RHI_OK, "frame plane info failed");
            } else {
                check_status(last_error_status(), "video_frame_get_plane failure");
            }
        }
    }

    void op_timeline_create() {
        trim_timelines();
        rhi_timeline_t tl = rhi_timeline_create(chance(3) ? nullptr : device_, next_u64());
        if (tl != nullptr) {
            add_live(timelines_, tl, cleanup_timelines_);
        } else {
            check_status(last_error_status(), "timeline_create failure");
        }
    }

    void trim_timelines() {
        while (timelines_.live.size() >= 16) {
            destroy_timeline_handle(pick(timelines_.live));
        }
    }

    void destroy_timeline_handle(rhi_timeline_t tl) {
        if (tl == nullptr) {
            return;
        }
        const bool was_live = contains(timelines_.live, tl);
        rhi_timeline_destroy(tl);
        check_error_known("timeline_destroy");
        if (was_live) {
            detach_live(timelines_, tl);
            remember_stale(timelines_, tl);
        }
    }

    void op_timeline_ops() {
        if (chance(12)) {
            destroy_timeline_handle(chance(75) ? pick(timelines_.live) : pick_maybe(timelines_));
            return;
        }
        rhi_timeline_t tl = pick_maybe(timelines_);
        const bool live = tl != nullptr && contains(timelines_.live, tl);
        const uint32_t action = range(0, 5);
        uint64_t current = rhi_timeline_get_value(tl);
        if (live) {
            auto& seen = timeline_seen_[tl];
            check(current >= seen, "timeline value went backwards");
            seen = current;
        }
        if (action == 0) {
            const uint64_t value = chance(50) ? current : current + range(1, 32);
            rhi_timeline_signal(tl, value);
            check_error_known("timeline_signal");
            if (live) {
                const uint64_t after = rhi_timeline_get_value(tl);
                check(after >= value, "CPU timeline signal did not advance value");
                timeline_seen_[tl] = after;
            }
        } else if (action == 1) {
            // wait on a value that is already reached, or poll a future value briefly.
            const uint64_t value = chance(60) ? current : current + range(1, 8);
            const uint64_t timeout = chance(70) ? 0 : static_cast<uint64_t>(range(0, 20000));
            const rhi_status_t status = call_status(
                rhi_timeline_wait_timeout(tl, value, timeout), "timeline_wait_timeout");
            if (live) {
                const uint64_t now = rhi_timeline_get_value(tl);
                if (value <= current) {
                    check(status == RHI_OK, "timeline wait on reached value failed");
                }
                check(now >= current, "timeline value went backwards after wait");
                timeline_seen_[tl] = now;
            }
        } else if (action == 2) {
            rhi_timeline_wait(tl, live ? current : 0);
            check_error_known("timeline_wait");
        } else if (action == 3) {
            // Inspect value on a random handle.
            (void)rhi_timeline_get_value(tl);
        } else {
            // Trigger an invalid argument path safely.
            check_status(rhi_timeline_wait_timeout(nullptr, next_u64(), 0),
                         "timeline_wait_timeout(null)");
        }
    }

    void op_external_timeline_import() {
        trim_timelines();
        rhi_external_timeline_desc_t desc{};
        maybe_corrupt_struct_size(&desc.struct_size, sizeof(desc));
        static constexpr uint32_t kTypes[] = {RHI_TIMELINE_HANDLE_VULKAN_SEMAPHORE_FD,
                                               RHI_TIMELINE_HANDLE_D3D12_SHARED_FENCE,
                                               RHI_TIMELINE_HANDLE_MTL_SHARED_EVENT, 0u, 9u};
        desc.handle_type = kTypes[next_u8() % std::size(kTypes)];
        const uint32_t native = range(0, 2);
        if (native == 0) {
            desc.native_handle = nullptr;
        } else if (native == 1) {
            desc.native_handle = reinterpret_cast<void*>(static_cast<intptr_t>(-1));
        } else {
            desc.native_handle = reinterpret_cast<void*>(static_cast<intptr_t>(0x7FFFFFFF));
        }
        desc.initial_value = next_u64();
        rhi_timeline_t tl = rhi_external_timeline_import(device_, chance(5) ? nullptr : &desc);
        if (tl != nullptr) {
            add_live(timelines_, tl, cleanup_timelines_);
        } else {
            check_status(last_error_status(), "external_timeline_import failure");
        }
    }

    void op_timeline_export() {
        rhi_timeline_t tl = pick_maybe(timelines_);
        rhi_external_timeline_desc_t out{};
        out.struct_size = chance(85) ? sizeof(out) : range(0, 64);
        static constexpr uint32_t kTypes[] = {RHI_TIMELINE_HANDLE_VULKAN_SEMAPHORE_FD,
                                               RHI_TIMELINE_HANDLE_D3D12_SHARED_FENCE,
                                               RHI_TIMELINE_HANDLE_MTL_SHARED_EVENT, 0u, 9u};
        const uint32_t handle_type = kTypes[next_u8() % std::size(kTypes)];
        const rhi_status_t status = call_status(
            rhi_timeline_export(tl, handle_type, chance(5) ? nullptr : &out),
            "timeline_export");
        if (status == RHI_OK) {
            check(out.native_handle != nullptr, "timeline export success with null handle");
#if defined(__unix__) || defined(__APPLE__)
            if (handle_type == RHI_TIMELINE_HANDLE_VULKAN_SEMAPHORE_FD &&
                out.native_handle != nullptr) {
                const int fd = static_cast<int>(reinterpret_cast<intptr_t>(out.native_handle));
                if (fd >= 0) {
                    close(fd);
                }
            }
#endif
        }
    }

    struct QueueTrack {
        rhi_queue_t queue{nullptr};
        uint32_t last_frame{kNoFrame};
    };

    QueueTrack* find_queue_track(rhi_queue_t queue) {
        for (QueueTrack& track : queue_tracks_) {
            if (track.queue == queue) {
                return &track;
            }
        }
        return nullptr;
    }

    void op_queue_create() {
        trim_queues();
        const uint32_t type = chance(90) ? range(0, 2) : range(3, 6);
        rhi_queue_t queue = rhi_queue_create(chance(3) ? nullptr : device_, type);
        if (queue != nullptr) {
            add_live(queues_, queue, cleanup_queues_);
            queue_tracks_.push_back({queue, kNoFrame});
        } else {
            check_status(last_error_status(), "queue_create failure");
        }
    }

    void destroy_queue_handle(rhi_queue_t queue) {
        if (queue == nullptr) {
            return;
        }
        const bool was_live = contains(queues_.live, queue);
        rhi_queue_destroy(queue);
        check_error_known("queue_destroy");
        if (was_live) {
            detach_live(queues_, queue);
            remember_stale(queues_, queue);
            queue_tracks_.erase(
                std::remove_if(queue_tracks_.begin(), queue_tracks_.end(),
                               [queue](const QueueTrack& track) { return track.queue == queue; }),
                queue_tracks_.end());
        }
    }

    void op_queue_destroy() {
        rhi_queue_t queue =
            chance(75) && !queues_.live.empty() ? pick(queues_.live) : pick_maybe(queues_);
        if (queue != nullptr && contains(queues_.live, queue)) {
            destroy_queue_handle(queue);
        } else {
            rhi_queue_destroy(queue);
            check_error_known("queue_destroy(stale/null)");
        }
    }

    void op_queue_get_id() {
        rhi_queue_t queue = pick_maybe(queues_);
        const bool live = queue != nullptr && contains(queues_.live, queue);
        const uint32_t id = rhi_queue_get_id(queue);
        if (live) {
            check(id >= 1, "live queue has id 0");
        } else {
            check(id == 0, "null/stale queue returned non-zero id");
        }
    }

    void op_cmd_create() {
        trim_commands();
        const uint32_t type = chance(90) ? range(0, 2) : range(3, 6);
        rhi_cmd_t cmd = rhi_cmd_create(chance(3) ? nullptr : device_, type);
        if (cmd != nullptr) {
            add_live(commands_, cmd, cleanup_commands_);
        } else {
            check_status(last_error_status(), "cmd_create failure");
        }
    }

    void destroy_command_handle(rhi_cmd_t cmd) {
        if (cmd == nullptr) {
            return;
        }
        const bool was_live = contains(commands_.live, cmd);
        rhi_cmd_destroy(cmd);
        check_error_known("cmd_destroy");
        if (was_live) {
            detach_live(commands_, cmd);
            remember_stale(commands_, cmd);
        }
    }

    void op_cmd_destroy() {
        rhi_cmd_t cmd =
            chance(75) && !commands_.live.empty() ? pick(commands_.live) : pick_maybe(commands_);
        if (cmd != nullptr && contains(commands_.live, cmd)) {
            destroy_command_handle(cmd);
        } else {
            rhi_cmd_destroy(cmd);
            check_error_known("cmd_destroy(stale/null)");
        }
    }

    void op_cmd_lifecycle() {
        rhi_cmd_t cmd = pick_maybe(commands_);
        const uint32_t action = range(0, 3);
        if (action == 0) {
            call_status(rhi_cmd_begin(cmd), "rhi_cmd_begin");
        } else if (action == 1) {
            call_status(rhi_cmd_end(cmd), "rhi_cmd_end");
        } else {
            call_status(rhi_cmd_reset(cmd), "rhi_cmd_reset");
        }
    }

    void op_cmd_timeline() {
        rhi_cmd_t cmd = pick_maybe(commands_);
        rhi_timeline_t tl = pick_maybe(timelines_);
        if (chance(50)) {
            rhi_cmd_wait_timeline(cmd, chance(5) ? nullptr : tl, next_u64());
        } else {
            rhi_cmd_signal_timeline(cmd, chance(5) ? nullptr : tl, next_u64());
        }
        check_error_known("cmd_timeline");
    }

    void op_cmd_barrier() {
        rhi_cmd_t cmd = pick_maybe(commands_);
        rhi_barrier_desc_t barriers[4]{};
        const uint32_t count = range(0, 4);
        for (uint32_t i = 0; i < count; ++i) {
            rhi_barrier_desc_t& b = barriers[i];
            maybe_corrupt_struct_size(&b.struct_size, sizeof(b));
            if (chance(75)) {
                b.before_stage_mask = next_u32() & 0xFFFFu;
                b.after_stage_mask = next_u32() & 0xFFFFu;
            } else if (chance(50)) {
                b.before_stage_mask = 0;
                b.after_stage_mask = 0;
            } else {
                b.before_stage_mask = next_u32();
                b.after_stage_mask = next_u32();
            }
            if (chance(80)) {
                b.before_access_mask = next_u32() & 0x3FFFu;
                b.after_access_mask = next_u32() & 0x3FFFu;
            } else {
                b.before_access_mask = next_u32();
                b.after_access_mask = next_u32();
            }
            b.layout = chance(80) ? range(RHI_LAYOUT_UNDEFINED, RHI_LAYOUT_PRESENT)
                                  : range(9, 20);
            if (chance(25)) {
                b.resource = nullptr;
                if (chance(60)) {
                    b.layout = RHI_LAYOUT_UNDEFINED;
                    b.src_queue = 0;
                    b.dst_queue = 0;
                }
            } else {
                b.resource = pick_maybe(resources_);
            }
            if (chance(25) && !queues_.live.empty()) {
                b.src_queue = rhi_queue_get_id(pick(queues_.live));
            } else {
                b.src_queue = chance(80) ? 0 : range(1000, 2000);
            }
            if (chance(25) && !queues_.live.empty()) {
                b.dst_queue = rhi_queue_get_id(pick(queues_.live));
            } else {
                b.dst_queue = chance(80) ? 0 : range(1000, 2000);
            }
        }
        const rhi_barrier_desc_t* ptr =
            (chance(5) && count > 0) ? nullptr : (count == 0 && chance(50) ? nullptr : barriers);
        rhi_cmd_barrier_enhanced(cmd, ptr, count);
        check_error_known("cmd_barrier_enhanced");
    }

    void op_cmd_bindless_indices() {
        rhi_cmd_t cmd = pick_maybe(commands_);
        rhi_bindless_dispatch_desc_t desc{};
        maybe_corrupt_struct_size(&desc.struct_size, sizeof(desc));
        desc.index_buffer = pick_maybe(resources_);
        if (chance(50)) {
            desc.index_offset = static_cast<uint64_t>(range(0, 64)) * 8ull;
        } else if (chance(50)) {
            desc.index_offset = next_u64();
        } else {
            desc.index_offset = range(0, 64);
        }
        desc.root_constant_offset = chance(50) ? RHI_BINDLESS_NO_ROOT_CONSTANT : next_u32();
        rhi_cmd_set_bindless_indices(cmd, chance(5) ? nullptr : &desc);
        check_error_known("cmd_set_bindless_indices");
    }

    void op_cmd_bind_resource() {
        rhi_cmd_t cmd = pick_maybe(commands_);
        rhi_resource_t resource = pick_maybe(resources_);
        const uint32_t binding = range(0, 8);
        const uint32_t which = range(0, 2);
        if (which == 0) {
            rhi_cmd_bind_texture(cmd, binding, resource);
        } else if (which == 1) {
            rhi_cmd_bind_sampler(cmd, binding, resource);
        } else {
            rhi_cmd_bind_buffer(cmd, binding, resource);
        }
        check_error_known("cmd_bind_resource");
    }

    void op_cmd_indirect() {
        rhi_cmd_t cmd = pick_maybe(commands_);
        rhi_resource_t commands = pick_maybe(resources_);
        rhi_resource_t count = chance(55) ? nullptr : pick_maybe(resources_);
        uint64_t commands_offset = chance(60) ? static_cast<uint64_t>(range(0, 64)) * 4ull
                                              : next_u64();
        uint64_t count_offset = chance(60) ? static_cast<uint64_t>(range(0, 16)) * 4ull
                                           : next_u64();
        uint32_t max_count = chance(80) ? range(0, 32) : next_u32();
        uint32_t command_type = chance(85) ? range(1, 2) : range(0, 8);
        rhi_cmd_execute_indirect(cmd, commands, commands_offset, count, count_offset, max_count,
                                 command_type);
        check_error_known("cmd_execute_indirect");
    }

    void op_cmd_timestamp() {
        rhi_cmd_t cmd = pick_maybe(commands_);
        rhi_query_pool_t pool = pick_maybe(pools_);
        rhi_cmd_write_timestamp(cmd, pool, next_u32());
        check_error_known("cmd_write_timestamp");
    }

    void op_cmd_markers() {
        rhi_cmd_t cmd = pick_maybe(commands_);
        const uint32_t name_index = next_u8() % std::size(kMarkerNames);
        const char* name = kMarkerNames[name_index];
        const uint32_t action = range(0, 2);
        if (action == 0) {
            rhi_cmd_begin_marker(cmd, name, next_u32());
        } else if (action == 1) {
            rhi_cmd_end_marker(cmd);
        } else {
            rhi_cmd_marker_msg(cmd, name, next_u32());
        }
        check_error_known("cmd_markers");
    }

    void op_cmd_perf() {
        rhi_cmd_t cmd = pick_maybe(commands_);
        rhi_query_pool_t pool = pick_maybe(pools_);
        if (chance(55) || scopes_.empty()) {
            rhi_perf_scope_t scope = rhi_cmd_perf_begin(
                cmd, kMarkerNames[next_u8() % std::size(kMarkerNames)], next_u32(),
                chance(20) ? nullptr : pool);
            check(scope.struct_size == sizeof(scope), "perf_begin struct_size");
            if (scopes_.size() < 32) {
                scopes_.push_back(scope);
            }
            check_error_known("perf_begin");
        } else {
            const size_t index = chance(70) ? scopes_.size() - 1 : (next_u32() % scopes_.size());
            rhi_perf_scope_t scope = scopes_[index];
            scopes_.erase(scopes_.begin() + static_cast<std::ptrdiff_t>(index));
            scope = rhi_cmd_perf_end(cmd, scope);
            check(scope.struct_size == sizeof(scope), "perf_end struct_size");
            check_error_known("perf_end");
        }
    }

    void op_queue_submit() {
        rhi_queue_t queue = pick_maybe(queues_);
        rhi_cmd_t cmd = pick_maybe(commands_);
        rhi_timeline_t tl = chance(55) ? pick_maybe(timelines_) : nullptr;
        const uint64_t signal_value = next_u64();
        const rhi_status_t status =
            call_status(rhi_queue_submit(queue, cmd, chance(5) ? nullptr : tl, signal_value),
                        "queue_submit");
        update_submit_track(queue, status);
        if (status == RHI_OK && tl != nullptr && contains(timelines_.live, tl) && chance(30)) {
            (void)rhi_timeline_wait_timeout(tl, signal_value, 1000000ull);
        }
    }

    void op_queue_submit_batch() {
        rhi_queue_t queue = pick_maybe(queues_);
        rhi_cmd_t cmds[4]{};
        const uint32_t count = range(0, 4);
        for (uint32_t i = 0; i < count; ++i) {
            cmds[i] = pick_maybe(commands_);
        }
        rhi_timeline_t tl = chance(55) ? pick_maybe(timelines_) : nullptr;
        const uint64_t signal_value = next_u64();
        const rhi_cmd_t* ptr = (chance(8) && count > 0) ? nullptr : cmds;
        const rhi_status_t status = call_status(
            rhi_queue_submit_batch(queue, ptr, count, chance(5) ? nullptr : tl, signal_value),
            "queue_submit_batch");
        if (status == RHI_OK) {
            check(count >= 1 && ptr != nullptr, "empty batch submitted successfully");
        }
        update_submit_track(queue, status);
    }

    void update_submit_track(rhi_queue_t queue, rhi_status_t status) {
        if (queue == nullptr || !contains(queues_.live, queue)) {
            return;
        }
        QueueTrack* track = find_queue_track(queue);
        if (track == nullptr) {
            return;
        }
        if (status == RHI_OK) {
            track->last_frame = track->last_frame == kNoFrame ? 0u : track->last_frame + 1u;
        }
        const uint32_t reported = rhi_queue_get_last_submitted_frame_index(queue);
        check(reported == track->last_frame, "last submitted frame index mismatch");
    }

    void op_queue_frame_stats() {
        rhi_queue_t queue = pick_maybe(queues_);
        const bool live = queue != nullptr && contains(queues_.live, queue);
        rhi_frame_stats_t stats{};
        stats.struct_size = chance(85) ? sizeof(stats) : range(0, 64);
        stats.frame_index = kNoFrame;
        uint32_t frame = next_u32();
        if (live && chance(70)) {
            QueueTrack* track = find_queue_track(queue);
            if (track != nullptr && track->last_frame != kNoFrame) {
                frame = chance(65) ? track->last_frame : range(0, track->last_frame + 2);
            }
        }
        rhi_frame_stats_t* out = chance(5) ? nullptr : &stats;
        rhi_queue_get_frame_stats(queue, frame, out);
        const rhi_status_t status = last_error_status();
        check_status(status, "queue_get_frame_stats");
        if (status == RHI_OK && out != nullptr) {
            check(stats.struct_size == sizeof(stats), "frame stats struct_size changed");
            check(stats.frame_index == frame, "frame stats returned wrong frame");
            check(stats.reserved[0] == 0 && stats.reserved[1] == 0, "frame stats reserved not zero");
        }
    }

    void op_query_pool_create() {
        trim_pools();
        rhi_query_pool_t pool = nullptr;
        rhi_status_t status = RHI_OK;
        if (chance(35)) {
            const uint32_t capacity = chance(85) ? range(1, 64) : next_u32();
            pool = rhi_query_pool_create(chance(3) ? nullptr : device_, capacity);
            status = pool != nullptr ? RHI_OK : last_error_status();
        } else {
            const uint32_t capacity = chance(80) ? range(1, 64) : next_u32();
            const uint32_t ring = chance(80) ? range(1, 5) : next_u32();
            rhi_query_pool_t* out = chance(5) ? nullptr : &pool;
            pool = reinterpret_cast<rhi_query_pool_t>(static_cast<uintptr_t>(0x1));
            status = call_status(
                rhi_query_pool_create_ex(chance(3) ? nullptr : device_, capacity, ring, out),
                "query_pool_create_ex");
            if (out == nullptr) {
                pool = nullptr;
            } else if (status != RHI_OK) {
                check(pool == reinterpret_cast<rhi_query_pool_t>(
                                   static_cast<uintptr_t>(0x1)),
                      "failed create_ex modified out");
                pool = nullptr;
            }
        }
        check_status(status, "query_pool_create");
        if (pool != nullptr) {
            check(pool != reinterpret_cast<rhi_query_pool_t>(
                               static_cast<uintptr_t>(0x1)),
                  "create returned sentinel");
            add_live(pools_, pool, cleanup_pools_);
        }
    }

    void destroy_pool_handle(rhi_query_pool_t pool) {
        if (pool == nullptr) {
            return;
        }
        const bool was_live = contains(pools_.live, pool);
        rhi_query_pool_destroy(pool);
        check_error_known("query_pool_destroy");
        if (was_live) {
            detach_live(pools_, pool);
            remember_stale(pools_, pool);
        }
    }

    void op_query_pool_destroy() {
        rhi_query_pool_t pool =
            chance(75) && !pools_.live.empty() ? pick(pools_.live) : pick_maybe(pools_);
        if (pool != nullptr && contains(pools_.live, pool)) {
            destroy_pool_handle(pool);
        } else {
            rhi_query_pool_destroy(pool);
            check_error_known("query_pool_destroy(stale/null)");
        }
    }

    void op_query_pool_begin() {
        rhi_query_pool_t pool = pick_maybe(pools_);
        const bool live = pool != nullptr && contains(pools_.live, pool);
        uint32_t base = 0xDEADBEEFu;
        const uint32_t frame = range(0, 64);
        uint32_t* out = chance(5) ? nullptr : &base;
        const rhi_status_t status =
            call_status(rhi_query_pool_begin_frame(pool, frame, out), "query_pool_begin_frame");
        if (status == RHI_OK && live && out != nullptr) {
            uint32_t seg_base = 0xDEADBEEFu;
            uint32_t seg_count = 0;
            const rhi_status_t seg_status = call_status(
                rhi_query_pool_get_segment(pool, frame, &seg_base, &seg_count),
                "query_pool_get_segment");
            check(seg_status == RHI_OK, "segment lookup failed right after begin_frame");
            check(seg_base == base, "segment base mismatch");
            check(seg_count > 0, "segment count is zero");
        } else if (status != RHI_OK && out != nullptr) {
            check(base == 0xDEADBEEFu, "failed begin_frame wrote out_base");
        }
        if (chance(25)) {
            uint32_t base2 = 0;
            uint32_t count2 = 0;
            call_status(rhi_query_pool_get_segment(pool, range(0, 64), &base2, &count2),
                        "query_pool_get_segment(random)");
        }
    }

    void op_query_pool_resolve() {
        rhi_query_pool_t pool = pick_maybe(pools_);
        rhi_timestamp_readback_t rb{};
        const uint32_t start = chance(70) ? range(0, 32) : next_u32();
        const uint32_t count = chance(70) ? range(0, 16) : next_u32();
        rb = rhi_query_pool_resolve(pool, start, count);
        if (rb.count > 0) {
            check(rb.values != nullptr && rb.available != nullptr,
                  "resolve returned count without buffers");
            if (rb.values != nullptr && rb.available != nullptr) {
                uint64_t sink = 0;
                for (uint32_t i = 0; i < rb.count; ++i) {
                    sink ^= rb.values[i] ^ rb.available[i];
                }
                (void)sink;
            }
        } else {
            check(rb.values == nullptr && rb.available == nullptr,
                  "empty resolve returned non-null buffers");
            check_status(last_error_status(), "query_pool_resolve failure");
        }
        rhi_timestamp_readback_release(rb);
        // Releasing a zero readback must be a no-op.
        rhi_timestamp_readback_release(rhi_timestamp_readback_t{nullptr, nullptr, 0});
    }

    void op_structured_submit() {
        rhi_queue_t queue = rhi_queue_create(device_, RHI_QUEUE_GRAPHICS);
        if (queue == nullptr) {
            return;
        }
        rhi_timeline_t tl = rhi_timeline_create(device_, 0);
        rhi_cmd_t cmd = rhi_cmd_create(device_, RHI_QUEUE_GRAPHICS);
        if (tl == nullptr || cmd == nullptr) {
            rhi_cmd_destroy(cmd);
            rhi_timeline_destroy(tl);
            rhi_queue_destroy(queue);
            return;
        }
        check(rhi_cmd_begin(cmd) == RHI_OK, "structured begin failed");
        rhi_barrier_desc_t barrier{};
        barrier.struct_size = sizeof(barrier);
        barrier.before_stage_mask = RHI_STAGE_TRANSFER;
        barrier.before_access_mask = RHI_ACCESS_TRANSFER_WRITE;
        barrier.after_stage_mask = RHI_STAGE_ALL_COMMANDS;
        barrier.after_access_mask = RHI_ACCESS_MEMORY_READ;
        rhi_cmd_barrier_enhanced(cmd, &barrier, 1);
        const char* name = kMarkerNames[next_u8() % std::size(kMarkerNames)];
        rhi_cmd_begin_marker(cmd, name, next_u32());
        rhi_cmd_marker_msg(cmd, name, next_u32());
        rhi_cmd_end_marker(cmd);
        const rhi_status_t end_status = rhi_cmd_end(cmd);
        check(end_status == RHI_OK, "structured cmd_end failed");
        uint64_t value = rhi_timeline_get_value(tl) + 1;
        const rhi_status_t submit_status = rhi_queue_submit(queue, cmd, tl, value);
        check(submit_status == RHI_OK, "structured submit failed");
        if (submit_status == RHI_OK) {
            check(rhi_queue_get_last_submitted_frame_index(queue) == 0,
                  "structured first frame index is not 0");
            const rhi_status_t wait_status = rhi_timeline_wait_timeout(tl, value, 100000000ull);
            check(wait_status == RHI_OK, "structured timeline wait failed");
            check(rhi_timeline_get_value(tl) >= value, "GPU timeline did not advance");
            rhi_frame_stats_t stats{};
            stats.struct_size = sizeof(stats);
            rhi_queue_get_frame_stats(queue, 0, &stats);
            check(rhi_get_last_error(nullptr, 0) == RHI_OK, "structured frame stats missing");
            check(stats.frame_index == 0 && stats.barriers == 1 && stats.markers >= 2,
                  "structured frame stats counts wrong");
            check(rhi_cmd_reset(cmd) == RHI_OK, "structured reset after wait failed");
        }
        rhi_cmd_destroy(cmd);
        rhi_timeline_destroy(tl);
        rhi_queue_destroy(queue);
    }

    void op_structured_perf() {
        rhi_queue_t queue = rhi_queue_create(device_, RHI_QUEUE_GRAPHICS);
        if (queue == nullptr) {
            return;
        }
        rhi_timeline_t tl = rhi_timeline_create(device_, 0);
        rhi_cmd_t cmd = rhi_cmd_create(device_, RHI_QUEUE_GRAPHICS);
        rhi_query_pool_t pool = nullptr;
        if (tl == nullptr || cmd == nullptr ||
            rhi_query_pool_create_ex(device_, 32, 3, &pool) != RHI_OK || pool == nullptr) {
            rhi_query_pool_destroy(pool);
            rhi_cmd_destroy(cmd);
            rhi_timeline_destroy(tl);
            rhi_queue_destroy(queue);
            return;
        }
        uint32_t base = 0;
        const rhi_status_t begin_frame_status = rhi_query_pool_begin_frame(pool, 0, &base);
        check(begin_frame_status == RHI_OK, "structured pool begin_frame failed");
        check(rhi_cmd_begin(cmd) == RHI_OK, "structured perf cmd_begin failed");
        rhi_perf_scope_t outer = rhi_cmd_perf_begin(cmd, "outer", 0x112233u, pool);
        check(outer.begin_index == base, "structured outer begin_index wrong");
        rhi_perf_scope_t inner = rhi_cmd_perf_begin(cmd, "inner", 0x445566u, pool);
        check(inner.begin_index == base + 1u, "structured inner begin_index wrong");
        inner = rhi_cmd_perf_end(cmd, inner);
        check(inner.end_index == base + 2u, "structured inner end_index wrong");
        outer = rhi_cmd_perf_end(cmd, outer);
        check(outer.end_index == base + 3u, "structured outer end_index wrong");
        check(rhi_cmd_end(cmd) == RHI_OK, "structured perf cmd_end failed");
        const uint64_t value = 1;
        check(rhi_queue_submit(queue, cmd, tl, value) == RHI_OK, "structured perf submit failed");
        check(rhi_timeline_wait_timeout(tl, value, 100000000ull) == RHI_OK,
              "structured perf timeline wait failed");
        rhi_timestamp_readback_t rb = rhi_query_pool_resolve(pool, base, 4);
        check(rb.count == 4, "structured resolve failed");
        if (rb.count == 4) {
            check(rb.values != nullptr && rb.available != nullptr, "structured rb buffers null");
            for (uint32_t i = 0; i < rb.count; ++i) {
                check(rb.available[i] == 1, "structured timestamp unavailable");
            }
        }
        rhi_timestamp_readback_release(rb);
        check(rhi_cmd_reset(cmd) == RHI_OK, "structured perf reset failed");
        rhi_query_pool_destroy(pool);
        rhi_cmd_destroy(cmd);
        rhi_timeline_destroy(tl);
        rhi_queue_destroy(queue);
    }

    void cleanup() {
        scopes_.clear();
        for (rhi_cmd_t cmd : cleanup_commands_) {
            rhi_cmd_destroy(cmd);
        }
        for (rhi_video_frame_t frame : cleanup_frames_) {
            rhi_video_frame_destroy(frame);
        }
        for (rhi_query_pool_t pool : cleanup_pools_) {
            rhi_query_pool_destroy(pool);
        }
        for (rhi_queue_t queue : cleanup_queues_) {
            rhi_queue_destroy(queue);
        }
        for (rhi_resource_t resource : cleanup_resources_) {
            rhi_resource_destroy(resource);
        }
        for (rhi_memory_t memory : cleanup_memories_) {
            rhi_memory_destroy(memory);
        }
        for (rhi_timeline_t tl : cleanup_timelines_) {
            rhi_timeline_destroy(tl);
        }
    }

    rhi_device_t device_{nullptr};
    const uint8_t* data_{nullptr};
    size_t size_{0};
    size_t pos_{0};
    bool memory_mode_{false};
    uint64_t rng_state_{0};
    FuzzConfig config_{};

    HandlePool<rhi_resource_t> resources_{};
    HandlePool<rhi_memory_t> memories_{};
    HandlePool<rhi_timeline_t> timelines_{};
    HandlePool<rhi_queue_t> queues_{};
    HandlePool<rhi_cmd_t> commands_{};
    HandlePool<rhi_query_pool_t> pools_{};
    HandlePool<rhi_video_frame_t> frames_{};

    std::vector<void*> all_live_{};
    std::vector<rhi_resource_t> cleanup_resources_{};
    std::vector<rhi_memory_t> cleanup_memories_{};
    std::vector<rhi_timeline_t> cleanup_timelines_{};
    std::vector<rhi_queue_t> cleanup_queues_{};
    std::vector<rhi_cmd_t> cleanup_commands_{};
    std::vector<rhi_query_pool_t> cleanup_pools_{};
    std::vector<rhi_video_frame_t> cleanup_frames_{};

    std::vector<QueueTrack> queue_tracks_{};
    std::vector<rhi_perf_scope_t> scopes_{};
    std::unordered_map<rhi_timeline_t, uint64_t> timeline_seen_{};

    uint32_t steps_{0};
    uint32_t failures_{0};
    const char* current_op_{"none"};
    std::string first_failure_{};
};

}  // namespace

FuzzSession::FuzzSession(uint32_t flags) {
    rhi_device_desc_t desc{};
    desc.struct_size = sizeof(desc);
    desc.backend = RHI_BACKEND_VULKAN;
    desc.flags = flags;
    desc.adapter_index = 0;
    desc.app_name = "rookie_rhi_fuzzletest";
    device_ = rhi_device_create(&desc);
    if (device_ == nullptr) {
        char buf[512] = {};
        rhi_get_last_error(buf, sizeof(buf));
        error_ = buf;
    }
}

FuzzSession::~FuzzSession() {
    if (device_ != nullptr) {
        rhi_device_destroy(device_);
        device_ = nullptr;
    }
}

FuzzResult FuzzSession::run_bytes(const uint8_t* data, size_t size, FuzzConfig config) {
    FuzzResult result;
    if (device_ == nullptr) {
        result.skipped = true;
        result.first_failure = error_;
        return result;
    }
    Runner runner(device_, data, size, 0, true, config);
    return runner.run();
}

FuzzResult FuzzSession::run_seed(uint64_t seed, FuzzConfig config) {
    FuzzResult result;
    if (device_ == nullptr) {
        result.skipped = true;
        result.first_failure = error_;
        return result;
    }
    Runner runner(device_, nullptr, 0, seed, false, config);
    return runner.run();
}

}  // namespace rhi_fuzz
