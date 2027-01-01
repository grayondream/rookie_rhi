#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

#include "backend.h"
#include "rhi_c.h"
#include "rhi_status_bridge.h"

struct HandleToken {
    rhi_device* device{nullptr};
    uint32_t index{0};
    uint32_t generation{0};
    std::atomic<bool> alive{false};
    uint64_t magic{0};

    HandleToken() = default;
    HandleToken(const HandleToken& other)
        : device(other.device),
          index(other.index),
          generation(other.generation),
          alive(other.alive.load(std::memory_order_relaxed)),
          magic(other.magic) {}
    HandleToken& operator=(const HandleToken& other) {
        if (this != &other) {
            device = other.device;
            index = other.index;
            generation = other.generation;
            alive.store(other.alive.load(std::memory_order_relaxed), std::memory_order_relaxed);
            magic = other.magic;
        }
        return *this;
    }
};

struct rhi_resource {
    HandleToken token;
};
struct rhi_memory {
    HandleToken token;
};
struct rhi_timeline {
    HandleToken token;
};
struct rhi_queue {
    HandleToken token;
};
struct rhi_cmd {
    HandleToken token;
};
struct rhi_query_pool {
    HandleToken token;
};
struct rhi_video_frame {
    HandleToken token;
};
struct rhi_pipeline {
    HandleToken token;
};
struct rhi_shader {
    HandleToken token;
};

