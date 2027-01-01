#include "core/core_internal.h"

#include "shader_compiler.h"
#include "shader_reflect.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace rookie::rhi {
namespace {

constexpr uint32_t kKnownShaderStages =
    RHI_SHADER_STAGE_VERTEX | RHI_SHADER_STAGE_FRAGMENT | RHI_SHADER_STAGE_COMPUTE;
constexpr uint64_t kMaxShaderSizeBytes = 16ull * 1024ull * 1024ull;

bool is_color_format(uint32_t format) noexcept {
    return format >= RHI_FORMAT_R8_UNORM && format <= RHI_FORMAT_RGBA32_FLOAT;
}

bool is_depth_format(uint32_t format) noexcept {
    return format == RHI_FORMAT_D32_FLOAT || format == RHI_FORMAT_D24_UNORM_S8_UINT;
}

rhi_pipeline_desc_t snapshot_pipeline_desc(const rhi_pipeline_desc_t* desc) {
    rhi_pipeline_desc_t out{};
    const uint64_t size = std::min<uint64_t>(desc->struct_size, sizeof(out));
    std::memcpy(&out, desc, static_cast<size_t>(size));
    return out;
}

rhi_render_target_desc_t snapshot_render_target_desc(const rhi_render_target_desc_t* desc) {
    rhi_render_target_desc_t out{};
    const uint64_t size = std::min<uint64_t>(desc->struct_size, sizeof(out));
    std::memcpy(&out, desc, static_cast<size_t>(size));
    if (size < sizeof(out)) {
        out.depth_load_op = RHI_LOAD_OP_LOAD;
        out.clear_depth = 1.0F;
    }
    return out;
}

uint32_t vertex_format_size(uint32_t format) noexcept {
    switch (format) {
        case RHI_VERTEX_FORMAT_FLOAT2:
            return 8;
        case RHI_VERTEX_FORMAT_FLOAT3:
            return 12;
        case RHI_VERTEX_FORMAT_FLOAT4:
            return 16;
        case RHI_VERTEX_FORMAT_UBYTE4_UNORM:
            return 4;
        default:
            return 0;
    }
}

uint32_t format_bytes_per_pixel(uint32_t format) noexcept {
    switch (format) {
        case RHI_FORMAT_R8_UNORM:
        case RHI_FORMAT_R8_SNORM:
        case RHI_FORMAT_R8_UINT:
            return 1;
        case RHI_FORMAT_RG8_UNORM:
        case RHI_FORMAT_RG8_SNORM:
        case RHI_FORMAT_RG8_UINT:
        case RHI_FORMAT_RG16_FLOAT:
        case RHI_FORMAT_R32_FLOAT:
        case RHI_FORMAT_D32_FLOAT:
        case RHI_FORMAT_D24_UNORM_S8_UINT:
            return 4;
        case RHI_FORMAT_RGBA8_UNORM:
        case RHI_FORMAT_RGBA8_SRGB:
        case RHI_FORMAT_BGRA8_UNORM:
        case RHI_FORMAT_BGRA8_SRGB:
            return 4;
        case RHI_FORMAT_RGBA16_UNORM:
        case RHI_FORMAT_RGBA16_FLOAT:
            return 8;
        case RHI_FORMAT_RGBA32_FLOAT:
            return 16;
        default:
            return 0;
    }
}

bool valid_push_stage_mask(uint32_t mask) noexcept {
    return mask != 0u && (mask & ~kKnownShaderStages) == 0u;
}

bool validation_enabled(const rhi_device* device) noexcept {
    return (device->flags & (RHI_DEVICE_DEBUG | RHI_DEVICE_VALIDATION)) != 0u;
}

rhi_pipeline* make_pipeline_token(rhi_device* device, uint32_t index, uint32_t generation) {
    device->pipeline_tokens.push_back(rhi_pipeline{});
    rhi_pipeline* token = &device->pipeline_tokens.back();
    token->token.device = device;
    token->token.index = index;
    token->token.generation = generation;
    token->token.alive = true;
    token->token.magic = kMagicPipeline;
    return token;
}

bool all_queues_idle(rhi_device* device) {
    for (QueueSlot& queue : device->queues) {
        if (queue.live && queue.impl != nullptr) {
            queue.impl->poll_completed();
            if (!queue.impl->is_idle()) {
                return false;
            }
        }
    }
    return true;
}

CommandSlot* require_recording(rhi_device* device, rhi_cmd_t cmd, base::Status* error) {
    CommandSlot* slot = nullptr;
    const HandleCheck check = check_handle(cmd, device->commands, &slot);
    if (check != HandleCheck::kOk) {
        *error = make_status(check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT
                                                         : RHI_ERR_STALE_HANDLE,
                             "command list is invalid or stale");
        return nullptr;
    }
    if (slot->state != CommandSlot::State::kRecording) {
        *error = make_status(RHI_ERR_INVALID_ARGUMENT, "command list is not recording");
        record_command_error(device, slot, *error);
        return nullptr;
    }
    return slot;
}

}  // namespace

}  // namespace rookie::rhi

