#ifndef RHI_RESOURCE_H
#define RHI_RESOURCE_H

#include "rhi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum rhi_format_t {
    RHI_FORMAT_UNKNOWN = 0,
    RHI_FORMAT_R8_UNORM,
    RHI_FORMAT_R8_SNORM,
    RHI_FORMAT_R8_UINT,
    RHI_FORMAT_RG8_UNORM,
    RHI_FORMAT_RG8_SNORM,
    RHI_FORMAT_RG8_UINT,
    RHI_FORMAT_RGBA8_UNORM,
    RHI_FORMAT_RGBA8_SRGB,
    RHI_FORMAT_BGRA8_UNORM,
    RHI_FORMAT_BGRA8_SRGB,
    RHI_FORMAT_RGBA16_UNORM,
    RHI_FORMAT_RGBA16_FLOAT,
    RHI_FORMAT_R32_FLOAT,
    RHI_FORMAT_RG16_FLOAT,
    RHI_FORMAT_RGBA32_FLOAT,
    RHI_FORMAT_D32_FLOAT,
    RHI_FORMAT_D24_UNORM_S8_UINT,
    RHI_FORMAT_NV12,
    RHI_FORMAT_P010,
    RHI_FORMAT_YUV420P,
} rhi_format_t;

typedef enum rhi_usage_t {
    RHI_USAGE_NONE = 0,
    RHI_USAGE_SAMPLED = 1u << 0,
    RHI_USAGE_STORAGE = 1u << 1,
    RHI_USAGE_COLOR_ATTACHMENT = 1u << 2,
    RHI_USAGE_DEPTH_STENCIL = 1u << 3,
    RHI_USAGE_TRANSFER_SRC = 1u << 4,
    RHI_USAGE_TRANSFER_DST = 1u << 5,
    RHI_USAGE_VERTEX = 1u << 6,
    RHI_USAGE_INDEX = 1u << 7,
    RHI_USAGE_INDIRECT = 1u << 8,
    RHI_USAGE_UNIFORM = 1u << 9,
    RHI_USAGE_HOST_MAPPED = 1u << 10,
} rhi_usage_t;

typedef enum rhi_texture_flags_t {
    RHI_TEXTURE_NONE = 0,
    RHI_TEXTURE_SHARE_EXTERNAL = 1u << 0,
} rhi_texture_flags_t;

typedef struct rhi_texture_desc_t {
    uint32_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t mip_levels;
    uint32_t array_layers;
    uint32_t sample_count;
    uint32_t format;
    uint32_t usage;
    uint32_t flags;
    uint32_t plane_group;
} rhi_texture_desc_t;

typedef struct rhi_buffer_desc_t {
    uint32_t struct_size;
    uint64_t size;
    uint32_t usage;
    uint32_t memory_type;
} rhi_buffer_desc_t;

typedef enum rhi_filter_t {
    RHI_FILTER_NEAREST = 0,
    RHI_FILTER_LINEAR = 1,
    RHI_FILTER_LINEAR_MIPMAP_NEAREST = 2,
    RHI_FILTER_LINEAR_MIPMAP_LINEAR = 3,
} rhi_filter_t;

typedef enum rhi_address_mode_t {
    RHI_ADDRESS_REPEAT = 0,
    RHI_ADDRESS_MIRRORED_REPEAT,
    RHI_ADDRESS_CLAMP_TO_EDGE,
    RHI_ADDRESS_CLAMP_TO_BORDER,
    RHI_ADDRESS_MIRROR_CLAMP_TO_EDGE,
} rhi_address_mode_t;

typedef struct rhi_sampler_desc_t {
    uint32_t struct_size;
    uint32_t min_filter;
    uint32_t mag_filter;
    uint32_t mip_filter;
    uint32_t address_u;
    uint32_t address_v;
    uint32_t address_w;
    uint32_t anisotropy;
    float lod_bias;
    float min_lod;
    float max_lod;
} rhi_sampler_desc_t;

RHI_API rhi_resource_t rhi_texture_create(rhi_device_t device, const rhi_texture_desc_t* desc);
RHI_API rhi_resource_t rhi_buffer_create(rhi_device_t device, const rhi_buffer_desc_t* desc);
RHI_API rhi_resource_t rhi_sampler_create(rhi_device_t device, const rhi_sampler_desc_t* desc);

RHI_API rhi_status_t rhi_buffer_map(rhi_resource_t res, uint64_t offset, uint64_t size, void** out_ptr);
RHI_API void rhi_buffer_unmap(rhi_resource_t res);

typedef enum rhi_resource_kind_t {
    RHI_RESOURCE_UNKNOWN = 0,
    RHI_RESOURCE_BUFFER,
    RHI_RESOURCE_TEXTURE,
    RHI_RESOURCE_VIDEO_FRAME_PLANE,
} rhi_resource_kind_t;

typedef struct rhi_resource_info_t {
    uint32_t struct_size;
    uint32_t kind;
    uint64_t size_bytes;
    uint32_t format;
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t plane_group;
} rhi_resource_info_t;

RHI_API rhi_status_t rhi_resource_get_info(rhi_resource_t res, rhi_resource_info_t* out);
RHI_API void rhi_resource_destroy(rhi_resource_t res);

typedef uint32_t rhi_bindless_handle_t;
#define RHI_BINDLESS_HANDLE_INVALID ((rhi_bindless_handle_t)0)

typedef enum rhi_bindless_kind_t {
    RHI_BINDLESS_KIND_SAMPLED_IMAGE = 1,
    RHI_BINDLESS_KIND_STORAGE_IMAGE = 2,
    RHI_BINDLESS_KIND_BUFFER = 3,
    RHI_BINDLESS_KIND_SAMPLER = 4,
} rhi_bindless_kind_t;