namespace rookie::rhi {

constexpr uint32_t kInvalidIndex = 0xFFFFFFFFu;
constexpr uint32_t kInvalidTimestampIndex = 0xFFFFFFFFu;
constexpr uint32_t kFrameStatsRingDepth = 8;

constexpr uint64_t kMagicResource = 0x5248495253524331ull;
constexpr uint64_t kMagicMemory = 0x5248494D454D4F31ull;
constexpr uint64_t kMagicTimeline = 0x52484954494D4531ull;
constexpr uint64_t kMagicQueue = 0x5248495155455531ull;
constexpr uint64_t kMagicCommand = 0x524849434D444C31ull;
constexpr uint64_t kMagicQueryPool = 0x52484951504F4F31ull;
constexpr uint64_t kMagicVideoFrame = 0x5248495646524D31ull;
constexpr uint64_t kMagicPipeline = 0x5248495049504531ull;
constexpr uint64_t kMagicShader = 0x5248495348445231ull;

struct ResourceSlot {
    bool live{false};
    uint32_t generation{1};
    rhi_resource_t handle{nullptr};
    std::shared_ptr<BackendResource> impl;
    uint32_t kind{RHI_RESOURCE_UNKNOWN};
    uint64_t size_bytes{0};
    uint32_t format{0};
    uint32_t width{0};
    uint32_t height{0};
    uint32_t depth{0};
    uint32_t plane_group{0};
    uint32_t usage{0};
    uint32_t flags{0};
    bool is_buffer{false};
    bool is_texture{false};
    bool is_sampler{false};
    uint32_t mip_levels{1};
    uint32_t array_layers{1};
    uint32_t layout{RHI_LAYOUT_UNDEFINED};
    std::vector<uint32_t> subresource_layouts;
    uint32_t bindless_handles[5]{};
    bool alias_memory{false};
    uint32_t memory_index{kInvalidIndex};
    uint64_t memory_offset{0};
};

struct BindlessSlot {
    bool used{false};
    uint32_t generation{1};
    uint32_t kind{0};
    uint32_t resource_index{kInvalidIndex};
    uint32_t resource_generation{0};
};

struct MemorySlot {
    bool live{false};
    uint32_t generation{1};
    std::shared_ptr<BackendMemory> impl;
    uint64_t size{0};
    uint32_t memory_type{0};
    uint32_t flags{0};
    uint32_t alias_count{0};
};

struct TimelineSlot {
    bool live{false};
    uint32_t generation{1};
    std::shared_ptr<BackendTimeline> impl;
    std::atomic<uint32_t> last_queue_index{0xFFFFFFFFu};
    std::atomic<uint32_t> last_queue_generation{0};
};

struct FrameStatsEntry {
    bool valid{false};
    uint32_t frame_index{0};
    rhi_frame_stats_t stats{};
};

struct QueueSlot {
    bool live{false};
    uint32_t generation{1};
    uint32_t id{0};
    uint32_t queue_type{0};
    std::shared_ptr<BackendQueue> impl;
    std::atomic<uint32_t> last_frame_index{0xFFFFFFFFu};
    std::atomic<uint64_t> pending_wait_ns{0};
    std::mutex stats_mutex;
    std::array<FrameStatsEntry, kFrameStatsRingDepth> stats{};
    uint64_t last_submit_ns{0};
    bool has_submitted{false};
};

struct SegmentState {
    enum class State { kFree, kRecording, kSubmitted, kResolved };
    State state{State::kFree};
    uint32_t frame_index{0};
    bool reused{false};
    bool submitted{false};
    uint32_t used_count{0};
};

struct QueryPoolSlot {
    bool live{false};
    uint32_t generation{1};
    rhi_query_pool_t handle{nullptr};
    std::shared_ptr<BackendQueryPool> impl;
    uint32_t capacity{0};
    uint32_t ring_depth{0};
    uint32_t seg_size{0};
    std::vector<SegmentState> segments;
    std::vector<uint8_t> resolved_flags;
    uint32_t bound_queue_index{0xFFFFFFFFu};
    uint32_t bound_queue_generation{0};
    bool has_active{false};
    uint32_t active_segment{0};
    uint32_t active_frame_index{0};
    uint32_t active_base{0};
    uint32_t cursor{0};
    bool has_begun{false};
    uint32_t latest_frame_index{0};
};

struct PipelineSlot {
    bool live{false};
    uint32_t generation{1};
    std::shared_ptr<BackendPipeline> impl;
    bool is_compute{false};
    uint32_t color_format{0};
    uint32_t depth_format{0};
    uint32_t push_constant_size{0};
    uint32_t push_constant_stages{0};
    uint32_t reflect_bindless_texture_count{0};
    uint32_t reflect_bindless_sampler_count{0};
    uint32_t reflect_bindless_buffer_count{0};
    uint32_t reflect_bindless_storage_count{0};
    uint32_t reflect_flags{0};
};

struct CommandLayoutState {
    rhi_resource_t handle{nullptr};
    uint32_t slot_index{0xFFFFFFFFu};
    uint32_t generation{0};
    std::vector<uint32_t> base_layouts;
    std::vector<uint32_t> current_layouts;
};

struct QueryPoolUse {
    rhi_query_pool_t handle{nullptr};
    uint32_t pool_index{0xFFFFFFFFu};
    uint32_t segment_index{0};
};

struct CommandSlot {
    enum class State { kCreated, kRecording, kClosed, kSubmitted, kPoisoned };
    bool live{false};
    uint32_t generation{1};
    State state{State::kCreated};
    uint32_t queue_type{0};
    std::unique_ptr<BackendCommandList> impl;
    bool has_error{false};
    base::Status first_error{};
    uint32_t marker_depth{0};
    std::vector<rhi_perf_scope_t> scope_stack;
    uint64_t record_start_ns{0};
    uint64_t record_ns{0};
    uint32_t draw_calls{0};
    uint32_t dispatches{0};
    uint32_t barriers{0};
    uint32_t bindless_binds{0};
    uint32_t markers{0};
    uint32_t timestamp_writes{0};
    std::vector<QueryPoolUse> query_pool_uses;
    std::vector<rhi_query_pool_t> query_pool_refs;
    std::vector<std::shared_ptr<BackendQueryPool>> query_pool_keepalive;
    std::vector<rhi_timeline_t> timeline_refs;
    std::vector<std::shared_ptr<BackendTimeline>> timeline_keepalive;
    std::vector<rhi_pipeline_t> pipeline_refs;
    std::vector<std::shared_ptr<BackendPipeline>> pipeline_keepalive;
    std::vector<rhi_resource_t> resource_refs;
    std::vector<std::shared_ptr<BackendResource>> resource_keepalive;
    std::vector<CommandLayoutState> layout_states;
    bool in_render{false};
    rhi_pipeline_t bound_pipeline{nullptr};
    uint32_t render_color_format{0};
    uint32_t render_depth_format{0};
    bool has_last_queue{false};
    uint32_t last_queue_index{0};
    uint32_t last_queue_generation{0};
    uint32_t submit_frame_index{0};
};

struct VideoFrameSlot {
    bool live{false};
    uint32_t generation{1};
    std::vector<rhi_resource_t> planes;
    rhi_video_frame_info_t info{};
};

struct DeferredBindlessRelease {
    uint32_t bindless_slot{0};
    uint32_t kind{0};
};

struct DeferredRelease {
    std::shared_ptr<BackendResource> resource;
    std::vector<DeferredBindlessRelease> bindless;
};

struct ShaderSlot {
    bool live{false};
    uint32_t generation{1};
    std::vector<uint32_t> spirv;
    uint32_t cache_hit{0};
    std::string cache_key;
    std::string cache_path;
    std::string compiler_version;
};



}  // namespace rookie::rhi

struct rhi_device {
    uint64_t magic{0};
    std::atomic<bool> alive{false};
    std::string name{};
    uint32_t backend{0};
    uint32_t flags{0};
    std::unique_ptr<rookie::rhi::BackendDevice> impl;
    rookie::rhi::BackendCaps caps{};