extern "C" rhi_pipeline_t rhi_pipeline_create(rhi_device_t device, const rhi_pipeline_desc_t* desc) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    if (desc == nullptr || desc->struct_size < RHI_PIPELINE_DESC_V1_SIZE ||
        (desc->struct_size < sizeof(rhi_pipeline_desc_t) &&
         desc->struct_size != RHI_PIPELINE_DESC_V1_SIZE)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "pipeline desc is null or struct_size mismatch");
        return nullptr;
    }
    if ((desc->vertex_shader_path != nullptr && desc->vertex_shader_path[0] == '\0') ||
        (desc->fragment_shader_path != nullptr && desc->fragment_shader_path[0] == '\0')) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline shader path is empty");
        return nullptr;
    }
    if ((desc->vertex_entry_point != nullptr && desc->vertex_entry_point[0] == '\0') ||
        (desc->fragment_entry_point != nullptr && desc->fragment_entry_point[0] == '\0')) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline entry point is empty");
        return nullptr;
    }

    rhi_pipeline_desc_t effective = snapshot_pipeline_desc(desc);
    if (effective.depth_format != 0 && !is_depth_format(effective.depth_format)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline depth_format is not depth-renderable");
        return nullptr;
    }
    if (effective.depth_compare_op > RHI_COMPARE_ALWAYS) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline depth_compare_op is invalid");
        return nullptr;
    }
    if ((effective.depth_test_enable != 0u || effective.depth_write_enable != 0u) &&
        effective.depth_format == 0u) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "pipeline depth test/write requires a depth_format");
        return nullptr;
    }
    std::vector<uint32_t> compiled_vertex;
    std::vector<uint32_t> compiled_fragment;
    if (desc->vertex_shader_path != nullptr) {
        CompiledShader compiled;
        std::string error;
        const rhi_status_t status = CompileHlslFromFile(
            device, desc->vertex_shader_path, RHI_SHADER_STAGE_VERTEX,
            desc->vertex_entry_point, &compiled, &error);
        if (status != RHI_OK) {
            set_last_error(status, "vertex shader: " + error);
            return nullptr;
        }
        compiled_vertex = std::move(compiled.spirv);
        effective.vertex_spirv = compiled_vertex.data();
        effective.vertex_spirv_size =
            static_cast<uint64_t>(compiled_vertex.size()) * sizeof(uint32_t);
        effective.vertex_entry_point =
            desc->vertex_entry_point != nullptr ? desc->vertex_entry_point
                                                : RHI_SHADER_DEFAULT_VERTEX_ENTRY;
    }
    if (desc->fragment_shader_path != nullptr) {
        CompiledShader compiled;
        std::string error;
        const rhi_status_t status = CompileHlslFromFile(
            device, desc->fragment_shader_path, RHI_SHADER_STAGE_FRAGMENT,
            desc->fragment_entry_point, &compiled, &error);
        if (status != RHI_OK) {
            set_last_error(status, "fragment shader: " + error);
            return nullptr;
        }
        compiled_fragment = std::move(compiled.spirv);
        effective.fragment_spirv = compiled_fragment.data();
        effective.fragment_spirv_size =
            static_cast<uint64_t>(compiled_fragment.size()) * sizeof(uint32_t);
        effective.fragment_entry_point =
            desc->fragment_entry_point != nullptr ? desc->fragment_entry_point
                                                  : RHI_SHADER_DEFAULT_FRAGMENT_ENTRY;
    }

    if (effective.vertex_spirv == nullptr || effective.fragment_spirv == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "pipeline requires vertex_spirv/vertex_shader_path and "
                       "fragment_spirv/fragment_shader_path");
        return nullptr;
    }
    if (effective.vertex_spirv_size == 0 || effective.fragment_spirv_size == 0 ||
        (effective.vertex_spirv_size % 4u) != 0u ||
        (effective.fragment_spirv_size % 4u) != 0u ||
        effective.vertex_spirv_size > kMaxShaderSizeBytes ||
        effective.fragment_spirv_size > kMaxShaderSizeBytes) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline SPIR-V size is invalid");
        return nullptr;
    }
    if (desc->vertex_stride == 0) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline vertex_stride must be > 0");
        return nullptr;
    }
    if (desc->vertex_attribute_count > 0 && desc->vertex_attributes == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline vertex_attributes is null");
        return nullptr;
    }
    if (desc->vertex_attribute_count > 32) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline has too many vertex attributes");
        return nullptr;
    }
    uint64_t used_locations = 0;
    for (uint32_t i = 0; i < desc->vertex_attribute_count; ++i) {
        const rhi_vertex_attribute_desc_t& attr = desc->vertex_attributes[i];
        const uint32_t size = vertex_format_size(attr.format);
        if (attr.location >= 32 || size == 0 || attr.offset > desc->vertex_stride ||
            size > desc->vertex_stride - attr.offset) {
            set_last_error(RHI_ERR_INVALID_ARGUMENT,
                           "pipeline vertex attribute is invalid or out of range");
            return nullptr;
        }
        const uint64_t bit = 1ull << attr.location;
        if ((used_locations & bit) != 0u) {
            set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline vertex attribute location duplicated");
            return nullptr;
        }
        used_locations |= bit;
    }
    if (!is_color_format(desc->color_format)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline color_format is not color-renderable");
        return nullptr;
    }
    if (desc->push_constant_size > RHI_PIPELINE_PUSH_CONSTANT_MAX_SIZE ||
        (desc->push_constant_size % 4u) != 0u) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline push_constant_size is invalid");
        return nullptr;
    }
    if (desc->push_constant_size > 0 && !valid_push_stage_mask(desc->push_constant_stages)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline push_constant_stages is invalid");
        return nullptr;
    }
    if (desc->push_constant_size == 0 && desc->push_constant_stages != 0u) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "pipeline push_constant_stages set with zero push_constant_size");
        return nullptr;
    }
    if (desc->cull_mode > RHI_CULL_BACK) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline cull_mode is invalid");
        return nullptr;
    }
    PipelineReflectData reflect{};
    std::string reflect_error;
    auto vertex_reflect = reflect_pipeline_stage(
        effective.vertex_spirv, effective.vertex_spirv_size, effective.vertex_entry_point,
        RHI_SHADER_STAGE_VERTEX, &reflect_error);
    if (!vertex_reflect.ok()) {
        set_last_error(vertex_reflect.status());
        return nullptr;
    }
    auto fragment_reflect = reflect_pipeline_stage(
        effective.fragment_spirv, effective.fragment_spirv_size, effective.fragment_entry_point,
        RHI_SHADER_STAGE_FRAGMENT, &reflect_error);
    if (!fragment_reflect.ok()) {
        set_last_error(fragment_reflect.status());
        return nullptr;
    }
    merge_reflect_data(&reflect, vertex_reflect.value());
    merge_reflect_data(&reflect, fragment_reflect.value());
    if (desc->push_constant_size > 0) {
        reflect.flags |= RHI_PIPELINE_REFLECT_HAS_PUSH_CONSTANTS;
    }

    auto result = device->impl->create_pipeline(effective);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    uint32_t index = 0;
    bool reused = false;
    for (uint32_t i = 0; i < device->pipelines.size(); ++i) {
        if (!device->pipelines[i].live) {
            index = i;
            reused = true;
            break;
        }
    }
    if (!reused) {
        device->pipelines.push_back(PipelineSlot{});
        index = static_cast<uint32_t>(device->pipelines.size() - 1);
    }
    PipelineSlot& slot = device->pipelines[index];
    slot.live = true;
    slot.impl = std::shared_ptr<BackendPipeline>(std::move(result.value()));
    slot.is_compute = false;
    slot.color_format = desc->color_format;
    slot.depth_format = effective.depth_format;
    slot.push_constant_size = desc->push_constant_size;
    slot.push_constant_stages = desc->push_constant_stages;
    slot.reflect_bindless_texture_count = reflect.bindless_texture_count;
    slot.reflect_bindless_sampler_count = reflect.bindless_sampler_count;
    slot.reflect_bindless_buffer_count = reflect.bindless_buffer_count;
    slot.reflect_bindless_storage_count = reflect.bindless_storage_count;
    slot.reflect_flags = reflect.flags;
    return make_pipeline_token(device, index, slot.generation);
}

