#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "error/result.h"
#include "error/status.h"
#include "rhi_c.h"

namespace rookie::rhi {

struct BackendCaps {
    uint32_t bindless{0};
    uint32_t modern{0};
    uint32_t subgroup{0};
    uint32_t timestamp{0};
    uint32_t external{0};
    uint32_t indirect{0};
    uint32_t queue_caps{0};
    double timestamp_period_ns{0.0};
    uint32_t subgroup_min{0};
    uint32_t subgroup_max{0};
    uint32_t subgroup_preferred{0};
    uint32_t bindless_limit[5]{};
};

struct BackendDeviceInfo {
    uint32_t vendor_id{0};
    uint32_t device_id{0};
    uint32_t api_version{0};
    uint32_t driver_version{0};
    std::string driver_name;
    std::string driver_info;
};

struct BackendMemoryRequirements {
    uint64_t size{0};
    uint64_t alignment{1};
    uint32_t memory_type{0};
};

struct BackendTimestampResult {
    std::vector<uint64_t> values;
    std::vector<uint8_t> available;
};

struct BackendBarrierOp {
    uint32_t before_stage{0};
    uint32_t before_access{0};
    uint32_t after_stage{0};
    uint32_t after_access{0};
    uint32_t new_layout{RHI_LAYOUT_UNDEFINED};
    uint32_t old_layout{RHI_LAYOUT_UNDEFINED};
    uint32_t resource_kind{RHI_RESOURCE_UNKNOWN};
    uint32_t src_queue_family{0xFFFFFFFFu};
    uint32_t dst_queue_family{0xFFFFFFFFu};
    uint32_t base_mip_level{0};
    uint32_t level_count{0};
    uint32_t base_array_layer{0};
    uint32_t layer_count{0};
    uint64_t buffer_offset{0};
    uint64_t buffer_size{0};
    class BackendResource* resource{nullptr};
};

class BackendMemory {
public:
    virtual ~BackendMemory() = default;
    [[nodiscard]] virtual uint64_t size() const = 0;
    [[nodiscard]] virtual uint32_t memory_type() const = 0;
    [[nodiscard]] virtual uint32_t flags() const = 0;
};

class BackendResource {
public:
    virtual ~BackendResource() = default;
    [[nodiscard]] virtual uint32_t kind() const = 0;
    [[nodiscard]] virtual rhi_resource_info_t info() const = 0;
    virtual base::Status map(uint64_t offset, uint64_t size, void** out_ptr) = 0;
    virtual void unmap() = 0;
    virtual base::Status bindless_write(uint32_t slot, uint32_t kind) = 0;
    virtual base::Status export_external(uint32_t handle_type,
                                         rhi_external_memory_desc_t* out) = 0;
};

class BackendPipeline {
public:
    virtual ~BackendPipeline() = default;
    [[nodiscard]] virtual bool is_compute() const = 0;
    [[nodiscard]] virtual uint32_t color_format() const = 0;
    [[nodiscard]] virtual uint32_t push_constant_size() const = 0;
    [[nodiscard]] virtual uint32_t push_constant_stages() const = 0;
};

class BackendTimeline {
public:
    virtual ~BackendTimeline() = default;
    [[nodiscard]] virtual uint64_t value() const = 0;
    virtual base::Status signal_cpu(uint64_t value) = 0;
    virtual base::Status wait_cpu(uint64_t value, uint64_t timeout_ns) = 0;
    virtual base::Status export_external(uint32_t handle_type,
                                         rhi_external_timeline_desc_t* out) = 0;
};

class BackendCommandList;

class BackendQueue {
public:
    virtual ~BackendQueue() = default;
    virtual base::Status submit(const std::vector<BackendCommandList*>& cmds,
                                BackendTimeline* timeline, uint64_t signal_value) = 0;
    [[nodiscard]] virtual bool is_idle() const = 0;
    virtual void wait_idle() = 0;
    virtual void poll_completed() = 0;
    [[nodiscard]] virtual uint32_t family_index() const = 0;
};

class BackendQueryPool {
public:
    virtual ~BackendQueryPool() = default;
    virtual void reset_segment(uint32_t base, uint32_t count) = 0;
    virtual BackendTimestampResult resolve(uint32_t start, uint32_t count) = 0;
};

class BackendCommandList {
public:
    virtual ~BackendCommandList() = default;
    virtual base::Status begin() = 0;
    virtual base::Status end() = 0;
    virtual base::Status reset() = 0;
    virtual void wait_timeline(BackendTimeline* timeline, uint64_t value) = 0;
    virtual void signal_timeline(BackendTimeline* timeline, uint64_t value) = 0;
    virtual void barrier(const BackendBarrierOp& op) = 0;
    virtual void set_bindless_indices(BackendResource* index_buffer, uint64_t offset,
                                      uint32_t root_constant_offset) = 0;
    virtual void bind_texture(uint32_t slot, BackendResource* resource) = 0;
    virtual void bind_sampler(uint32_t slot, BackendResource* resource) = 0;
    virtual void bind_buffer(uint32_t slot, BackendResource* resource) = 0;
    virtual base::Status execute_indirect(BackendResource* commands, uint64_t commands_offset,
                                          BackendResource* count, uint64_t count_offset,
                                          uint32_t max_count, uint32_t command_type) = 0;
    virtual void write_timestamp(BackendQueryPool* pool, uint32_t index) = 0;
    virtual void begin_marker(const char* name, uint32_t color) = 0;
    virtual void end_marker() = 0;
    virtual void marker_msg(const char* msg, uint32_t color) = 0;
    virtual void begin_render(BackendResource* color_texture, BackendResource* depth_texture,
                              uint32_t load_op, const float clear_color[4], uint32_t depth_load_op,
                              float clear_depth, uint32_t clear_stencil, uint32_t width,
                              uint32_t height) = 0;
    virtual void end_render() = 0;
    virtual void set_viewport(const rhi_viewport_t& viewport) = 0;
    virtual void set_scissor(const rhi_scissor_t& scissor) = 0;
    virtual void bind_pipeline(BackendPipeline* pipeline) = 0;
    virtual void bind_vertex_buffer(BackendResource* buffer, uint64_t offset) = 0;
    virtual void bind_index_buffer(BackendResource* buffer, uint64_t offset,
                                   uint32_t index_type) = 0;
    virtual void push_constants(uint32_t stage_mask, uint32_t offset, uint32_t size,
                                const void* data) = 0;
    virtual void draw(uint32_t vertex_count, uint32_t instance_count, uint32_t first_vertex,
                      uint32_t first_instance) = 0;
    virtual void draw_indexed(uint32_t index_count, uint32_t instance_count, uint32_t first_index,
                              int32_t vertex_offset, uint32_t first_instance) = 0;
    virtual base::Status dispatch(uint32_t group_count_x, uint32_t group_count_y,
                                  uint32_t group_count_z) = 0;
    virtual void copy_texture_to_buffer(BackendResource* texture, BackendResource* buffer,
                                        uint64_t buffer_offset) = 0;
};

class BackendDevice {
public:
    virtual ~BackendDevice() = default;
    [[nodiscard]] virtual const std::string& name() const = 0;
    [[nodiscard]] virtual uint32_t backend() const = 0;
    [[nodiscard]] virtual const BackendCaps& caps() const = 0;
    [[nodiscard]] virtual BackendDeviceInfo info() const = 0;
    virtual base::Status get_subgroup_size(uint32_t shader_stage, uint32_t* min_size,
                                           uint32_t* max_size, uint32_t* preferred_size) = 0;

