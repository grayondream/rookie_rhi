#ifndef RHI_SHADER_H
#define RHI_SHADER_H

#include "rhi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum rhi_shader_stage_bits_t {
    RHI_SHADER_STAGE_VERTEX = 1u << 0,
    RHI_SHADER_STAGE_FRAGMENT = 1u << 1,
    RHI_SHADER_STAGE_COMPUTE = 1u << 2,
} rhi_shader_stage_bits_t;

#define RHI_SHADER_DEFAULT_VERTEX_ENTRY "VSMain"
#define RHI_SHADER_DEFAULT_FRAGMENT_ENTRY "PSMain"
#define RHI_SHADER_DEFAULT_COMPUTE_ENTRY "CSMain"

typedef struct rhi_shader_desc_t {
    uint32_t struct_size;
    uint32_t stage;          /* exactly one of rhi_shader_stage_bits_t */
    const char* shader_path; /* HLSL source file path */
    const char* entry_point; /* NULL => VSMain / PSMain / CSMain by stage */
} rhi_shader_desc_t;

/* Compiles HLSL from shader_path through the in-process libdxcompiler runtime.
 * RHI derives the DXC profile from stage, builds the cache key from RHI ABI,
 * backend API version, driver/GPU details, DXC version and shader content, then
 * loads a validated cache entry or compiles and atomically stores a new one. */
RHI_API rhi_shader_t rhi_shader_compile(rhi_device_t device, const rhi_shader_desc_t* desc);
RHI_API void rhi_shader_destroy(rhi_shader_t shader);

/* Returns SPIR-V words valid until rhi_shader_destroy(shader); *out_size_bytes
 * receives the byte size and may be NULL. */
RHI_API const uint32_t* rhi_shader_get_spirv(rhi_shader_t shader, uint64_t* out_size_bytes);

/* Non-zero when rhi_shader_compile loaded the SPIR-V from the disk cache. */
RHI_API uint32_t rhi_shader_cache_hit(rhi_shader_t shader);

#ifdef __cplusplus
}
#endif

#endif /* RHI_SHADER_H */