extern "C" rhi_pipeline_t rhi_compute_pipeline_create(
    rhi_device_t device, const rhi_compute_pipeline_desc_t* desc) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    if (desc == nullptr || desc->struct_size < sizeof(rhi_compute_pipeline_desc_t)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "compute pipeline desc is null or struct_size mismatch");
        return nullptr;
    }
    if (desc->compute_shader_path != nullptr && desc->compute_shader_path[0] == '\0') {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "compute pipeline shader path is empty");
        return nullptr;
    }
    if (desc->compute_entry_point != nullptr && desc->compute_entry_point[0] == '\0') {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "compute pipeline entry point is empty");
        return nullptr;
    }
    if (desc->push_constant_size > RHI_PIPELINE_PUSH_CONSTANT_MAX_SIZE ||
        (desc->push_constant_size % 4u) != 0u) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "compute pipeline push_constant_size is invalid");
        return nullptr;
    }
    if (desc->push_constant_size == 0 && desc->push_constant_stages != 0u) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "compute pipeline push_constant_stages set with zero push_constant_size");
        return nullptr;
    }
    if (desc->push_constant_size > 0 &&
        desc->push_constant_stages != RHI_SHADER_STAGE_COMPUTE) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "compute pipeline push_constant_stages must be RHI_SHADER_STAGE_COMPUTE");
        return nullptr;
    }

    rhi_compute_pipeline_desc_t effective = *desc;
    std::vector<uint32_t> compiled_compute;
    if (desc->compute_shader_path != nullptr) {
        CompiledShader compiled;
        std::string error;
        const rhi_status_t status = CompileHlslFromFile(
            device, desc->compute_shader_path, RHI_SHADER_STAGE_COMPUTE,
            desc->compute_entry_point, &compiled, &error);
        if (status != RHI_OK) {
            set_last_error(status, "compute shader: " + error);
            return nullptr;
        }
        compiled_compute = std::move(compiled.spirv);
        effective.compute_spirv = compiled_compute.data();
        effective.compute_spirv_size =
            static_cast<uint64_t>(compiled_compute.size()) * sizeof(uint32_t);
        effective.compute_entry_point = desc->compute_entry_point != nullptr
                                            ? desc->compute_entry_point
                                            : RHI_SHADER_DEFAULT_COMPUTE_ENTRY;
    }
    if (effective.compute_spirv == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "compute pipeline requires compute_spirv/compute_shader_path");
        return nullptr;
    }
    if (effective.compute_spirv_size == 0 ||
        (effective.compute_spirv_size % 4u) != 0u ||
        effective.compute_spirv_size > kMaxShaderSizeBytes) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "compute pipeline SPIR-V size is invalid");
        return nullptr;
    }
    PipelineReflectData reflect{};
    std::string reflect_error;
    auto compute_reflect = reflect_pipeline_stage(
        effective.compute_spirv, effective.compute_spirv_size, effective.compute_entry_point,
        RHI_SHADER_STAGE_COMPUTE, &reflect_error);
    if (!compute_reflect.ok()) {
        set_last_error(compute_reflect.status());
        return nullptr;
    }
    merge_reflect_data(&reflect, compute_reflect.value());
    if (desc->push_constant_size > 0) {
        reflect.flags |= RHI_PIPELINE_REFLECT_HAS_PUSH_CONSTANTS;
    }
    auto result = device->impl->create_compute_pipeline(effective);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    uint32_t index = 0;
    bool reused = false;
    for (uint32_t i = 0; i < device->pipelines.size(); ++i) {
        if (!device->pipelines[i].live) {
            index = i;
            reused = true;
            break;
        }
    }
    if (!reused) {
        device->pipelines.push_back(PipelineSlot{});
        index = static_cast<uint32_t>(device->pipelines.size() - 1);
    }
    PipelineSlot& slot = device->pipelines[index];
    slot.live = true;
    slot.impl = std::shared_ptr<BackendPipeline>(std::move(result.value()));
    slot.is_compute = true;
    slot.color_format = 0;
    slot.push_constant_size = desc->push_constant_size;
    slot.push_constant_stages = desc->push_constant_stages;
    slot.reflect_bindless_texture_count = reflect.bindless_texture_count;
    slot.reflect_bindless_sampler_count = reflect.bindless_sampler_count;
    slot.reflect_bindless_buffer_count = reflect.bindless_buffer_count;
    slot.reflect_bindless_storage_count = reflect.bindless_storage_count;
    slot.reflect_flags = reflect.flags;
    return make_pipeline_token(device, index, slot.generation);
}

