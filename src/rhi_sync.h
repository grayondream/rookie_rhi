#ifndef RHI_SYNC_H
#define RHI_SYNC_H

#include "rhi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

RHI_API rhi_timeline_t rhi_timeline_create(rhi_device_t device, uint64_t initial_value);
RHI_API void rhi_timeline_destroy(rhi_timeline_t tl);
RHI_API void rhi_timeline_signal(rhi_timeline_t tl, uint64_t value);
RHI_API void rhi_timeline_wait(rhi_timeline_t tl, uint64_t value);
RHI_API rhi_status_t rhi_timeline_wait_timeout(rhi_timeline_t tl, uint64_t value, uint64_t timeout_ns);
RHI_API uint64_t rhi_timeline_get_value(rhi_timeline_t tl);

typedef enum rhi_timeline_handle_type_t {
    RHI_TIMELINE_HANDLE_NONE = 0,
    RHI_TIMELINE_HANDLE_D3D12_SHARED_FENCE = 1,
    RHI_TIMELINE_HANDLE_VULKAN_SEMAPHORE_FD = 2,
    RHI_TIMELINE_HANDLE_MTL_SHARED_EVENT = 3,
} rhi_timeline_handle_type_t;

typedef struct rhi_external_timeline_desc_t {
    uint32_t struct_size;
    uint32_t handle_type;
    void* native_handle;
    uint64_t initial_value;
} rhi_external_timeline_desc_t;

RHI_API rhi_timeline_t rhi_external_timeline_import(rhi_device_t device,
                                            const rhi_external_timeline_desc_t* desc);
RHI_API rhi_status_t rhi_timeline_export(rhi_timeline_t tl, uint32_t handle_type,
                                 rhi_external_timeline_desc_t* out);

#ifdef __cplusplus
}
#endif

#endif /* RHI_SYNC_H */
