#pragma once

#include <cstdint>
#include <string>

#include "error/result.h"
#include "error/status.h"
#include "rhi_c.h"

namespace rookie::rhi {

struct PipelineReflectData {
    uint32_t bindless_texture_count{0};
    uint32_t bindless_sampler_count{0};
    uint32_t bindless_buffer_count{0};
    uint32_t bindless_storage_count{0};
    uint32_t flags{0};
};

// Reflect a single stage's SPIR-V entry point. Bindless arrays are expected in
// descriptor set 1 (HLSL register space1). Returns RHI_ERR_VALIDATION on
// malformed SPIR-V or a missing entry point.
base::Result<PipelineReflectData> reflect_pipeline_stage(const uint32_t* spirv, uint64_t size_bytes,
                                                         const char* entry_point,
                                                         uint32_t shader_stage,
                                                         std::string* error);

void merge_reflect_data(PipelineReflectData* target, const PipelineReflectData& stage);

}  // namespace rookie::rhi