extern "C" rhi_status_t rhi_pipeline_reflect(rhi_pipeline_t pipeline,
                                             rhi_pipeline_reflect_t* out) {
    using namespace rookie::rhi;
    if (pipeline == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "pipeline is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    rhi_device* device = handle_device_or_null(pipeline);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "pipeline is stale or device destroyed");
        return RHI_ERR_STALE_HANDLE;
    }
    if (out == nullptr || out->struct_size < sizeof(rhi_pipeline_reflect_t)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "pipeline reflect out is null or struct_size mismatch");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    std::lock_guard lock(device->mutex);
    PipelineSlot* slot = nullptr;
    const HandleCheck check = check_handle(pipeline, device->pipelines, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error(RHI_ERR_STALE_HANDLE, "pipeline is stale");
        return RHI_ERR_STALE_HANDLE;
    }
    out->bindless_texture_count = slot->reflect_bindless_texture_count;
    out->bindless_sampler_count = slot->reflect_bindless_sampler_count;
    out->bindless_buffer_count = slot->reflect_bindless_buffer_count;
    out->bindless_storage_count = slot->reflect_bindless_storage_count;
    out->flags = slot->reflect_flags;
    clear_last_error();
    return RHI_OK;
}

extern "C" void rhi_pipeline_destroy(rhi_pipeline_t pipeline) {
    using namespace rookie::rhi;
    if (pipeline == nullptr) {
        return;
    }
    rhi_device* device = handle_device_or_null(pipeline);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "pipeline is stale or device destroyed");
        return;
    }
    std::lock_guard lock(device->mutex);
    PipelineSlot* slot = nullptr;
    const HandleCheck check = check_handle(pipeline, device->pipelines, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error(RHI_ERR_STALE_HANDLE, "pipeline is stale");
        return;
    }
    pipeline->token.alive = false;
    slot->live = false;
    slot->generation = (slot->generation % 0xFFFFFFFFu) + 1u;
    slot->is_compute = false;
    slot->color_format = 0;
    slot->depth_format = 0;
    slot->push_constant_size = 0;
    slot->push_constant_stages = 0;
    std::shared_ptr<BackendPipeline> impl = std::move(slot->impl);
    if (!impl) {
        return;
    }
    if (all_queues_idle(device)) {
        impl.reset();
    } else {
        device->deferred_pipelines.push_back(std::move(impl));
    }
}