RHI_API rhi_bindless_handle_t rhi_resource_get_bindless_handle(rhi_resource_t res);
RHI_API rhi_bindless_handle_t rhi_resource_get_bindless_handle_ex(rhi_resource_t res, uint32_t kind);

static inline uint32_t rhi_bindless_handle_get_slot(rhi_bindless_handle_t h) {
    return h >> 12;
}
static inline uint32_t rhi_bindless_handle_get_kind(rhi_bindless_handle_t h) {
    return h & 0xFu;
}
static inline uint32_t rhi_bindless_handle_get_gen(rhi_bindless_handle_t h) {
    return (h >> 4) & 0xFFu;
}

typedef enum rhi_handle_type_t {
    RHI_HANDLE_D3D12_SHARED = 1,
    RHI_HANDLE_VULKAN_FD = 2,
    RHI_HANDLE_IOSURFACE = 3,
    RHI_HANDLE_AHB = 4,
    RHI_HANDLE_EGL_IMAGE = 5,
} rhi_handle_type_t;

typedef enum rhi_color_space_t {
    RHI_COLOR_SPACE_UNKNOWN = 0,
    RHI_COLOR_SPACE_BT601,
    RHI_COLOR_SPACE_BT709,
    RHI_COLOR_SPACE_BT2020,
    RHI_COLOR_SPACE_SRGB,
    RHI_COLOR_SPACE_LINEAR,
} rhi_color_space_t;

typedef enum rhi_color_range_t {
    RHI_COLOR_RANGE_UNKNOWN = 0,
    RHI_COLOR_RANGE_LIMITED = 1,
    RHI_COLOR_RANGE_FULL = 2,
} rhi_color_range_t;

typedef struct rhi_plane_layout_t {
    uint32_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t row_pitch;
    uint32_t plane_offset;
    uint32_t reserved0;
    uint64_t modifier;
} rhi_plane_layout_t;

typedef struct rhi_external_memory_desc_t {
    uint32_t struct_size;
    uint32_t handle_type;
    void* native_handle;
    uint32_t plane_index;
    rhi_timeline_t external_fence;
    uint64_t wait_value;
    rhi_plane_layout_t plane;
} rhi_external_memory_desc_t;

typedef struct rhi_video_frame_info_t {
    uint32_t struct_size;
    uint32_t num_planes;
    uint32_t color_space;
    uint32_t color_range;
    uint32_t fourcc;
} rhi_video_frame_info_t;

RHI_API rhi_video_frame_t rhi_video_frame_import(rhi_device_t device,
                                         const rhi_external_memory_desc_t* planes,
                                         uint32_t num_planes, uint32_t color_space,
                                         uint32_t color_range);
RHI_API rhi_status_t rhi_video_frame_get_info(rhi_video_frame_t frame, rhi_video_frame_info_t* out);
RHI_API rhi_resource_t rhi_video_frame_get_plane(rhi_video_frame_t frame, uint32_t plane_index);
RHI_API void rhi_video_frame_destroy(rhi_video_frame_t frame);

RHI_API rhi_resource_t rhi_texture_import(rhi_device_t device, const rhi_external_memory_desc_t* desc,
                                  uint32_t usage, uint32_t color_space);
RHI_API rhi_status_t rhi_texture_export(rhi_resource_t res, uint32_t handle_type,
                                rhi_external_memory_desc_t* out);

typedef enum rhi_memory_type_t {
    RHI_MEMORY_DEVICE_LOCAL = 0,
    RHI_MEMORY_HOST_VISIBLE = 1,
} rhi_memory_type_t;

typedef enum rhi_memory_flag_t {
    RHI_MEMORY_NONE = 0,
    RHI_MEMORY_ALIASABLE = 1u << 0,
    RHI_MEMORY_SHARE_EXTERNAL = 1u << 1,
} rhi_memory_flag_t;

typedef struct rhi_memory_desc_t {
    uint32_t struct_size;
    uint64_t size;
    uint32_t memory_type;
    uint32_t flags;
} rhi_memory_desc_t;

RHI_API rhi_memory_t rhi_memory_create(rhi_device_t device, const rhi_memory_desc_t* desc);
RHI_API void rhi_memory_destroy(rhi_memory_t memory);
RHI_API rhi_resource_t rhi_texture_create_aliased(rhi_device_t device, const rhi_texture_desc_t* desc,
                                          rhi_memory_t memory, uint64_t offset);
RHI_API rhi_resource_t rhi_buffer_create_aliased(rhi_device_t device, const rhi_buffer_desc_t* desc,
                                         rhi_memory_t memory, uint64_t offset);
RHI_API void rhi_memory_make_aliasable(rhi_memory_t memory, uint64_t offset, uint64_t size);

typedef struct rhi_memory_requirements_t {
    uint32_t struct_size;
    uint64_t size;
    uint64_t alignment;
    uint32_t memory_type;
} rhi_memory_requirements_t;

RHI_API rhi_status_t rhi_device_get_texture_memory_requirements(rhi_device_t device,
                                                        const rhi_texture_desc_t* desc,
                                                        rhi_memory_requirements_t* out);
RHI_API rhi_status_t rhi_device_get_buffer_memory_requirements(rhi_device_t device,
                                                       const rhi_buffer_desc_t* desc,
                                                       rhi_memory_requirements_t* out);

#ifdef __cplusplus
}
#endif

#endif /* RHI_RESOURCE_H */
