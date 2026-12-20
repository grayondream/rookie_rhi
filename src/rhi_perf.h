#ifndef RHI_PERF_H
#define RHI_PERF_H

#include "rhi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#if RHI_ENABLE_PERF_MARKERS
RHI_API void rhi_cmd_begin_marker(rhi_cmd_t cmd, const char* name, uint32_t color);
RHI_API void rhi_cmd_end_marker(rhi_cmd_t cmd);
RHI_API void rhi_cmd_marker_msg(rhi_cmd_t cmd, const char* msg, uint32_t color);
#else
#define rhi_cmd_begin_marker(cmd, name, color) ((void)0)
#define rhi_cmd_end_marker(cmd) ((void)0)
#define rhi_cmd_marker_msg(cmd, msg, color) ((void)0)
#endif

#define RHI_QUERY_POOL_DEFAULT_RING_DEPTH 3u

typedef struct rhi_timestamp_readback_t {
    uint64_t* values;
    uint8_t* available;
    uint32_t count;
} rhi_timestamp_readback_t;

RHI_API rhi_query_pool_t rhi_query_pool_create(rhi_device_t device, uint32_t capacity);
RHI_API rhi_status_t rhi_query_pool_create_ex(rhi_device_t device, uint32_t capacity, uint32_t ring_depth,
                                      rhi_query_pool_t* out);
RHI_API void rhi_query_pool_destroy(rhi_query_pool_t pool);
RHI_API rhi_status_t rhi_query_pool_begin_frame(rhi_query_pool_t pool, uint32_t frame_index,
                                        uint32_t* out_base);
RHI_API rhi_status_t rhi_query_pool_get_segment(rhi_query_pool_t pool, uint32_t frame_index,
                                        uint32_t* out_base, uint32_t* out_count);
RHI_API void rhi_cmd_write_timestamp(rhi_cmd_t cmd, rhi_query_pool_t pool, uint32_t index);
RHI_API rhi_timestamp_readback_t rhi_query_pool_resolve(rhi_query_pool_t pool, uint32_t start,
                                                uint32_t count);
RHI_API void rhi_timestamp_readback_release(rhi_timestamp_readback_t rb);

typedef struct rhi_perf_scope_t {
    uint32_t struct_size;
    const char* name;
    uint32_t color;
    rhi_query_pool_t pool;
    uint32_t begin_index;
    uint32_t end_index;
} rhi_perf_scope_t;

RHI_API rhi_perf_scope_t rhi_cmd_perf_begin(rhi_cmd_t cmd, const char* name, uint32_t color,
                                     rhi_query_pool_t pool);
RHI_API rhi_perf_scope_t rhi_cmd_perf_end(rhi_cmd_t cmd, rhi_perf_scope_t scope);

typedef struct rhi_frame_stats_t {
    uint32_t struct_size;
    uint32_t frame_index;
    uint64_t record_ns;
    uint64_t submit_ns;
    uint64_t wait_ns;
    uint64_t frame_ns;
    uint32_t draw_calls;
    uint32_t dispatches;
    uint32_t barriers;
    uint32_t bindless_binds;
    uint32_t markers;
    uint32_t timestamp_writes;
    uint32_t reserved[2];
} rhi_frame_stats_t;

RHI_API void rhi_queue_get_frame_stats(rhi_queue_t queue, uint32_t frame_index, rhi_frame_stats_t* out);

#ifdef __cplusplus
}
#endif

#endif /* RHI_PERF_H */