extern "C" void rhi_cmd_begin_render(rhi_cmd_t cmd, const rhi_render_target_desc_t* target) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        if (!error.ok()) {
            set_last_error(error);
        }
        return;
    }
    if (target == nullptr || target->struct_size < RHI_RENDER_TARGET_DESC_V1_SIZE ||
        (target->struct_size < sizeof(rhi_render_target_desc_t) &&
         target->struct_size != RHI_RENDER_TARGET_DESC_V1_SIZE)) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "render target desc is null or struct_size mismatch"));
        return;
    }
    const rhi_render_target_desc_t render_target = snapshot_render_target_desc(target);
    if (slot->in_render) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "render target already active in this command list"));
        return;
    }
    if (render_target.load_op > RHI_LOAD_OP_CLEAR ||
        render_target.depth_load_op > RHI_LOAD_OP_CLEAR) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT, "render load_op is invalid"));
        return;
    }
    if (render_target.color_texture == nullptr ||
        handle_device_or_null(render_target.color_texture) != device) {
        record_command_error(
            device, slot,
            make_status(render_target.color_texture == nullptr ? RHI_ERR_INVALID_ARGUMENT
                                                               : RHI_ERR_STALE_HANDLE,
                        "render color_texture is invalid or from another device"));
        return;
    }
    ResourceSlot* resource = nullptr;
    const HandleCheck rcheck =
        check_handle(render_target.color_texture, device->resources, &resource);
    if (rcheck != HandleCheck::kOk || !resource->is_texture) {
        record_command_error(
            device, slot,
            make_status(rcheck == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                      : RHI_ERR_INVALID_ARGUMENT,
                        "render color_texture must be a live texture"));
        return;
    }
    if ((resource->usage & RHI_USAGE_COLOR_ATTACHMENT) == 0u) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_VALIDATION,
                        "render color_texture was not created with RHI_USAGE_COLOR_ATTACHMENT"));
        return;
    }
    if (!is_color_format(resource->format)) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "render color_texture format is not color-renderable"));
        return;
    }
    if (command_resource_layout(slot, render_target.color_texture, *resource) !=
        RHI_LAYOUT_COLOR_ATTACHMENT) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_VALIDATION,
                        "render color_texture must be in RHI_LAYOUT_COLOR_ATTACHMENT"));
        return;
    }
    ResourceSlot* depth_resource = nullptr;
    if (render_target.depth_texture != nullptr) {
        if (handle_device_or_null(render_target.depth_texture) != device) {
            record_command_error(device, slot,
                                 make_status(RHI_ERR_STALE_HANDLE,
                                             "render depth_texture is from another device"));
            return;
        }
        const HandleCheck dcheck =
            check_handle(render_target.depth_texture, device->resources, &depth_resource);
        if (dcheck != HandleCheck::kOk || !depth_resource->is_texture) {
            record_command_error(
                device, slot,
                make_status(dcheck == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                          : RHI_ERR_INVALID_ARGUMENT,
                            "render depth_texture must be a live texture"));
            return;
        }
        if ((depth_resource->usage & RHI_USAGE_DEPTH_STENCIL) == 0u) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_VALIDATION,
                            "render depth_texture was not created with RHI_USAGE_DEPTH_STENCIL"));
            return;
        }
        if (!is_depth_format(depth_resource->format)) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_VALIDATION,
                            "render depth_texture format is not depth-renderable"));
            return;
        }
        if (depth_resource->width != resource->width ||
            depth_resource->height != resource->height) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_VALIDATION,
                            "render depth_texture dimensions must match color_texture"));
            return;
        }
        if (command_resource_layout(slot, render_target.depth_texture, *depth_resource) !=
            RHI_LAYOUT_DEPTH_STENCIL_ATTACHMENT) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_VALIDATION,
                            "render depth_texture must be in "
                            "RHI_LAYOUT_DEPTH_STENCIL_ATTACHMENT"));
            return;
        }
    }
    retain_command_resource(slot, render_target.color_texture, *resource);
    if (depth_resource != nullptr) {
        retain_command_resource(slot, render_target.depth_texture, *depth_resource);
    }
    slot->impl->begin_render(resource->impl.get(),
                             depth_resource != nullptr ? depth_resource->impl.get() : nullptr,
                             render_target.load_op, render_target.clear_color,
                             render_target.depth_load_op, render_target.clear_depth,
                             render_target.clear_stencil, resource->width, resource->height);
    slot->in_render = true;
    slot->bound_pipeline = nullptr;
    slot->render_color_format = resource->format;
    slot->render_depth_format =
        depth_resource != nullptr ? depth_resource->format : 0u;
}

