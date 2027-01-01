#ifndef RHI_COMMAND_H
#define RHI_COMMAND_H

#include "rhi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum rhi_queue_type_t {
    RHI_QUEUE_GRAPHICS = 0,
    RHI_QUEUE_COMPUTE = 1,
    RHI_QUEUE_TRANSFER = 2,
} rhi_queue_type_t;

RHI_API rhi_queue_t rhi_queue_create(rhi_device_t device, uint32_t queue_type);
RHI_API void rhi_queue_destroy(rhi_queue_t queue);
RHI_API uint32_t rhi_queue_get_id(rhi_queue_t queue);

RHI_API rhi_cmd_t rhi_cmd_create(rhi_device_t device, uint32_t queue_type);
RHI_API void rhi_cmd_destroy(rhi_cmd_t cmd);
RHI_API rhi_status_t rhi_cmd_begin(rhi_cmd_t cmd);
RHI_API rhi_status_t rhi_cmd_end(rhi_cmd_t cmd);
RHI_API rhi_status_t rhi_cmd_reset(rhi_cmd_t cmd);

RHI_API rhi_status_t rhi_queue_submit(rhi_queue_t queue, rhi_cmd_t cmd, rhi_timeline_t timeline,
                              uint64_t signal_value);
RHI_API rhi_status_t rhi_queue_submit_batch(rhi_queue_t queue, const rhi_cmd_t* cmds, uint32_t count,
                                    rhi_timeline_t timeline, uint64_t signal_value);
RHI_API uint32_t rhi_queue_get_last_submitted_frame_index(rhi_queue_t queue);

RHI_API void rhi_cmd_wait_timeline(rhi_cmd_t cmd, rhi_timeline_t tl, uint64_t value);
RHI_API void rhi_cmd_signal_timeline(rhi_cmd_t cmd, rhi_timeline_t tl, uint64_t value);

typedef enum rhi_stage_bits_t {
    RHI_STAGE_NONE = 0,
    RHI_STAGE_TOP_OF_PIPE = 1u << 0,
    RHI_STAGE_DRAW_INDIRECT = 1u << 1,
    RHI_STAGE_VERTEX_INPUT = 1u << 2,
    RHI_STAGE_VERTEX_SHADER = 1u << 3,
    RHI_STAGE_TESSELLATION = 1u << 4,
    RHI_STAGE_GEOMETRY_SHADER = 1u << 5,
    RHI_STAGE_FRAGMENT_SHADER = 1u << 6,
    RHI_STAGE_EARLY_DEPTH = 1u << 7,
    RHI_STAGE_LATE_DEPTH = 1u << 8,
    RHI_STAGE_COLOR_ATTACHMENT = 1u << 9,
    RHI_STAGE_COMPUTE_SHADER = 1u << 10,
    RHI_STAGE_TRANSFER = 1u << 11,
    RHI_STAGE_HOST = 1u << 12,
    RHI_STAGE_BOTTOM_OF_PIPE = 1u << 13,
    RHI_STAGE_ALL_GRAPHICS = 1u << 14,
    RHI_STAGE_ALL_COMMANDS = 1u << 15,
} rhi_stage_bits_t;

typedef enum rhi_access_bits_t {
    RHI_ACCESS_NONE = 0,
    RHI_ACCESS_INDIRECT_READ = 1u << 0,
    RHI_ACCESS_INDEX_READ = 1u << 1,
    RHI_ACCESS_VERTEX_READ = 1u << 2,
    RHI_ACCESS_UNIFORM_READ = 1u << 3,
    RHI_ACCESS_SHADER_READ = 1u << 4,
    RHI_ACCESS_SHADER_WRITE = 1u << 5,
    RHI_ACCESS_COLOR_ATTACHMENT_WRITE = 1u << 6,
    RHI_ACCESS_DEPTH_STENCIL_WRITE = 1u << 7,
    RHI_ACCESS_TRANSFER_READ = 1u << 8,
    RHI_ACCESS_TRANSFER_WRITE = 1u << 9,
    RHI_ACCESS_HOST_READ = 1u << 10,
    RHI_ACCESS_HOST_WRITE = 1u << 11,
    RHI_ACCESS_MEMORY_READ = 1u << 12,
    RHI_ACCESS_MEMORY_WRITE = 1u << 13,
} rhi_access_bits_t;

typedef enum rhi_layout_t {
    RHI_LAYOUT_UNDEFINED = 0,
    RHI_LAYOUT_GENERAL,
    RHI_LAYOUT_COLOR_ATTACHMENT,
    RHI_LAYOUT_DEPTH_STENCIL_ATTACHMENT,
    RHI_LAYOUT_DEPTH_STENCIL_READ_ONLY,
    RHI_LAYOUT_SHADER_READ_ONLY,
    RHI_LAYOUT_TRANSFER_SRC,
    RHI_LAYOUT_TRANSFER_DST,
    RHI_LAYOUT_PRESENT,
} rhi_layout_t;