    std::vector<rookie::rhi::ResourceSlot> resources;
    std::deque<rhi_resource> resource_tokens;
    std::vector<rookie::rhi::MemorySlot> memories;
    std::deque<rhi_memory> memory_tokens;
    std::deque<rookie::rhi::TimelineSlot> timelines;
    std::deque<rhi_timeline> timeline_tokens;
    std::deque<rookie::rhi::QueueSlot> queues;
    std::deque<rhi_queue> queue_tokens;
    std::vector<rookie::rhi::CommandSlot> commands;
    std::deque<rhi_cmd> command_tokens;
    std::vector<rookie::rhi::QueryPoolSlot> query_pools;
    std::deque<rhi_query_pool> query_pool_tokens;
    std::vector<rookie::rhi::VideoFrameSlot> video_frames;
    std::deque<rhi_video_frame> video_frame_tokens;
    std::vector<rookie::rhi::PipelineSlot> pipelines;
    std::deque<rhi_pipeline> pipeline_tokens;
    std::vector<rookie::rhi::ShaderSlot> shaders;
    std::deque<rhi_shader> shader_tokens;

    std::vector<rookie::rhi::BindlessSlot> bindless_slots;
    uint32_t bindless_count[5]{};
    uint32_t next_queue_id{1};
    uint32_t next_plane_group{1};
    std::vector<rookie::rhi::DeferredRelease> deferred_releases;
    std::vector<std::shared_ptr<rookie::rhi::BackendPipeline>> deferred_pipelines;
    std::vector<std::shared_ptr<rookie::rhi::BackendTimeline>> deferred_timelines;
    std::mutex mutex;
};

namespace rookie::rhi {

enum class HandleCheck { kOk, kNull, kStale };

inline bool device_alive(rhi_device* device) noexcept {
    return device != nullptr && device->alive.load(std::memory_order_acquire);
}

template <typename Handle>
constexpr uint64_t handle_magic() noexcept {
    if constexpr (std::is_same_v<Handle, rhi_resource>) {
        return kMagicResource;
    } else if constexpr (std::is_same_v<Handle, rhi_memory>) {
        return kMagicMemory;
    } else if constexpr (std::is_same_v<Handle, rhi_timeline>) {
        return kMagicTimeline;
    } else if constexpr (std::is_same_v<Handle, rhi_queue>) {
        return kMagicQueue;
    } else if constexpr (std::is_same_v<Handle, rhi_cmd>) {
        return kMagicCommand;
    } else if constexpr (std::is_same_v<Handle, rhi_query_pool>) {
        return kMagicQueryPool;
    } else if constexpr (std::is_same_v<Handle, rhi_video_frame>) {
        return kMagicVideoFrame;
    } else if constexpr (std::is_same_v<Handle, rhi_pipeline>) {
        return kMagicPipeline;
    } else if constexpr (std::is_same_v<Handle, rhi_shader>) {
        return kMagicShader;
    } else {
        return 0;
    }
}

template <typename Handle, typename Container>
HandleCheck check_handle(Handle* handle, Container& slots,
                         typename Container::value_type** out) {
    using Slot = typename Container::value_type;
    if (handle == nullptr) {
        return HandleCheck::kNull;
    }
    if (handle->token.magic != handle_magic<Handle>()) {
        return HandleCheck::kStale;
    }
    rhi_device* device = handle->token.device;
    if (!device_alive(device) ||
        !handle->token.alive.load(std::memory_order_relaxed)) {
        return HandleCheck::kStale;
    }
    if (handle->token.index >= slots.size()) {
        return HandleCheck::kStale;
    }
    Slot& slot = slots[handle->token.index];
    if (!slot.live || slot.generation != handle->token.generation) {
        return HandleCheck::kStale;
    }
    *out = &slot;
    return HandleCheck::kOk;
}

template <typename Handle>
rhi_device* handle_device_or_null(Handle* handle) noexcept {
    if (handle == nullptr) {
        return nullptr;
    }
    if (handle->token.magic != handle_magic<Handle>()) {
        return nullptr;
    }
    rhi_device* device = handle->token.device;
    if (!device_alive(device) ||
        !handle->token.alive.load(std::memory_order_relaxed)) {
        return nullptr;
    }
    return device;
}

rhi_device* register_device(std::unique_ptr<rhi_device> device);
void unregister_device(rhi_device* device);

uint64_t now_ns();
void drain_deferred_releases(rhi_device* device);
void record_command_error(rhi_device* device, CommandSlot* cmd, const base::Status& status);
void set_last_error_for_check(HandleCheck check, const char* what);

void retain_command_resource(CommandSlot* cmd, rhi_resource_t handle, ResourceSlot& slot);
void retain_command_timeline(CommandSlot* cmd, rhi_timeline_t handle, TimelineSlot& slot);
uint32_t command_resource_layout(const CommandSlot* cmd, rhi_resource_t handle,
                                 const ResourceSlot& slot);
uint32_t resource_subresource_count(const ResourceSlot& slot);
void initialize_resource_subresources(ResourceSlot& slot, uint32_t mip_levels, uint32_t array_layers);
bool transition_command_layout_range(rhi_device* device, CommandSlot* cmd, rhi_resource_t handle,
                                     ResourceSlot* slot, uint32_t base_mip, uint32_t level_count,
                                     uint32_t base_layer, uint32_t layer_count,
                                     uint32_t new_layout, uint32_t* out_old_layout,
                                     base::Status* out_error);

}  // namespace rookie::rhi