extern "C" void rhi_cmd_end_render(rhi_cmd_t cmd) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        if (!error.ok()) {
            set_last_error(error);
        }
        return;
    }
    if (!slot->in_render) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "rhi_cmd_end_render without an active render target"));
        return;
    }
    slot->impl->end_render();
    slot->in_render = false;
    slot->bound_pipeline = nullptr;
    slot->render_color_format = 0;
    slot->render_depth_format = 0;
}

extern "C" void rhi_cmd_set_viewport(rhi_cmd_t cmd, const rhi_viewport_t* viewport) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        if (!error.ok()) {
            set_last_error(error);
        }
        return;
    }
    if (!slot->in_render) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "viewport can only be set inside a render pass"));
        return;
    }
    if (viewport == nullptr || !(viewport->width > 0.0F) || !(viewport->height > 0.0F) ||
        viewport->min_depth < 0.0F || viewport->max_depth > 1.0F ||
        viewport->min_depth > viewport->max_depth) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT, "viewport is invalid"));
        return;
    }
    slot->impl->set_viewport(*viewport);
}

extern "C" void rhi_cmd_set_scissor(rhi_cmd_t cmd, const rhi_scissor_t* scissor) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        if (!error.ok()) {
            set_last_error(error);
        }
        return;
    }
    if (!slot->in_render) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "scissor can only be set inside a render pass"));
        return;
    }
    if (scissor == nullptr || scissor->width == 0u || scissor->height == 0u) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT, "scissor is invalid"));
        return;
    }
    slot->impl->set_scissor(*scissor);
}

extern "C" void rhi_cmd_bind_pipeline(rhi_cmd_t cmd, rhi_pipeline_t pipeline) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        if (!error.ok()) {
            set_last_error(error);
        }
        return;
    }
    if (pipeline == nullptr || handle_device_or_null(pipeline) != device) {
        record_command_error(
            device, slot,
            make_status(pipeline == nullptr ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE,
                        "pipeline is invalid or from another device"));
        return;
    }
    PipelineSlot* pipeline_slot = nullptr;
    const HandleCheck pcheck = check_handle(pipeline, device->pipelines, &pipeline_slot);
    if (pcheck != HandleCheck::kOk) {
        record_command_error(
            device, slot,
            make_status(pcheck == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                      : RHI_ERR_INVALID_ARGUMENT,
                        "pipeline is invalid"));
        return;
    }
    if (slot->in_render) {
        if (pipeline_slot->is_compute) {
            record_command_error(device, slot,
                                 make_status(RHI_ERR_VALIDATION,
                                             "compute pipeline cannot be bound inside a render pass"));
            return;
        }
        if (pipeline_slot->color_format != slot->render_color_format) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_VALIDATION,
                            "pipeline color_format does not match the active render target"));
            return;
        }
        if (pipeline_slot->depth_format != slot->render_depth_format) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_VALIDATION,
                            "pipeline depth_format does not match the active render target"));
            return;
        }
    } else if (!pipeline_slot->is_compute) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "graphics pipeline must be bound inside an active render "
                                         "target"));
        return;
    }
    if (std::find(slot->pipeline_refs.begin(), slot->pipeline_refs.end(), pipeline) ==
        slot->pipeline_refs.end()) {
        slot->pipeline_refs.push_back(pipeline);
    }
    slot->bound_pipeline = pipeline;
    slot->pipeline_keepalive.push_back(pipeline_slot->impl);
    slot->impl->bind_pipeline(pipeline_slot->impl.get());
}

