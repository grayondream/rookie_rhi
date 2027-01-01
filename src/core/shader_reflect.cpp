#include "shader_reflect.h"

#include <algorithm>
#include <exception>
#include <limits>
#include <string>
#include <vector>

#include <spirv_cross/spirv_cross.hpp>

#include "rhi_status_bridge.h"

namespace rookie::rhi {
namespace {

spv::ExecutionModel execution_model_for_stage(uint32_t stage) {
    switch (stage) {
        case RHI_SHADER_STAGE_VERTEX:
            return spv::ExecutionModelVertex;
        case RHI_SHADER_STAGE_FRAGMENT:
            return spv::ExecutionModelFragment;
        case RHI_SHADER_STAGE_COMPUTE:
        default:
            return spv::ExecutionModelGLCompute;
    }
}

uint32_t array_bound(const spirv_cross::SPIRType& type, bool* unbounded) {
    *unbounded = false;
    if (type.array.empty()) {
        return 1u;
    }
    uint64_t bound = 1;
    for (size_t i = 0; i < type.array.size(); ++i) {
        const bool literal = i >= type.array_size_literal.size() || type.array_size_literal[i];
        if (!literal || type.array[i] == 0u) {
            *unbounded = true;
            return 0u;
        }
        bound *= type.array[i];
        if (bound > std::numeric_limits<uint32_t>::max()) {
            *unbounded = true;
            return 0u;
        }
    }
    return static_cast<uint32_t>(bound);
}

void merge_bound(uint32_t* target, uint32_t candidate) {
    *target = std::max(*target, candidate);
}

}  // namespace

base::Result<PipelineReflectData> reflect_pipeline_stage(const uint32_t* spirv, uint64_t size_bytes,
                                                         const char* entry_point,
                                                         uint32_t shader_stage,
                                                         std::string* error) {
    if (spirv == nullptr || size_bytes == 0 || (size_bytes % sizeof(uint32_t)) != 0) {
        const std::string message = "pipeline reflection: invalid SPIR-V input";
        if (error != nullptr) {
            *error = message;
        }
        return make_status(RHI_ERR_VALIDATION, message);
    }
    try {
        const size_t word_count = static_cast<size_t>(size_bytes / sizeof(uint32_t));
        std::vector<uint32_t> words(spirv, spirv + word_count);
        spirv_cross::Compiler compiler(words);
        const char* entry = entry_point != nullptr ? entry_point : "main";
        compiler.set_entry_point(entry, execution_model_for_stage(shader_stage));
        const spirv_cross::ShaderResources resources = compiler.get_shader_resources();

        PipelineReflectData data{};
        bool any_bindless = false;
        bool any_unbounded = false;
        auto accumulate = [&](const spirv_cross::Resource& resource, uint32_t* count) {
            const uint32_t set =
                compiler.get_decoration(resource.id, spv::DecorationDescriptorSet);
            if (set != 1u) {
                return;
            }
            const spirv_cross::SPIRType& type = compiler.get_type(resource.type_id);
            bool unbounded = false;
            const uint32_t bound = array_bound(type, &unbounded);
            any_bindless = true;
            if (unbounded) {
                any_unbounded = true;
            }
            merge_bound(count, bound);
        };

        for (const auto& resource : resources.sampled_images) {
            accumulate(resource, &data.bindless_texture_count);
        }
        for (const auto& resource : resources.separate_images) {
            accumulate(resource, &data.bindless_texture_count);
        }
        for (const auto& resource : resources.separate_samplers) {
            accumulate(resource, &data.bindless_sampler_count);
        }
        for (const auto& resource : resources.storage_buffers) {
            accumulate(resource, &data.bindless_buffer_count);
        }
        for (const auto& resource : resources.storage_images) {
            accumulate(resource, &data.bindless_storage_count);
        }
        if (any_bindless) {
            data.flags |= RHI_PIPELINE_REFLECT_HAS_BINDLESS;
        }
        if (any_unbounded) {
            data.flags |= RHI_PIPELINE_REFLECT_BINDLESS_UNBOUNDED;
        }
        return data;
    } catch (const std::exception& exception) {
        const std::string message =
            std::string("pipeline reflection failed: ") + exception.what();
        if (error != nullptr) {
            *error = message;
        }
        return make_status(RHI_ERR_VALIDATION, message);
    }
}

void merge_reflect_data(PipelineReflectData* target, const PipelineReflectData& stage) {
    if (target == nullptr) {
        return;
    }
    merge_bound(&target->bindless_texture_count, stage.bindless_texture_count);
    merge_bound(&target->bindless_sampler_count, stage.bindless_sampler_count);
    merge_bound(&target->bindless_buffer_count, stage.bindless_buffer_count);
    merge_bound(&target->bindless_storage_count, stage.bindless_storage_count);
    target->flags |= stage.flags;
}

}  // namespace rookie::rhi
