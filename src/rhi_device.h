#ifndef RHI_DEVICE_H
#define RHI_DEVICE_H

#include "rhi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum rhi_backend_t {
    RHI_BACKEND_D3D12 = 0,
    RHI_BACKEND_VULKAN = 1,
    RHI_BACKEND_METAL = 2,
    RHI_BACKEND_GL = 3,
    RHI_BACKEND_GLES = 4,
    RHI_BACKEND_AUTO = 0xFF,
} rhi_backend_t;

typedef enum rhi_device_flag_t {
    RHI_DEVICE_DEBUG = 1u << 0,
    RHI_DEVICE_VALIDATION = 1u << 1,
    RHI_DEVICE_PERF_MARKERS = 1u << 2,
} rhi_device_flag_t;

typedef struct rhi_device_desc_t {
    uint32_t struct_size;
    uint32_t backend;
    uint32_t flags;
    uint32_t adapter_index;
    const char* app_name;
} rhi_device_desc_t;

RHI_API rhi_device_t rhi_device_create(const rhi_device_desc_t* desc);
RHI_API void rhi_device_destroy(rhi_device_t device);
RHI_API const char* rhi_device_get_name(rhi_device_t device);
RHI_API uint32_t rhi_device_get_backend(rhi_device_t device);

#define RHI_DEVICE_NAME_MAX 256u
#define RHI_DRIVER_NAME_MAX 128u
#define RHI_DRIVER_INFO_MAX 256u

typedef struct rhi_device_info_t {
    uint32_t struct_size;
    uint32_t backend;
    uint32_t vendor_id;
    uint32_t device_id;
    uint32_t api_version;
    uint32_t driver_version;
    char device_name[RHI_DEVICE_NAME_MAX];
    char driver_name[RHI_DRIVER_NAME_MAX];
    char driver_info[RHI_DRIVER_INFO_MAX];
} rhi_device_info_t;

RHI_API rhi_status_t rhi_device_get_info(rhi_device_t device, rhi_device_info_t* out);

typedef enum rhi_bindless_caps_t {
    RHI_BINDLESS_NONE = 0,
    RHI_BINDLESS_PARTIALLY_BOUND = 1u << 0,
    RHI_BINDLESS_UPDATE_AFTER_BIND = 1u << 1,
    RHI_BINDLESS_BUFFER = 1u << 2,
    RHI_BINDLESS_SAMPLED_IMAGE = 1u << 3,
    RHI_BINDLESS_STORAGE_IMAGE = 1u << 4,
    RHI_BINDLESS_SAMPLER = 1u << 5,
    RHI_BINDLESS_UNBOUNDED = 1u << 6,
} rhi_bindless_caps_t;

typedef enum rhi_modern_caps_t {
    RHI_MODERN_NONE = 0,
    RHI_MODERN_INDIRECT_COUNT = 1u << 0,
    RHI_MODERN_ENHANCED_BARRIERS = 1u << 1,
    RHI_MODERN_MEMORY_ALIASING = 1u << 2,
} rhi_modern_caps_t;

typedef enum rhi_subgroup_caps_t {
    RHI_SUBGROUP_NONE = 0,
    RHI_SUBGROUP_BASIC = 1u << 0,
    RHI_SUBGROUP_BALLOT = 1u << 1,
    RHI_SUBGROUP_SHUFFLE = 1u << 2,
    RHI_SUBGROUP_REDUCE = 1u << 3,
} rhi_subgroup_caps_t;

typedef enum rhi_timestamp_caps_t {
    RHI_TIMESTAMP_NONE = 0,
    RHI_TIMESTAMP_PER_QUEUE = 1u << 0,
    RHI_TIMESTAMP_BOTTOM_OF_PIPE = 1u << 1,
    RHI_TIMESTAMP_STAGE_BOUNDARY = 1u << 2,
    RHI_TIMESTAMP_PER_DISPATCH = 1u << 3,
    RHI_TIMESTAMP_64BIT = 1u << 4,
    RHI_TIMESTAMP_DISJOINT = 1u << 5,
} rhi_timestamp_caps_t;

typedef enum rhi_external_caps_t {
    RHI_EXTERNAL_NONE = 0,
    RHI_EXTERNAL_IMPORT = 1u << 0,
    RHI_EXTERNAL_EXPORT = 1u << 1,
    RHI_EXTERNAL_D3D12_SHARED = 1u << 2,
    RHI_EXTERNAL_VULKAN_FD = 1u << 3,
    RHI_EXTERNAL_IOSURFACE = 1u << 4,
    RHI_EXTERNAL_AHB = 1u << 5,
    RHI_EXTERNAL_EGL = 1u << 6,
    RHI_EXTERNAL_FENCE_IMPORT = 1u << 7,
    RHI_EXTERNAL_MULTI_PLANE = 1u << 8,
} rhi_external_caps_t;

typedef enum rhi_queue_caps_t {
    RHI_QUEUE_CAP_NONE = 0,
    /* submit 立即返回；false/0 表示 submit 在返回前完成 GPU 工作（同步提交） */
    RHI_QUEUE_CAP_ASYNC_SUBMIT = 1u << 0,
    /* rhi_cmd_wait_timeline 由 GPU 等待；false/0 时上层必须在 CPU 侧 wait */
    RHI_QUEUE_CAP_GPU_TIMELINE_WAIT = 1u << 1,
} rhi_queue_caps_t;

typedef enum rhi_indirect_caps_t {
    RHI_INDIRECT_NONE = 0,
    RHI_INDIRECT_DRAW = 1u << 0,
    RHI_INDIRECT_DISPATCH = 1u << 1,
    RHI_INDIRECT_COUNT_NATIVE = 1u << 2,
    RHI_INDIRECT_LAYOUT_VULKAN = 1u << 3,
    RHI_INDIRECT_LAYOUT_D3D12 = 1u << 4,
} rhi_indirect_caps_t;

typedef struct rhi_subgroup_size_t {
    uint32_t struct_size;
    uint32_t min_size;
    uint32_t max_size;
    uint32_t preferred_size;
} rhi_subgroup_size_t;

RHI_API uint32_t rhi_device_get_bindless_caps(rhi_device_t device);
RHI_API uint32_t rhi_device_get_modern_caps(rhi_device_t device);
RHI_API uint32_t rhi_device_get_subgroup_caps(rhi_device_t device);
RHI_API uint32_t rhi_device_get_timestamp_caps(rhi_device_t device);
RHI_API uint32_t rhi_device_get_external_caps(rhi_device_t device);
RHI_API uint32_t rhi_device_get_indirect_caps(rhi_device_t device);
RHI_API uint32_t rhi_device_get_queue_caps(rhi_device_t device);

RHI_API double rhi_device_get_timestamp_period_ns(rhi_device_t device);
RHI_API uint32_t rhi_device_get_bindless_slot_limit(rhi_device_t device, uint32_t kind);

RHI_API rhi_status_t rhi_device_get_subgroup_size(rhi_device_t device, uint32_t shader_stage,
                                          rhi_subgroup_size_t* out);

#ifdef __cplusplus
}
#endif

#endif /* RHI_DEVICE_H */