extern "C" void rhi_cmd_bind_vertex_buffer(rhi_cmd_t cmd, rhi_resource_t buffer, uint64_t offset) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        if (!error.ok()) {
            set_last_error(error);
        }
        return;
    }
    if (!slot->in_render) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "vertex buffer binding requires an active render target"));
        return;
    }
    if (buffer == nullptr || handle_device_or_null(buffer) != device) {
        record_command_error(
            device, slot,
            make_status(buffer == nullptr ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE,
                        "vertex buffer is invalid or from another device"));
        return;
    }
    ResourceSlot* resource = nullptr;
    const HandleCheck check = check_handle(buffer, device->resources, &resource);
    if (check != HandleCheck::kOk || !resource->is_buffer) {
        record_command_error(
            device, slot,
            make_status(check == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                      : RHI_ERR_INVALID_ARGUMENT,
                        "vertex buffer must be a live buffer"));
        return;
    }
    if (validation_enabled(device) && (resource->usage & RHI_USAGE_VERTEX) == 0u) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "vertex buffer was not created with RHI_USAGE_VERTEX"));
        return;
    }
    if (offset > resource->size_bytes) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "vertex buffer offset is out of bounds"));
        return;
    }
    retain_command_resource(slot, buffer, *resource);
    slot->impl->bind_vertex_buffer(resource->impl.get(), offset);
}

extern "C" void rhi_cmd_bind_index_buffer(rhi_cmd_t cmd, rhi_resource_t buffer, uint64_t offset,
                                          uint32_t index_type) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        if (!error.ok()) {
            set_last_error(error);
        }
        return;
    }
    if (!slot->in_render) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "index buffer binding requires an active render target"));
        return;
    }
    if (index_type > RHI_INDEX_TYPE_UINT32) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT, "index_type is invalid"));
        return;
    }
    if (buffer == nullptr || handle_device_or_null(buffer) != device) {
        record_command_error(
            device, slot,
            make_status(buffer == nullptr ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE,
                        "index buffer is invalid or from another device"));
        return;
    }
    ResourceSlot* resource = nullptr;
    const HandleCheck check = check_handle(buffer, device->resources, &resource);
    if (check != HandleCheck::kOk || !resource->is_buffer) {
        record_command_error(
            device, slot,
            make_status(check == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                      : RHI_ERR_INVALID_ARGUMENT,
                        "index buffer must be a live buffer"));
        return;
    }
    if (validation_enabled(device) && (resource->usage & RHI_USAGE_INDEX) == 0u) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "index buffer was not created with RHI_USAGE_INDEX"));
        return;
    }
    const uint64_t index_size = index_type == RHI_INDEX_TYPE_UINT16 ? 2u : 4u;
    if (offset > resource->size_bytes || (offset % index_size) != 0u) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "index buffer offset is out of bounds or misaligned"));
        return;
    }
    retain_command_resource(slot, buffer, *resource);
    slot->impl->bind_index_buffer(resource->impl.get(), offset, index_type);
}

extern "C" void rhi_cmd_push_constants(rhi_cmd_t cmd, uint32_t stage_mask, uint32_t offset,
                                       uint32_t size, const void* data) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        if (!error.ok()) {
            set_last_error(error);
        }
        return;
    }
    if (slot->bound_pipeline == nullptr) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "push constants require a bound pipeline"));
        return;
    }
    PipelineSlot* pipeline_slot = nullptr;
    const HandleCheck pcheck =
        check_handle(slot->bound_pipeline, device->pipelines, &pipeline_slot);
    if (pcheck != HandleCheck::kOk) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_STALE_HANDLE,
                                         "bound pipeline is stale before push_constants"));
        return;
    }
    if (slot->in_render && pipeline_slot->is_compute) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "compute push constants cannot be recorded inside a "
                                         "render pass"));
        return;
    }
    if (!slot->in_render && !pipeline_slot->is_compute) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "push constants outside a render pass require a compute "
                                         "pipeline"));
        return;
    }
    if (!valid_push_stage_mask(stage_mask) || data == nullptr || size == 0 ||
        (offset % 4u) != 0u || (size % 4u) != 0u ||
        offset > pipeline_slot->push_constant_size ||
        size > pipeline_slot->push_constant_size - offset) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "push constant range is invalid or exceeds pipeline limit"));
        return;
    }
    if ((stage_mask & ~pipeline_slot->push_constant_stages) != 0u) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_VALIDATION,
                        "push constant stage_mask is not declared by the bound pipeline"));
        return;
    }
    slot->impl->push_constants(stage_mask, offset, size, data);
}

extern "C" void rhi_cmd_draw(rhi_cmd_t cmd, uint32_t vertex_count, uint32_t instance_count,
                             uint32_t first_vertex, uint32_t first_instance) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        if (!error.ok()) {
            set_last_error(error);
        }
        return;
    }
    if (!slot->in_render || slot->bound_pipeline == nullptr) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "draw requires an active render target and bound pipeline"));
        return;
    }
    PipelineSlot* pipeline_slot = nullptr;
    if (check_handle(slot->bound_pipeline, device->pipelines, &pipeline_slot) != HandleCheck::kOk) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_STALE_HANDLE,
                                         "bound pipeline is stale before draw"));
        return;
    }
    if (vertex_count == 0 || instance_count == 0) {
        return;
    }
    slot->impl->draw(vertex_count, instance_count, first_vertex, first_instance);
    ++slot->draw_calls;
}

