#ifndef RHI_RENDER_H
#define RHI_RENDER_H

#include "rhi_types.h"
#include "rhi_resource.h"
#include "rhi_shader.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RHI_PIPELINE_PUSH_CONSTANT_MAX_SIZE 128u

typedef enum rhi_vertex_format_t {
    RHI_VERTEX_FORMAT_UNKNOWN = 0,
    RHI_VERTEX_FORMAT_FLOAT2,
    RHI_VERTEX_FORMAT_FLOAT3,
    RHI_VERTEX_FORMAT_FLOAT4,
    RHI_VERTEX_FORMAT_UBYTE4_UNORM,
} rhi_vertex_format_t;

typedef struct rhi_vertex_attribute_desc_t {
    uint32_t location;
    uint32_t format;
    uint32_t offset;
} rhi_vertex_attribute_desc_t;

typedef enum rhi_cull_mode_t {
    RHI_CULL_NONE = 0,
    RHI_CULL_FRONT,
    RHI_CULL_BACK,
} rhi_cull_mode_t;

typedef enum rhi_index_type_t {
    RHI_INDEX_TYPE_UINT16 = 0,
    RHI_INDEX_TYPE_UINT32,
} rhi_index_type_t;

typedef enum rhi_load_op_t {
    RHI_LOAD_OP_LOAD = 0,
    RHI_LOAD_OP_CLEAR,
} rhi_load_op_t;

typedef enum rhi_compare_op_t {
    RHI_COMPARE_NEVER = 0,
    RHI_COMPARE_LESS,
    RHI_COMPARE_EQUAL,
    RHI_COMPARE_LESS_EQUAL,
    RHI_COMPARE_GREATER,
    RHI_COMPARE_NOT_EQUAL,
    RHI_COMPARE_GREATER_EQUAL,
    RHI_COMPARE_ALWAYS,
} rhi_compare_op_t;

typedef struct rhi_pipeline_desc_t {
    uint32_t struct_size;
    const uint32_t* vertex_spirv;
    uint64_t vertex_spirv_size;
    const uint32_t* fragment_spirv;
    uint64_t fragment_spirv_size;
    uint32_t vertex_stride;
    const rhi_vertex_attribute_desc_t* vertex_attributes;
    uint32_t vertex_attribute_count;
    uint32_t color_format;
    uint32_t push_constant_size;
    uint32_t push_constant_stages;
    uint32_t cull_mode;
    const char* vertex_entry_point;   /* raw SPIR-V: NULL => "main"; HLSL path: NULL => VSMain */
    const char* fragment_entry_point; /* raw SPIR-V: NULL => "main"; HLSL path: NULL => PSMain */
    /* Optional HLSL source paths. When set, RHI compiles/caches them internally and
     * overrides the corresponding *_spirv fields; raw SPIR-V stays supported. */
    const char* vertex_shader_path;
    const char* fragment_shader_path;
    /* Appended in ABI v0.1: depth state. Callers using RHI_PIPELINE_DESC_V1_SIZE
     * (the pre-depth struct size) get depth_format=0 and depth test/write disabled. */
    uint32_t depth_format;       /* 0 = no depth attachment; D32_FLOAT / D24_UNORM_S8_UINT */
    uint32_t depth_test_enable;
    uint32_t depth_write_enable;
    uint32_t depth_compare_op;   /* rhi_compare_op_t */
} rhi_pipeline_desc_t;

#define RHI_PIPELINE_DESC_V1_SIZE offsetof(rhi_pipeline_desc_t, depth_format)

RHI_API rhi_pipeline_t rhi_pipeline_create(rhi_device_t device, const rhi_pipeline_desc_t* desc);

typedef struct rhi_compute_pipeline_desc_t {
    uint32_t struct_size;
    const uint32_t* compute_spirv;
    uint64_t compute_spirv_size;
    uint32_t push_constant_size;
    uint32_t push_constant_stages; /* 0 when size == 0; otherwise RHI_SHADER_STAGE_COMPUTE */
    const char* compute_entry_point; /* raw SPIR-V: NULL => "main"; HLSL path: NULL => CSMain */
    /* Optional HLSL source path; when set RHI compiles/caches it internally and overrides
     * compute_spirv. Raw SPIR-V stays supported. */
    const char* compute_shader_path;
} rhi_compute_pipeline_desc_t;

RHI_API rhi_pipeline_t rhi_compute_pipeline_create(rhi_device_t device,
                                                   const rhi_compute_pipeline_desc_t* desc);
RHI_API void rhi_pipeline_destroy(rhi_pipeline_t pipeline);

typedef struct rhi_render_target_desc_t {
    uint32_t struct_size;
    rhi_resource_t color_texture;
    uint32_t load_op;
    float clear_color[4];
    /* Appended depth attachment. Callers using RHI_RENDER_TARGET_DESC_V1_SIZE get
     * no depth attachment. */
    rhi_resource_t depth_texture;
    uint32_t depth_load_op;      /* rhi_load_op_t */
    float clear_depth;
    uint32_t clear_stencil;
} rhi_render_target_desc_t;

#define RHI_RENDER_TARGET_DESC_V1_SIZE offsetof(rhi_render_target_desc_t, depth_texture)

RHI_API void rhi_cmd_begin_render(rhi_cmd_t cmd, const rhi_render_target_desc_t* target);
RHI_API void rhi_cmd_end_render(rhi_cmd_t cmd);

typedef struct rhi_viewport_t {
    float x;
    float y;
    float width;
    float height;
    float min_depth;
    float max_depth;
} rhi_viewport_t;

typedef struct rhi_scissor_t {
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
} rhi_scissor_t;

RHI_API void rhi_cmd_set_viewport(rhi_cmd_t cmd, const rhi_viewport_t* viewport);
RHI_API void rhi_cmd_set_scissor(rhi_cmd_t cmd, const rhi_scissor_t* scissor);
RHI_API void rhi_cmd_bind_pipeline(rhi_cmd_t cmd, rhi_pipeline_t pipeline);
RHI_API void rhi_cmd_bind_vertex_buffer(rhi_cmd_t cmd, rhi_resource_t buffer, uint64_t offset);
RHI_API void rhi_cmd_bind_index_buffer(rhi_cmd_t cmd, rhi_resource_t buffer, uint64_t offset,
                                       uint32_t index_type);
RHI_API void rhi_cmd_push_constants(rhi_cmd_t cmd, uint32_t stage_mask, uint32_t offset,
                                    uint32_t size, const void* data);
RHI_API void rhi_cmd_draw(rhi_cmd_t cmd, uint32_t vertex_count, uint32_t instance_count,
                          uint32_t first_vertex, uint32_t first_instance);
RHI_API void rhi_cmd_draw_indexed(rhi_cmd_t cmd, uint32_t index_count, uint32_t instance_count,
                                  uint32_t first_index, int32_t vertex_offset,
                                  uint32_t first_instance);
RHI_API void rhi_cmd_dispatch(rhi_cmd_t cmd, uint32_t group_count_x, uint32_t group_count_y,
                              uint32_t group_count_z);
RHI_API void rhi_cmd_copy_texture_to_buffer(rhi_cmd_t cmd, rhi_resource_t texture,
                                            rhi_resource_t buffer, uint64_t buffer_offset);

#ifdef __cplusplus
}
#endif

#endif /* RHI_RENDER_H */
