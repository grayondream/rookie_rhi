#include "core/core_internal.h"

#include <string>
#include <utility>
#include <vector>

#include "shader_compiler.h"

namespace rookie::rhi {
namespace {

rhi_shader* make_shader_token(rhi_device* device, uint32_t index, uint32_t generation) {
    device->shader_tokens.push_back(rhi_shader{});
    rhi_shader* token = &device->shader_tokens.back();
    token->token.device = device;
    token->token.index = index;
    token->token.generation = generation;
    token->token.alive = true;
    token->token.magic = kMagicShader;
    return token;
}

}  // namespace
}  // namespace rookie::rhi

extern "C" rhi_shader_t rhi_shader_compile(rhi_device_t device, const rhi_shader_desc_t* desc) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    if (desc == nullptr || desc->struct_size != sizeof(rhi_shader_desc_t)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "shader desc is null or struct_size mismatch");
        return nullptr;
    }
    if (desc->stage != RHI_SHADER_STAGE_VERTEX && desc->stage != RHI_SHADER_STAGE_FRAGMENT &&
        desc->stage != RHI_SHADER_STAGE_COMPUTE) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "shader stage must be exactly one of vertex/fragment/compute");
        return nullptr;
    }
    if (desc->shader_path == nullptr || desc->shader_path[0] == '\0') {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "shader_path is null or empty");
        return nullptr;
    }
    if (desc->entry_point != nullptr && desc->entry_point[0] == '\0') {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "shader entry_point is empty");
        return nullptr;
    }

    CompiledShader compiled;
    std::string error;
    const rhi_status_t status = CompileHlslFromFile(
        device, desc->shader_path, desc->stage, desc->entry_point, &compiled, &error);
    if (status != RHI_OK) {
        set_last_error(status, error);
        return nullptr;
    }

    std::lock_guard lock(device->mutex);
    uint32_t index = 0;
    bool reused = false;
    for (uint32_t i = 0; i < device->shaders.size(); ++i) {
        if (!device->shaders[i].live) {
            index = i;
            reused = true;
            break;
        }
    }
    if (!reused) {
        device->shaders.push_back(ShaderSlot{});
        index = static_cast<uint32_t>(device->shaders.size() - 1);
    }
    ShaderSlot& slot = device->shaders[index];
    slot.live = true;
    slot.spirv = std::move(compiled.spirv);
    slot.cache_hit = compiled.cache_hit ? 1u : 0u;
    slot.cache_key = std::move(compiled.cache_key);
    slot.cache_path = std::move(compiled.cache_path);
    return make_shader_token(device, index, slot.generation);
}

extern "C" void rhi_shader_destroy(rhi_shader_t shader) {
    using namespace rookie::rhi;
    if (shader == nullptr) {
        return;
    }
    rhi_device* device = handle_device_or_null(shader);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "shader is stale or device destroyed");
        return;
    }
    std::lock_guard lock(device->mutex);
    ShaderSlot* slot = nullptr;
    const HandleCheck check = check_handle(shader, device->shaders, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error(check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT
                                                   : RHI_ERR_STALE_HANDLE,
                       "shader is invalid or stale");
        return;
    }
    shader->token.alive = false;
    slot->live = false;
    slot->generation = (slot->generation % 0xFFFFFFFFu) + 1u;
    slot->spirv.clear();
    slot->cache_hit = 0;
    slot->cache_key.clear();
    slot->cache_path.clear();
    slot->compiler_version.clear();
}

extern "C" const uint32_t* rhi_shader_get_spirv(rhi_shader_t shader, uint64_t* out_size_bytes) {
    using namespace rookie::rhi;
    if (shader == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "shader is null");
        return nullptr;
    }
    rhi_device* device = handle_device_or_null(shader);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "shader is stale or device destroyed");
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    ShaderSlot* slot = nullptr;
    const HandleCheck check = check_handle(shader, device->shaders, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error(check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT
                                                   : RHI_ERR_STALE_HANDLE,
                       "shader is invalid or stale");
        return nullptr;
    }
    if (out_size_bytes != nullptr) {
        *out_size_bytes = static_cast<uint64_t>(slot->spirv.size()) * sizeof(uint32_t);
    }
    return slot->spirv.data();
}

extern "C" uint32_t rhi_shader_cache_hit(rhi_shader_t shader) {
    using namespace rookie::rhi;
    if (shader == nullptr) {
        return 0u;
    }
    rhi_device* device = handle_device_or_null(shader);
    if (device == nullptr) {
        return 0u;
    }
    std::lock_guard lock(device->mutex);
    ShaderSlot* slot = nullptr;
    const HandleCheck check = check_handle(shader, device->shaders, &slot);
    if (check != HandleCheck::kOk) {
        return 0u;
    }
    return slot->cache_hit;
}
