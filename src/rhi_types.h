#ifndef RHI_TYPES_H
#define RHI_TYPES_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(RHI_BUILD_SHARED)
#    define RHI_API __declspec(dllexport)
#  elif defined(RHI_USE_SHARED)
#    define RHI_API __declspec(dllimport)
#  else
#    define RHI_API
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define RHI_API __attribute__((visibility("default")))
#else
#  define RHI_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define RHI_ABI_VERSION_MAJOR 0
#define RHI_ABI_VERSION_MINOR 1

#ifndef RHI_ENABLE_PERF_MARKERS
#define RHI_ENABLE_PERF_MARKERS 0
#endif
#ifndef RHI_ENABLE_PERF_TIMESTAMPS
#define RHI_ENABLE_PERF_TIMESTAMPS 1
#endif
#ifndef RHI_ENABLE_PERF_STATS
#define RHI_ENABLE_PERF_STATS 1
#endif

typedef struct rhi_device* rhi_device_t;
typedef struct rhi_resource* rhi_resource_t;
typedef struct rhi_video_frame* rhi_video_frame_t;
typedef struct rhi_memory* rhi_memory_t;
typedef struct rhi_timeline* rhi_timeline_t;
typedef struct rhi_queue* rhi_queue_t;
typedef struct rhi_cmd* rhi_cmd_t;
typedef struct rhi_query_pool* rhi_query_pool_t;
typedef struct rhi_pipeline* rhi_pipeline_t;
typedef struct rhi_shader*      rhi_shader_t;

typedef enum rhi_status_t {
    /* 0..10: numerically and semantically equal to rookie::base::ErrorCode */
    RHI_OK = 0,
    RHI_ERR_INVALID_ARGUMENT = 1,
    RHI_ERR_OUT_OF_RANGE = 2,
    RHI_ERR_NOT_FOUND = 3,
    RHI_ERR_ALREADY_EXISTS = 4,
    RHI_ERR_IO_ERROR = 5,
    RHI_ERR_UNSUPPORTED = 6,
    RHI_ERR_NOT_IMPLEMENTED = 7,
    RHI_ERR_TIMEOUT = 8,
    RHI_ERR_CANCELLED = 9,
    RHI_ERR_INTERNAL = 10,

    /* 100+: RHI domain errors */
    RHI_ERR_OUT_OF_MEMORY = 100,
    RHI_ERR_DEVICE_LOST = 101,
    RHI_ERR_VALIDATION = 102,
    RHI_ERR_STALE_HANDLE = 103,
    RHI_ERR_NOT_READY = 104,
    RHI_ERR_BACKEND = 105,
} rhi_status_t;

RHI_API rhi_status_t rhi_get_last_error(char* buf, uint32_t buf_size);

#ifdef __cplusplus
}
#endif

#endif /* RHI_TYPES_H */