    virtual base::Result<BackendMemoryRequirements> texture_memory_requirements(
        const rhi_texture_desc_t& desc) = 0;
    virtual base::Result<BackendMemoryRequirements> buffer_memory_requirements(
        const rhi_buffer_desc_t& desc) = 0;

    virtual base::Result<std::unique_ptr<BackendResource>> create_texture(
        const rhi_texture_desc_t& desc, BackendMemory* alias_memory, uint64_t offset) = 0;
    virtual base::Result<std::unique_ptr<BackendResource>> create_buffer(
        const rhi_buffer_desc_t& desc, BackendMemory* alias_memory, uint64_t offset) = 0;
    virtual base::Result<std::unique_ptr<BackendResource>> create_sampler(
        const rhi_sampler_desc_t& desc) = 0;
    virtual base::Result<std::unique_ptr<BackendResource>> import_texture(
        const rhi_external_memory_desc_t& desc, uint32_t usage, uint32_t color_space) = 0;

    virtual base::Result<std::unique_ptr<BackendMemory>> create_memory(
        const rhi_memory_desc_t& desc) = 0;
    virtual void make_aliasable(BackendMemory* memory, uint64_t offset, uint64_t size) = 0;

    virtual base::Result<std::unique_ptr<BackendTimeline>> create_timeline(uint64_t initial_value) = 0;
    virtual base::Result<std::unique_ptr<BackendTimeline>> import_timeline(
        const rhi_external_timeline_desc_t& desc) = 0;

    virtual base::Result<std::unique_ptr<BackendQueue>> create_queue(uint32_t queue_type,
                                                                      uint32_t queue_id) = 0;
    virtual base::Result<std::unique_ptr<BackendCommandList>> create_command_list(
        uint32_t queue_type) = 0;
    virtual base::Result<std::unique_ptr<BackendQueryPool>> create_query_pool(uint32_t capacity) = 0;
    virtual base::Result<std::unique_ptr<BackendPipeline>> create_pipeline(
        const rhi_pipeline_desc_t& desc) = 0;
    virtual base::Result<std::unique_ptr<BackendPipeline>> create_compute_pipeline(
        const rhi_compute_pipeline_desc_t& desc) = 0;
    virtual void wait_idle() = 0;
};

}  // namespace rookie::rhi