typedef struct rhi_barrier_desc_t {
    uint32_t struct_size;
    uint32_t before_stage_mask;
    uint32_t before_access_mask;
    uint32_t after_stage_mask;
    uint32_t after_access_mask;
    uint32_t layout;
    rhi_resource_t resource;
    uint32_t src_queue;
    uint32_t dst_queue;
    /* Optional subresource/range selection; zero-initialized = whole resource.
     * level_count / layer_count == 0 means "remaining to the end".
     * buffer_size == 0 means "remaining from buffer_offset". */
    uint32_t base_mip_level;
    uint32_t level_count;
    uint32_t base_array_layer;
    uint32_t layer_count;
    uint64_t buffer_offset;
    uint64_t buffer_size;
} rhi_barrier_desc_t;

RHI_API void rhi_cmd_barrier_enhanced(rhi_cmd_t cmd, const rhi_barrier_desc_t* barriers, uint32_t count);

#define RHI_BINDLESS_NO_ROOT_CONSTANT 0xFFFFFFFFu

typedef struct rhi_bindless_dispatch_desc_t {
    uint32_t struct_size;
    rhi_resource_t index_buffer;
    uint64_t index_offset;
    uint32_t root_constant_offset;
    uint32_t reserved0;
} rhi_bindless_dispatch_desc_t;

RHI_API void rhi_cmd_set_bindless_indices(rhi_cmd_t cmd, const rhi_bindless_dispatch_desc_t* desc);

/* Direct binding slot encoding for non-bindless paths (including compute):
 *   SRV class (HLSL t registers):  slots [0, 32)   sampled textures / readonly buffers
 *   UAV class (HLSL u registers):  slots [32, 64)  storage textures / read-write buffers
 *   UBO class (HLSL b registers):  slots [64, 96)  uniform buffers
 *   Sampler class (HLSL s registers): slots [0, 32)
 * The macros below are the intended way to build slots from HLSL register indices. */
#define RHI_BINDING_SLOTS_PER_CLASS 32u
#define RHI_BINDING_SRV_BASE 0u
#define RHI_BINDING_UAV_BASE 32u
#define RHI_BINDING_UBO_BASE 64u
#define RHI_BINDING_SRV_SLOT(slot) (RHI_BINDING_SRV_BASE + (slot))
#define RHI_BINDING_UAV_SLOT(slot) (RHI_BINDING_UAV_BASE + (slot))
#define RHI_BINDING_UBO_SLOT(slot) (RHI_BINDING_UBO_BASE + (slot))

RHI_API void rhi_cmd_bind_texture(rhi_cmd_t cmd, uint32_t slot, rhi_resource_t res);
RHI_API void rhi_cmd_bind_sampler(rhi_cmd_t cmd, uint32_t slot, rhi_resource_t sampler);
RHI_API void rhi_cmd_bind_buffer(rhi_cmd_t cmd, uint32_t slot, rhi_resource_t res);

typedef enum rhi_indirect_command_type_t {
    RHI_INDIRECT_COMMAND_DRAW = 1,
    RHI_INDIRECT_COMMAND_DISPATCH = 2,
} rhi_indirect_command_type_t;

typedef struct rhi_indirect_draw_vk_t {
    uint32_t vertex_count;
    uint32_t instance_count;
    uint32_t first_vertex;
    uint32_t first_instance;
} rhi_indirect_draw_vk_t;

typedef struct rhi_indirect_dispatch_vk_t {
    uint32_t group_count_x;
    uint32_t group_count_y;
    uint32_t group_count_z;
} rhi_indirect_dispatch_vk_t;

typedef struct rhi_indirect_draw_d3d12_t {
    uint32_t vertex_count_per_instance;
    uint32_t instance_count;
    uint32_t start_vertex_location;
    uint32_t start_instance_location;
} rhi_indirect_draw_d3d12_t;

typedef struct rhi_indirect_draw_indexed_d3d12_t {
    uint32_t index_count_per_instance;
    uint32_t instance_count;
    uint32_t start_index_location;
    int32_t base_vertex_location;
    uint32_t start_instance_location;
} rhi_indirect_draw_indexed_d3d12_t;

typedef struct rhi_indirect_dispatch_d3d12_t {
    uint32_t group_count_x;
    uint32_t group_count_y;
    uint32_t group_count_z;
} rhi_indirect_dispatch_d3d12_t;

RHI_API void rhi_cmd_execute_indirect(rhi_cmd_t cmd, rhi_resource_t commands_buffer,
                              uint64_t commands_offset, rhi_resource_t count_buffer,
                              uint64_t count_offset, uint32_t max_count, uint32_t command_type);

typedef enum rhi_pipeline_reflect_flags_t {
    RHI_PIPELINE_REFLECT_NONE = 0,
    RHI_PIPELINE_REFLECT_HAS_PUSH_CONSTANTS = 1u << 0,
    RHI_PIPELINE_REFLECT_HAS_BINDLESS = 1u << 1,
    RHI_PIPELINE_REFLECT_BINDLESS_UNBOUNDED = 1u << 2,
} rhi_pipeline_reflect_flags_t;

typedef struct rhi_pipeline_reflect_t {
    uint32_t struct_size;
    uint32_t bindless_texture_count;
    uint32_t bindless_sampler_count;
    uint32_t bindless_buffer_count;
    uint32_t bindless_storage_count;
    uint32_t flags;
} rhi_pipeline_reflect_t;

RHI_API rhi_status_t rhi_pipeline_reflect(rhi_pipeline_t pipeline, rhi_pipeline_reflect_t* out);

#ifdef __cplusplus
}
#endif

#endif /* RHI_COMMAND_H */