extern "C" void rhi_cmd_draw_indexed(rhi_cmd_t cmd, uint32_t index_count, uint32_t instance_count,
                                     uint32_t first_index, int32_t vertex_offset,
                                     uint32_t first_instance) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        if (!error.ok()) {
            set_last_error(error);
        }
        return;
    }
    if (!slot->in_render || slot->bound_pipeline == nullptr) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "indexed draw requires an active render target and pipeline"));
        return;
    }
    PipelineSlot* pipeline_slot = nullptr;
    if (check_handle(slot->bound_pipeline, device->pipelines, &pipeline_slot) != HandleCheck::kOk) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_STALE_HANDLE,
                                         "bound pipeline is stale before draw_indexed"));
        return;
    }
    if (index_count == 0 || instance_count == 0) {
        return;
    }
    slot->impl->draw_indexed(index_count, instance_count, first_index, vertex_offset,
                             first_instance);
    ++slot->draw_calls;
}

extern "C" void rhi_cmd_dispatch(rhi_cmd_t cmd, uint32_t group_count_x, uint32_t group_count_y,
                                 uint32_t group_count_z) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        if (!error.ok()) {
            set_last_error(error);
        }
        return;
    }
    if (slot->in_render) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "dispatch cannot be recorded inside a render pass"));
        return;
    }
    if (slot->bound_pipeline == nullptr) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "dispatch requires a bound compute pipeline"));
        return;
    }
    PipelineSlot* pipeline_slot = nullptr;
    if (check_handle(slot->bound_pipeline, device->pipelines, &pipeline_slot) != HandleCheck::kOk) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_STALE_HANDLE,
                                         "bound pipeline is stale before dispatch"));
        return;
    }
    if (!pipeline_slot->is_compute) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "dispatch requires a bound compute pipeline"));
        return;
    }
    if (group_count_x == 0 || group_count_y == 0 || group_count_z == 0) {
        return;
    }
    const rookie::base::Status status =
        slot->impl->dispatch(group_count_x, group_count_y, group_count_z);
    if (!status.ok()) {
        record_command_error(device, slot, status);
        return;
    }
    ++slot->dispatches;
}

extern "C" void rhi_cmd_copy_texture_to_buffer(rhi_cmd_t cmd, rhi_resource_t texture,
                                               rhi_resource_t buffer, uint64_t buffer_offset) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        if (!error.ok()) {
            set_last_error(error);
        }
        return;
    }
    if (slot->in_render) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_VALIDATION,
                        "texture-to-buffer copy must be recorded outside a render target"));
        return;
    }
    if (texture == nullptr || buffer == nullptr) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "copy texture/buffer is null"));
        return;
    }
    if (handle_device_or_null(texture) != device || handle_device_or_null(buffer) != device) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_STALE_HANDLE,
                                         "copy texture/buffer is stale or from another device"));
        return;
    }
    ResourceSlot* texture_slot = nullptr;
    ResourceSlot* buffer_slot = nullptr;
    const HandleCheck texture_check =
        check_handle(texture, device->resources, &texture_slot);
    const HandleCheck buffer_check = check_handle(buffer, device->resources, &buffer_slot);
    if (texture_check != HandleCheck::kOk || !texture_slot->is_texture ||
        buffer_check != HandleCheck::kOk || !buffer_slot->is_buffer) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_INVALID_ARGUMENT,
                        "copy requires a live texture and a live buffer"));
        return;
    }
    if ((texture_slot->usage & RHI_USAGE_TRANSFER_SRC) == 0u ||
        (buffer_slot->usage & RHI_USAGE_TRANSFER_DST) == 0u) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_VALIDATION,
                        "copy resources must have TRANSFER_SRC/TRANSFER_DST usage"));
        return;
    }
    if (command_resource_layout(slot, texture, *texture_slot) != RHI_LAYOUT_TRANSFER_SRC) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_VALIDATION,
                        "copy texture must be in RHI_LAYOUT_TRANSFER_SRC"));
        return;
    }
    const uint32_t bpp = format_bytes_per_pixel(texture_slot->format);
    const uint64_t pixels =
        static_cast<uint64_t>(texture_slot->width) * static_cast<uint64_t>(texture_slot->height);
    if (bpp == 0 || pixels == 0 ||
        pixels > std::numeric_limits<uint64_t>::max() / bpp) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "copy texture format/size is unsupported"));
        return;
    }
    const uint64_t required = pixels * bpp;
    if ((buffer_offset % 4u) != 0u || buffer_offset > buffer_slot->size_bytes ||
        required > buffer_slot->size_bytes - buffer_offset) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "copy buffer_offset or size is out of bounds"));
        return;
    }
    retain_command_resource(slot, texture, *texture_slot);
    retain_command_resource(slot, buffer, *buffer_slot);
    slot->impl->copy_texture_to_buffer(texture_slot->impl.get(), buffer_slot->impl.get(),
                                       buffer_offset);
}
