#include "core/core_internal.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <string>

#include "backends/backend_factory.h"

namespace rookie::rhi {
namespace {

constexpr uint32_t kKnownUsageMask =
    RHI_USAGE_SAMPLED | RHI_USAGE_STORAGE | RHI_USAGE_COLOR_ATTACHMENT |
    RHI_USAGE_DEPTH_STENCIL | RHI_USAGE_TRANSFER_SRC | RHI_USAGE_TRANSFER_DST |
    RHI_USAGE_VERTEX | RHI_USAGE_INDEX | RHI_USAGE_INDIRECT | RHI_USAGE_UNIFORM |
    RHI_USAGE_HOST_MAPPED;

rhi_resource* make_resource_token(rhi_device* device, uint32_t index, uint32_t generation) {
    device->resource_tokens.push_back(rhi_resource{});
    rhi_resource* token = &device->resource_tokens.back();
    token->token.device = device;
    token->token.index = index;
    token->token.generation = generation;
    token->token.alive = true;
    token->token.magic = kMagicResource;
    return token;
}

rhi_memory* make_memory_token(rhi_device* device, uint32_t index, uint32_t generation) {
    device->memory_tokens.push_back(rhi_memory{});
    rhi_memory* token = &device->memory_tokens.back();
    token->token.device = device;
    token->token.index = index;
    token->token.generation = generation;
    token->token.alive = true;
    token->token.magic = kMagicMemory;
    return token;
}

rhi_video_frame* make_frame_token(rhi_device* device, uint32_t index, uint32_t generation) {
    device->video_frame_tokens.push_back(rhi_video_frame{});
    rhi_video_frame* token = &device->video_frame_tokens.back();
    token->token.device = device;
    token->token.index = index;
    token->token.generation = generation;
    token->token.alive = true;
    token->token.magic = kMagicVideoFrame;
    return token;
}

uint32_t allocate_resource_slot(rhi_device* device) {
    for (uint32_t i = 0; i < device->resources.size(); ++i) {
        if (!device->resources[i].live) {
            return i;
        }
    }
    device->resources.push_back(ResourceSlot{});
    return static_cast<uint32_t>(device->resources.size() - 1);
}

rookie::base::Status validate_texture_desc(const rhi_texture_desc_t* desc) {
    if (desc == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "texture desc is null");
    }
    if (desc->struct_size < sizeof(rhi_texture_desc_t)) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "texture desc struct_size mismatch");
    }
    if (desc->width == 0 || desc->height == 0 || desc->depth == 0) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "texture dimensions must be non-zero");
    }
    if (desc->mip_levels == 0 || desc->array_layers == 0) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "mip_levels and array_layers must be >= 1");
    }
    if (desc->sample_count != 1 && desc->sample_count != 2 && desc->sample_count != 4 &&
        desc->sample_count != 8) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "unsupported sample_count");
    }
    if (desc->format < RHI_FORMAT_R8_UNORM || desc->format > RHI_FORMAT_D24_UNORM_S8_UINT) {
        return make_status(RHI_ERR_INVALID_ARGUMENT,
                           "format is unknown or not a single-plane texture format");
    }
    if (desc->usage == 0 || (desc->usage & ~kKnownUsageMask) != 0u) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "texture usage is empty or has unknown bits");
    }
    if ((desc->usage & RHI_USAGE_COLOR_ATTACHMENT) != 0u &&
        (desc->usage & RHI_USAGE_DEPTH_STENCIL) != 0u) {
        return make_status(RHI_ERR_INVALID_ARGUMENT,
                           "COLOR_ATTACHMENT and DEPTH_STENCIL are mutually exclusive");
    }
    if ((desc->flags & ~static_cast<uint32_t>(RHI_TEXTURE_SHARE_EXTERNAL)) != 0u) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "unknown texture flags");
    }
    constexpr uint32_t kMaxDimension = 32768;
    if (desc->width > kMaxDimension || desc->height > kMaxDimension || desc->depth > kMaxDimension) {
        return make_status(RHI_ERR_UNSUPPORTED, "texture dimensions exceed device limit");
    }
    return rookie::base::Status::success();
}

rookie::base::Status validate_buffer_desc(const rhi_buffer_desc_t* desc) {
    if (desc == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "buffer desc is null");
    }
    if (desc->struct_size < sizeof(rhi_buffer_desc_t)) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "buffer desc struct_size mismatch");
    }
    if (desc->size == 0) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "buffer size must be > 0");
    }
    if (desc->usage == 0 || (desc->usage & ~kKnownUsageMask) != 0u) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "buffer usage is empty or has unknown bits");
    }
    if ((desc->usage & (RHI_USAGE_COLOR_ATTACHMENT | RHI_USAGE_DEPTH_STENCIL)) != 0u) {
        return make_status(RHI_ERR_INVALID_ARGUMENT,
                           "attachment usages are not valid for buffers");
    }
    if (desc->memory_type > RHI_MEMORY_HOST_VISIBLE) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "unknown buffer memory_type");
    }
    return rookie::base::Status::success();
}

rookie::base::Status validate_sampler_desc(const rhi_sampler_desc_t* desc) {
    if (desc == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "sampler desc is null");
    }
    if (desc->struct_size < sizeof(rhi_sampler_desc_t)) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "sampler desc struct_size mismatch");
    }
    if (desc->min_filter > RHI_FILTER_LINEAR_MIPMAP_LINEAR ||
        desc->mag_filter > RHI_FILTER_LINEAR_MIPMAP_LINEAR ||
        desc->mip_filter > RHI_FILTER_LINEAR_MIPMAP_LINEAR) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "unknown sampler filter");
    }
    if (desc->address_u > RHI_ADDRESS_MIRROR_CLAMP_TO_EDGE ||
        desc->address_v > RHI_ADDRESS_MIRROR_CLAMP_TO_EDGE ||
        desc->address_w > RHI_ADDRESS_MIRROR_CLAMP_TO_EDGE) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "unknown sampler address mode");
    }
    return rookie::base::Status::success();
}

bool is_single_plane_format(uint32_t format) noexcept {
    return format >= RHI_FORMAT_R8_UNORM && format <= RHI_FORMAT_D24_UNORM_S8_UINT;
}

uint32_t external_handle_capability(uint32_t handle_type) noexcept {
    switch (handle_type) {
        case RHI_HANDLE_D3D12_SHARED:
            return RHI_EXTERNAL_D3D12_SHARED;
        case RHI_HANDLE_VULKAN_FD:
            return RHI_EXTERNAL_VULKAN_FD;
        case RHI_HANDLE_IOSURFACE:
            return RHI_EXTERNAL_IOSURFACE;
        case RHI_HANDLE_AHB:
            return RHI_EXTERNAL_AHB;
        case RHI_HANDLE_EGL_IMAGE:
            return RHI_EXTERNAL_EGL;
        default:
            return 0;
    }
}

const char* external_handle_name(uint32_t handle_type) noexcept {
    switch (handle_type) {
        case RHI_HANDLE_D3D12_SHARED:
            return "d3d12_shared";
        case RHI_HANDLE_VULKAN_FD:
            return "vulkan_fd";
        case RHI_HANDLE_IOSURFACE:
            return "iosurface";
        case RHI_HANDLE_AHB:
            return "ahb";
        case RHI_HANDLE_EGL_IMAGE:
            return "egl_image";
        default:
            return "unknown";
    }
}

rookie::base::Status validate_external_desc(rhi_device* device, const rhi_external_memory_desc_t* desc) {
    if (desc == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "external memory desc is null");
    }
    if (desc->struct_size < sizeof(rhi_external_memory_desc_t)) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "external memory desc struct_size mismatch");
    }
    if (desc->handle_type < RHI_HANDLE_D3D12_SHARED || desc->handle_type > RHI_HANDLE_EGL_IMAGE) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "unknown external handle_type");
    }
    if (desc->native_handle == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "external native_handle is null");
    }
    if (desc->plane.struct_size < sizeof(rhi_plane_layout_t)) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "plane layout struct_size mismatch");
    }
    if (desc->plane.width == 0 || desc->plane.height == 0) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "plane dimensions must be non-zero");
    }
    if (!is_single_plane_format(desc->plane.format)) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "plane format must be single-plane");
    }
    if (desc->external_fence != nullptr) {
        if (handle_device_or_null(desc->external_fence) != device) {
            return make_status(RHI_ERR_STALE_HANDLE,
                               "external_fence is stale or from another device");
        }
        TimelineSlot* slot = nullptr;
        const HandleCheck check = check_handle(desc->external_fence, device->timelines, &slot);
        if (check == HandleCheck::kNull) {
            return make_status(RHI_ERR_INVALID_ARGUMENT, "external_fence is null");
        }
        if (check == HandleCheck::kStale) {
            return make_status(RHI_ERR_STALE_HANDLE, "external_fence is stale");
        }
    }
    const uint32_t handle_cap = external_handle_capability(desc->handle_type);
    const std::string backend = backend_name(device->backend);
    if ((device->caps.external & RHI_EXTERNAL_IMPORT) == 0u ||
        (device->caps.external & handle_cap) == 0u) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           std::string("external:") + external_handle_name(desc->handle_type) +
                               " unsupported on " + backend);
    }
    return rookie::base::Status::success();
}

void release_bindless_entry(rhi_device* device, uint32_t bindless_slot, uint32_t kind,
                            uint32_t expected_resource_index, bool check_owner) {
    if (bindless_slot == 0 || bindless_slot >= device->bindless_slots.size() ||
        kind < 1 || kind > 4) {
        return;
    }
    BindlessSlot& bs = device->bindless_slots[bindless_slot];
    if (!bs.used || bs.kind != kind) {
        return;
    }
    if (check_owner && bs.resource_index != expected_resource_index) {
        return;
    }
    bs.used = false;
    bs.resource_index = kInvalidIndex;
    bs.resource_generation = 0;
    bs.generation = (bs.generation % 255u) + 1u;
    if (device->bindless_count[kind] > 0) {
        --device->bindless_count[kind];
    }
}

void release_bindless_for_slot(rhi_device* device, ResourceSlot& slot, uint32_t slot_index,
                               std::vector<DeferredBindlessRelease>* deferred) {
    for (uint32_t kind = 1; kind <= 4; ++kind) {
        const uint32_t handle = slot.bindless_handles[kind];
        if (handle == RHI_BINDLESS_HANDLE_INVALID) {
            continue;
        }
        const uint32_t bindless_slot = handle >> 12;
        if (deferred != nullptr) {
            deferred->push_back({bindless_slot, kind});
        } else {
            release_bindless_entry(device, bindless_slot, kind, slot_index, true);
        }
        slot.bindless_handles[kind] = RHI_BINDLESS_HANDLE_INVALID;
    }
}

void destroy_resource_slot(rhi_device* device, uint32_t slot_index) {
    if (slot_index >= device->resources.size()) {
        return;
    }
    ResourceSlot& slot = device->resources[slot_index];
    if (!slot.live) {
        return;
    }
    bool busy = false;
    if (slot.impl) {
        for (QueueSlot& queue : device->queues) {
            if (queue.live && queue.impl != nullptr) {
                queue.impl->poll_completed();
                if (!queue.impl->is_idle()) {
                    busy = true;
                    break;
                }
            }
        }
    }
    std::vector<DeferredBindlessRelease> deferred_bindless;
    release_bindless_for_slot(device, slot, slot_index, busy ? &deferred_bindless : nullptr);
    if (slot.alias_memory && slot.memory_index < device->memories.size()) {
        MemorySlot& memory = device->memories[slot.memory_index];
        if (memory.live && memory.alias_count > 0) {
            --memory.alias_count;
        }
    }
    slot.live = false;
    slot.generation = (slot.generation % 0xFFFFFFFFu) + 1u;
    slot.handle = nullptr;
    slot.kind = RHI_RESOURCE_UNKNOWN;
    slot.size_bytes = 0;
    slot.format = 0;
    slot.width = 0;
    slot.height = 0;
    slot.depth = 0;
    slot.plane_group = 0;
    slot.usage = 0;
    slot.flags = 0;
    slot.is_buffer = false;
    slot.is_texture = false;
    slot.is_sampler = false;
    slot.mip_levels = 1;
    slot.array_layers = 1;
    slot.layout = RHI_LAYOUT_UNDEFINED;
    slot.subresource_layouts.clear();
    slot.alias_memory = false;
    slot.memory_index = kInvalidIndex;
    slot.memory_offset = 0;

    std::shared_ptr<BackendResource> impl = std::move(slot.impl);
    if (!impl) {
        for (const DeferredBindlessRelease& entry : deferred_bindless) {
            release_bindless_entry(device, entry.bindless_slot, entry.kind, 0, false);
        }
        return;
    }
    if (busy) {
        DeferredRelease release{};
        release.resource = std::move(impl);
        release.bindless = std::move(deferred_bindless);
        device->deferred_releases.push_back(std::move(release));
    }
}

rhi_resource_t store_resource(rhi_device* device, std::unique_ptr<BackendResource> impl,
                              uint32_t kind, bool is_texture, bool is_buffer, bool is_sampler) {
    const uint32_t index = allocate_resource_slot(device);
    ResourceSlot& slot = device->resources[index];
    slot.live = true;
    slot.impl = std::shared_ptr<BackendResource>(std::move(impl));
    slot.kind = kind;
    slot.is_texture = is_texture;
    slot.is_buffer = is_buffer;
    slot.is_sampler = is_sampler;
    const rhi_resource_info_t info = slot.impl->info();
    slot.size_bytes = info.size_bytes;
    slot.format = info.format;
    slot.width = info.width;
    slot.height = info.height;
    slot.depth = info.depth;
    slot.plane_group = info.plane_group;
    rhi_resource_t handle = make_resource_token(device, index, slot.generation);
    slot.handle = handle;
    return handle;
}

rhi_status_t resource_status_error(const rookie::base::Status& status) {
    set_last_error(status);
    return to_rhi_status(status);
}

}  // namespace

void free_resource_handle_internal(rhi_device* device, rhi_resource_t handle) {
    if (device == nullptr || handle == nullptr || !handle->token.alive) {
        return;
    }
    ResourceSlot* slot = nullptr;
    if (check_handle(handle, device->resources, &slot) != HandleCheck::kOk) {
        return;
    }
    const uint32_t index = handle->token.index;
    handle->token.alive = false;
    destroy_resource_slot(device, index);
}

}  // namespace rookie::rhi

extern "C" rhi_resource_t rhi_texture_create(rhi_device_t device, const rhi_texture_desc_t* desc) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    const rookie::base::Status valid = validate_texture_desc(desc);
    if (!valid.ok()) {
        set_last_error(valid);
        return nullptr;
    }
    if ((desc->flags & RHI_TEXTURE_SHARE_EXTERNAL) != 0u &&
        (device->caps.external & RHI_EXTERNAL_EXPORT) == 0u) {
        set_last_error(RHI_ERR_UNSUPPORTED, "external texture sharing is not supported");
        return nullptr;
    }
    auto result = device->impl->create_texture(*desc, nullptr, 0);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    rhi_resource_t handle =
        store_resource(device, std::move(result.value()), RHI_RESOURCE_TEXTURE, true, false, false);
    ResourceSlot& slot = device->resources[handle->token.index];
    slot.usage = desc->usage;
    slot.flags = desc->flags;
    slot.plane_group = desc->plane_group;
    initialize_resource_subresources(slot, desc->mip_levels, desc->array_layers);
    return handle;
}

extern "C" rhi_resource_t rhi_buffer_create(rhi_device_t device, const rhi_buffer_desc_t* desc) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    const rookie::base::Status valid = validate_buffer_desc(desc);
    if (!valid.ok()) {
        set_last_error(valid);
        return nullptr;
    }
    auto result = device->impl->create_buffer(*desc, nullptr, 0);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    rhi_resource_t handle =
        store_resource(device, std::move(result.value()), RHI_RESOURCE_BUFFER, false, true, false);
    ResourceSlot& slot = device->resources[handle->token.index];
    slot.usage = desc->usage;
    slot.size_bytes = desc->size;
    return handle;
}

extern "C" rhi_resource_t rhi_sampler_create(rhi_device_t device, const rhi_sampler_desc_t* desc) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    const rookie::base::Status valid = validate_sampler_desc(desc);
    if (!valid.ok()) {
        set_last_error(valid);
        return nullptr;
    }
    auto result = device->impl->create_sampler(*desc);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    return store_resource(device, std::move(result.value()), RHI_RESOURCE_UNKNOWN, false, false,
                          true);
}

extern "C" rhi_status_t rhi_buffer_map(rhi_resource_t res, uint64_t offset, uint64_t size,
                                       void** out_ptr) {
    using namespace rookie::rhi;
    if (out_ptr == nullptr) {
        return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT, "out_ptr is null"));
    }
    rhi_device* device = handle_device_or_null(res);
    if (device == nullptr) {
        if (res == nullptr) {
            return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT, "resource is null"));
        }
        return resource_status_error(make_status(RHI_ERR_STALE_HANDLE, "resource is stale"));
    }
    std::lock_guard lock(device->mutex);
    ResourceSlot* slot = nullptr;
    const HandleCheck check = check_handle(res, device->resources, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "resource");
        return check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE;
    }
    if (!slot->is_buffer) {
        return resource_status_error(
            make_status(RHI_ERR_UNSUPPORTED, "map is only valid for buffers"));
    }
    if ((slot->usage & RHI_USAGE_HOST_MAPPED) == 0u) {
        return resource_status_error(
            make_status(RHI_ERR_UNSUPPORTED, "buffer was not created with HOST_MAPPED usage"));
    }
    if (size == 0 || offset > slot->size_bytes || size > slot->size_bytes - offset) {
        return resource_status_error(
            make_status(RHI_ERR_INVALID_ARGUMENT, "map range is out of bounds"));
    }
    const rookie::base::Status status = slot->impl->map(offset, size, out_ptr);
    if (!status.ok()) {
        set_last_error(status);
    }
    return to_rhi_status(status);
}

extern "C" void rhi_buffer_unmap(rhi_resource_t res) {
    using namespace rookie::rhi;
    rhi_device* device = handle_device_or_null(res);
    if (device == nullptr) {
        return;
    }
    std::lock_guard lock(device->mutex);
    ResourceSlot* slot = nullptr;
    if (check_handle(res, device->resources, &slot) != HandleCheck::kOk) {
        return;
    }
    if (slot->impl != nullptr) {
        slot->impl->unmap();
    }
}

extern "C" rhi_status_t rhi_resource_get_info(rhi_resource_t res, rhi_resource_info_t* out) {
    using namespace rookie::rhi;
    if (out == nullptr) {
        return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT, "out is null"));
    }
    if (out->struct_size < sizeof(rhi_resource_info_t)) {
        return resource_status_error(
            make_status(RHI_ERR_INVALID_ARGUMENT, "resource info struct_size mismatch"));
    }
    if (res == nullptr) {
        return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT, "resource is null"));
    }
    rhi_device* device = handle_device_or_null(res);
    if (device == nullptr) {
        return resource_status_error(make_status(RHI_ERR_STALE_HANDLE, "resource is stale"));
    }
    std::lock_guard lock(device->mutex);
    ResourceSlot* slot = nullptr;
    const HandleCheck check = check_handle(res, device->resources, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "resource");
        return check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE;
    }
    out->kind = slot->kind;
    out->size_bytes = slot->size_bytes;
    out->format = slot->format;
    out->width = slot->width;
    out->height = slot->height;
    out->depth = slot->depth;
    out->plane_group = slot->plane_group;
    return RHI_OK;
}

extern "C" void rhi_resource_destroy(rhi_resource_t res) {
    using namespace rookie::rhi;
    if (res == nullptr) {
        return;
    }
    rhi_device* device = handle_device_or_null(res);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "resource is stale or device destroyed");
        return;
    }
    std::lock_guard lock(device->mutex);
    free_resource_handle_internal(device, res);
}

extern "C" rhi_bindless_handle_t rhi_resource_get_bindless_handle(rhi_resource_t res) {
    using namespace rookie::rhi;
    if (res == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "resource is null");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    rhi_device* device = handle_device_or_null(res);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "resource is stale");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    std::lock_guard lock(device->mutex);
    ResourceSlot* slot = nullptr;
    const HandleCheck check = check_handle(res, device->resources, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "resource");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    uint32_t derived_kind = 0;
    if (slot->is_sampler) {
        derived_kind = RHI_BINDLESS_KIND_SAMPLER;
    } else if (slot->is_buffer) {
        derived_kind = RHI_BINDLESS_KIND_BUFFER;
    } else if (slot->is_texture) {
        const bool sampled = (slot->usage & RHI_USAGE_SAMPLED) != 0u;
        const bool storage = (slot->usage & RHI_USAGE_STORAGE) != 0u;
        if (sampled) {
            derived_kind = RHI_BINDLESS_KIND_SAMPLED_IMAGE;
        } else if (storage) {
            derived_kind = RHI_BINDLESS_KIND_STORAGE_IMAGE;
        } else {
            set_last_error(RHI_ERR_INVALID_ARGUMENT,
                           "texture usage does not imply a bindless kind");
            return RHI_BINDLESS_HANDLE_INVALID;
        }
    }
    if (derived_kind == 0) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "resource has no bindless kind");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    // Unlock and delegate to the explicit-kind path.
    const uint32_t kind = derived_kind;
    // Inline the _ex logic while holding the same lock.
    const uint32_t required_cap = (kind == RHI_BINDLESS_KIND_SAMPLED_IMAGE)
                                      ? RHI_BINDLESS_SAMPLED_IMAGE
                                      : (kind == RHI_BINDLESS_KIND_STORAGE_IMAGE)
                                            ? RHI_BINDLESS_STORAGE_IMAGE
                                            : (kind == RHI_BINDLESS_KIND_BUFFER)
                                                  ? RHI_BINDLESS_BUFFER
                                                  : RHI_BINDLESS_SAMPLER;
    if ((device->caps.bindless & required_cap) == 0u) {
        set_last_error(RHI_ERR_UNSUPPORTED, "bindless kind is not supported by device");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if ((device->caps.bindless & RHI_BINDLESS_UPDATE_AFTER_BIND) == 0u) {
        for (QueueSlot& queue : device->queues) {
            if (queue.live && queue.impl != nullptr && !queue.impl->is_idle()) {
                set_last_error(RHI_ERR_UNSUPPORTED,
                               "bindless update-after-bind unavailable while work is in flight");
                return RHI_BINDLESS_HANDLE_INVALID;
            }
        }
    }
    if (kind == RHI_BINDLESS_KIND_SAMPLER && !slot->is_sampler) {
        set_last_error(RHI_ERR_UNSUPPORTED, "resource is not a sampler");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if (kind == RHI_BINDLESS_KIND_BUFFER && !slot->is_buffer) {
        set_last_error(RHI_ERR_UNSUPPORTED, "resource is not a buffer");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if ((kind == RHI_BINDLESS_KIND_SAMPLED_IMAGE || kind == RHI_BINDLESS_KIND_STORAGE_IMAGE) &&
        !slot->is_texture) {
        set_last_error(RHI_ERR_UNSUPPORTED, "resource is not a texture");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if (kind == RHI_BINDLESS_KIND_SAMPLED_IMAGE && (slot->usage & RHI_USAGE_SAMPLED) == 0u) {
        set_last_error(RHI_ERR_UNSUPPORTED, "texture has no SAMPLED usage");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if (kind == RHI_BINDLESS_KIND_STORAGE_IMAGE && (slot->usage & RHI_USAGE_STORAGE) == 0u) {
        set_last_error(RHI_ERR_UNSUPPORTED, "texture has no STORAGE usage");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if (slot->bindless_handles[kind] != RHI_BINDLESS_HANDLE_INVALID) {
        return slot->bindless_handles[kind];
    }
    const uint32_t limit = device->caps.bindless_limit[kind];
    if (limit == 0) {
        set_last_error(RHI_ERR_UNSUPPORTED, "bindless kind has zero slot limit");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if (device->bindless_count[kind] >= limit) {
        set_last_error(RHI_ERR_OUT_OF_MEMORY, "bindless slots exhausted");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    uint32_t bindless_slot = 0;
    for (uint32_t i = 1; i < device->bindless_slots.size(); ++i) {
        if (!device->bindless_slots[i].used && i < limit) {
            bindless_slot = i;
            break;
        }
    }
    if (bindless_slot == 0) {
        if (device->bindless_slots.size() >= limit) {
            set_last_error(RHI_ERR_OUT_OF_MEMORY, "bindless slot number space exhausted");
            return RHI_BINDLESS_HANDLE_INVALID;
        }
        bindless_slot = static_cast<uint32_t>(device->bindless_slots.size());
        device->bindless_slots.push_back(BindlessSlot{});
    }
    BindlessSlot& bs = device->bindless_slots[bindless_slot];
    bs.used = true;
    bs.kind = kind;
    bs.resource_index = res->token.index;
    bs.resource_generation = res->token.generation;
    ++device->bindless_count[kind];
    const rookie::base::Status status = slot->impl->bindless_write(bindless_slot, kind);
    if (!status.ok()) {
        bs.used = false;
        --device->bindless_count[kind];
        set_last_error(status);
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    const uint32_t generation = bs.generation & 0xFFu;
    const rhi_bindless_handle_t handle =
        (bindless_slot << 12) | (generation << 4) | (kind & 0xFu);
    slot->bindless_handles[kind] = handle;
    return handle;
}

extern "C" rhi_bindless_handle_t rhi_resource_get_bindless_handle_ex(rhi_resource_t res,
                                                                     uint32_t kind) {
    using namespace rookie::rhi;
    if (res == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "resource is null");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if (kind < RHI_BINDLESS_KIND_SAMPLED_IMAGE || kind > RHI_BINDLESS_KIND_SAMPLER) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "unknown bindless kind");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    rhi_device* device = handle_device_or_null(res);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "resource is stale");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    std::lock_guard lock(device->mutex);
    ResourceSlot* slot = nullptr;
    const HandleCheck check = check_handle(res, device->resources, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "resource");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    const uint32_t required_cap = (kind == RHI_BINDLESS_KIND_SAMPLED_IMAGE)
                                      ? RHI_BINDLESS_SAMPLED_IMAGE
                                      : (kind == RHI_BINDLESS_KIND_STORAGE_IMAGE)
                                            ? RHI_BINDLESS_STORAGE_IMAGE
                                            : (kind == RHI_BINDLESS_KIND_BUFFER)
                                                  ? RHI_BINDLESS_BUFFER
                                                  : RHI_BINDLESS_SAMPLER;
    if ((device->caps.bindless & required_cap) == 0u) {
        set_last_error(RHI_ERR_UNSUPPORTED, "bindless kind is not supported by device");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if ((device->caps.bindless & RHI_BINDLESS_UPDATE_AFTER_BIND) == 0u) {
        for (QueueSlot& queue : device->queues) {
            if (queue.live && queue.impl != nullptr && !queue.impl->is_idle()) {
                set_last_error(RHI_ERR_UNSUPPORTED,
                               "bindless update-after-bind unavailable while work is in flight");
                return RHI_BINDLESS_HANDLE_INVALID;
            }
        }
    }
    if (kind == RHI_BINDLESS_KIND_SAMPLER && !slot->is_sampler) {
        set_last_error(RHI_ERR_UNSUPPORTED, "resource is not a sampler");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if (kind == RHI_BINDLESS_KIND_BUFFER && !slot->is_buffer) {
        set_last_error(RHI_ERR_UNSUPPORTED, "resource is not a buffer");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if ((kind == RHI_BINDLESS_KIND_SAMPLED_IMAGE || kind == RHI_BINDLESS_KIND_STORAGE_IMAGE) &&
        !slot->is_texture) {
        set_last_error(RHI_ERR_UNSUPPORTED, "resource is not a texture");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if (kind == RHI_BINDLESS_KIND_SAMPLED_IMAGE && (slot->usage & RHI_USAGE_SAMPLED) == 0u) {
        set_last_error(RHI_ERR_UNSUPPORTED, "texture has no SAMPLED usage");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if (kind == RHI_BINDLESS_KIND_STORAGE_IMAGE && (slot->usage & RHI_USAGE_STORAGE) == 0u) {
        set_last_error(RHI_ERR_UNSUPPORTED, "texture has no STORAGE usage");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if (slot->bindless_handles[kind] != RHI_BINDLESS_HANDLE_INVALID) {
        return slot->bindless_handles[kind];
    }
    const uint32_t limit = device->caps.bindless_limit[kind];
    if (limit == 0) {
        set_last_error(RHI_ERR_UNSUPPORTED, "bindless kind has zero slot limit");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    if (device->bindless_count[kind] >= limit) {
        set_last_error(RHI_ERR_OUT_OF_MEMORY, "bindless slots exhausted");
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    uint32_t bindless_slot = 0;
    for (uint32_t i = 1; i < device->bindless_slots.size() && i < limit; ++i) {
        if (!device->bindless_slots[i].used) {
            bindless_slot = i;
            break;
        }
    }
    if (bindless_slot == 0) {
        if (device->bindless_slots.size() >= limit) {
            set_last_error(RHI_ERR_OUT_OF_MEMORY, "bindless slot number space exhausted");
            return RHI_BINDLESS_HANDLE_INVALID;
        }
        bindless_slot = static_cast<uint32_t>(device->bindless_slots.size());
        device->bindless_slots.push_back(BindlessSlot{});
    }
    BindlessSlot& bs = device->bindless_slots[bindless_slot];
    bs.used = true;
    bs.kind = kind;
    bs.resource_index = res->token.index;
    bs.resource_generation = res->token.generation;
    ++device->bindless_count[kind];
    const rookie::base::Status status = slot->impl->bindless_write(bindless_slot, kind);
    if (!status.ok()) {
        bs.used = false;
        --device->bindless_count[kind];
        set_last_error(status);
        return RHI_BINDLESS_HANDLE_INVALID;
    }
    const uint32_t generation = bs.generation & 0xFFu;
    const rhi_bindless_handle_t handle =
        (bindless_slot << 12) | (generation << 4) | (kind & 0xFu);
    slot->bindless_handles[kind] = handle;
    return handle;
}

extern "C" rhi_status_t rhi_video_frame_get_info(rhi_video_frame_t frame,
                                                 rhi_video_frame_info_t* out) {
    using namespace rookie::rhi;
    if (out == nullptr) {
        return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT, "out is null"));
    }
    if (out->struct_size < sizeof(rhi_video_frame_info_t)) {
        return resource_status_error(
            make_status(RHI_ERR_INVALID_ARGUMENT, "video frame info struct_size mismatch"));
    }
    if (frame == nullptr) {
        return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT, "frame is null"));
    }
    rhi_device* device = handle_device_or_null(frame);
    if (device == nullptr) {
        return resource_status_error(make_status(RHI_ERR_STALE_HANDLE, "video frame is stale"));
    }
    std::lock_guard lock(device->mutex);
    VideoFrameSlot* slot = nullptr;
    const HandleCheck check = check_handle(frame, device->video_frames, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "video frame");
        return check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE;
    }
    out->num_planes = slot->info.num_planes;
    out->color_space = slot->info.color_space;
    out->color_range = slot->info.color_range;
    out->fourcc = slot->info.fourcc;
    return RHI_OK;
}

extern "C" rhi_resource_t rhi_video_frame_get_plane(rhi_video_frame_t frame, uint32_t plane_index) {
    using namespace rookie::rhi;
    if (frame == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "video frame is null");
        return nullptr;
    }
    rhi_device* device = handle_device_or_null(frame);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "video frame is stale");
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    VideoFrameSlot* slot = nullptr;
    const HandleCheck check = check_handle(frame, device->video_frames, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "video frame");
        return nullptr;
    }
    if (plane_index >= slot->planes.size()) {
        set_last_error(RHI_ERR_OUT_OF_RANGE, "video frame plane_index out of range");
        return nullptr;
    }
    rhi_resource_t plane = slot->planes[plane_index];
    ResourceSlot* res_slot = nullptr;
    if (plane == nullptr ||
        check_handle(plane, device->resources, &res_slot) != HandleCheck::kOk) {
        set_last_error(RHI_ERR_STALE_HANDLE, "video frame plane is stale");
        return nullptr;
    }
    return plane;
}

extern "C" void rhi_video_frame_destroy(rhi_video_frame_t frame) {
    using namespace rookie::rhi;
    if (frame == nullptr) {
        return;
    }
    rhi_device* device = handle_device_or_null(frame);
    if (device == nullptr) {
        return;
    }
    std::lock_guard lock(device->mutex);
    VideoFrameSlot* slot = nullptr;
    if (check_handle(frame, device->video_frames, &slot) != HandleCheck::kOk) {
        return;
    }
    frame->token.alive = false;
    for (rhi_resource_t plane : slot->planes) {
        if (plane != nullptr && plane->token.alive) {
            plane->token.alive = false;
            destroy_resource_slot(device, plane->token.index);
        }
    }
    slot->planes.clear();
    slot->live = false;
    slot->generation = (slot->generation % 0xFFFFFFFFu) + 1u;
}

extern "C" rhi_video_frame_t rhi_video_frame_import(rhi_device_t device,
                                                    const rhi_external_memory_desc_t* planes,
                                                    uint32_t num_planes, uint32_t color_space,
                                                    uint32_t color_range) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    if (planes == nullptr || num_planes == 0 || num_planes > 3) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "invalid video frame plane array");
        return nullptr;
    }
    if (color_space > RHI_COLOR_SPACE_LINEAR || color_range > RHI_COLOR_RANGE_FULL) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "unknown color space or range");
        return nullptr;
    }
    if (num_planes > 1 && (device->caps.external & RHI_EXTERNAL_MULTI_PLANE) == 0u) {
        set_last_error(RHI_ERR_UNSUPPORTED, "multi-plane import is not supported");
        return nullptr;
    }
    for (uint32_t i = 0; i < num_planes; ++i) {
        const rookie::base::Status valid = validate_external_desc(device, &planes[i]);
        if (!valid.ok()) {
            set_last_error(valid);
            return nullptr;
        }
    }

    const uint32_t plane_group = device->next_plane_group++;
    std::vector<rhi_resource_t> created;
    created.reserve(num_planes);
    rhi_status_t failure = RHI_OK;
    rookie::base::Status failure_status = rookie::base::Status::success();
    for (uint32_t i = 0; i < num_planes; ++i) {
        auto result = device->impl->import_texture(
            planes[i], RHI_USAGE_SAMPLED | RHI_USAGE_TRANSFER_SRC, color_space);
        if (!result.ok()) {
            failure_status = result.status();
            failure = to_rhi_status(result.status());
            break;
        }
        std::lock_guard lock(device->mutex);
        rhi_resource_t handle = store_resource(device, std::move(result.value()),
                                               RHI_RESOURCE_VIDEO_FRAME_PLANE, true, false, false);
        ResourceSlot& slot = device->resources[handle->token.index];
        slot.usage = RHI_USAGE_SAMPLED | RHI_USAGE_TRANSFER_SRC;
        slot.format = planes[i].plane.format;
        slot.width = planes[i].plane.width;
        slot.height = planes[i].plane.height;
        slot.depth = 1;
        slot.plane_group = plane_group;
        slot.size_bytes = 0;
        initialize_resource_subresources(slot, 1, 1);
        created.push_back(handle);
    }
    if (failure != RHI_OK) {
        std::lock_guard lock(device->mutex);
        for (rhi_resource_t handle : created) {
            handle->token.alive = false;
            destroy_resource_slot(device, handle->token.index);
        }
        set_last_error(failure_status);
        return nullptr;
    }

    std::lock_guard lock(device->mutex);
    uint32_t index = 0;
    bool reused = false;
    for (uint32_t i = 0; i < device->video_frames.size(); ++i) {
        if (!device->video_frames[i].live) {
            index = i;
            reused = true;
            break;
        }
    }
    if (!reused) {
        device->video_frames.push_back(VideoFrameSlot{});
        index = static_cast<uint32_t>(device->video_frames.size() - 1);
    }
    VideoFrameSlot& frame_slot = device->video_frames[index];
    frame_slot.live = true;
    frame_slot.planes = std::move(created);
    frame_slot.info = rhi_video_frame_info_t{};
    frame_slot.info.struct_size = sizeof(rhi_video_frame_info_t);
    frame_slot.info.num_planes = num_planes;
    frame_slot.info.color_space = color_space;
    frame_slot.info.color_range = color_range;
    frame_slot.info.fourcc = 0;
    return make_frame_token(device, index, frame_slot.generation);
}

extern "C" rhi_resource_t rhi_texture_import(rhi_device_t device,
                                             const rhi_external_memory_desc_t* desc,
                                             uint32_t usage, uint32_t color_space) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    if (usage == 0 || (usage & ~kKnownUsageMask) != 0u) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "texture usage is empty or has unknown bits");
        return nullptr;
    }
    if (color_space > RHI_COLOR_SPACE_LINEAR) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "unknown color space");
        return nullptr;
    }
    const rookie::base::Status valid = validate_external_desc(device, desc);
    if (!valid.ok()) {
        set_last_error(valid);
        return nullptr;
    }
    auto result = device->impl->import_texture(*desc, usage, color_space);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    rhi_resource_t handle =
        store_resource(device, std::move(result.value()), RHI_RESOURCE_TEXTURE, true, false, false);
    ResourceSlot& slot = device->resources[handle->token.index];
    slot.usage = usage;
    slot.format = desc->plane.format;
    slot.width = desc->plane.width;
    slot.height = desc->plane.height;
    slot.depth = 1;
    slot.plane_group = 0;
    initialize_resource_subresources(slot, 1, 1);
    return handle;
}

extern "C" rhi_status_t rhi_texture_export(rhi_resource_t res, uint32_t handle_type,
                                            rhi_external_memory_desc_t* out) {
    using namespace rookie::rhi;
    if (out == nullptr) {
        return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT, "out is null"));
    }
    if (out->struct_size < sizeof(rhi_external_memory_desc_t)) {
        return resource_status_error(
            make_status(RHI_ERR_INVALID_ARGUMENT, "external desc struct_size mismatch"));
    }
    if (res == nullptr) {
        return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT, "resource is null"));
    }
    if (handle_type < RHI_HANDLE_D3D12_SHARED || handle_type > RHI_HANDLE_EGL_IMAGE) {
        return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT, "unknown handle_type"));
    }
    rhi_device* device = handle_device_or_null(res);
    if (device == nullptr) {
        return resource_status_error(make_status(RHI_ERR_STALE_HANDLE, "resource is stale"));
    }
    std::lock_guard lock(device->mutex);
    ResourceSlot* slot = nullptr;
    const HandleCheck check = check_handle(res, device->resources, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "resource");
        return check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE;
    }
    if (!slot->is_texture) {
        return resource_status_error(
            make_status(RHI_ERR_UNSUPPORTED, "only textures can be exported"));
    }
    if ((slot->flags & RHI_TEXTURE_SHARE_EXTERNAL) == 0u) {
        return resource_status_error(make_status(
            RHI_ERR_UNSUPPORTED, "texture was not created with RHI_TEXTURE_SHARE_EXTERNAL"));
    }
    const uint32_t cap = external_handle_capability(handle_type);
    const std::string backend = backend_name(device->backend);
    if ((device->caps.external & RHI_EXTERNAL_EXPORT) == 0u ||
        (device->caps.external & cap) == 0u) {
        return resource_status_error(
            make_status(RHI_ERR_UNSUPPORTED,
                        std::string("external:") + external_handle_name(handle_type) +
                            " export unsupported on " + backend));
    }
    out->handle_type = handle_type;
    out->external_fence = nullptr;
    out->wait_value = 0;
    out->plane.struct_size = sizeof(rhi_plane_layout_t);
    const rookie::base::Status status = slot->impl->export_external(handle_type, out);
    if (!status.ok()) {
        set_last_error(status);
        return to_rhi_status(status);
    }
    return RHI_OK;
}

extern "C" rhi_memory_t rhi_memory_create(rhi_device_t device, const rhi_memory_desc_t* desc) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    if (desc == nullptr || desc->struct_size < sizeof(rhi_memory_desc_t)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "memory desc is null or struct_size mismatch");
        return nullptr;
    }
    if (desc->size == 0) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "memory size must be > 0");
        return nullptr;
    }
    if (desc->memory_type > RHI_MEMORY_HOST_VISIBLE) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "unknown memory_type");
        return nullptr;
    }
    if ((desc->flags & ~(RHI_MEMORY_ALIASABLE | RHI_MEMORY_SHARE_EXTERNAL)) != 0u) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "unknown memory flags");
        return nullptr;
    }
    if ((desc->flags & RHI_MEMORY_ALIASABLE) != 0u &&
        (device->caps.modern & RHI_MODERN_MEMORY_ALIASING) == 0u) {
        set_last_error(RHI_ERR_UNSUPPORTED, "memory aliasing is not supported by device");
        return nullptr;
    }
    if ((desc->flags & RHI_MEMORY_SHARE_EXTERNAL) != 0u &&
        (device->caps.external & RHI_EXTERNAL_EXPORT) == 0u) {
        set_last_error(RHI_ERR_UNSUPPORTED, "external memory export is not supported by device");
        return nullptr;
    }
    auto result = device->impl->create_memory(*desc);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    uint32_t index = 0;
    bool reused = false;
    for (uint32_t i = 0; i < device->memories.size(); ++i) {
        if (!device->memories[i].live) {
            index = i;
            reused = true;
            break;
        }
    }
    if (!reused) {
        device->memories.push_back(MemorySlot{});
        index = static_cast<uint32_t>(device->memories.size() - 1);
    }
    MemorySlot& slot = device->memories[index];
    slot.live = true;
    slot.impl = std::shared_ptr<BackendMemory>(std::move(result.value()));
    slot.size = desc->size;
    slot.memory_type = desc->memory_type;
    slot.flags = desc->flags;
    slot.alias_count = 0;
    return make_memory_token(device, index, slot.generation);
}

extern "C" void rhi_memory_destroy(rhi_memory_t memory) {
    using namespace rookie::rhi;
    if (memory == nullptr) {
        return;
    }
    rhi_device* device = handle_device_or_null(memory);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "memory is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    MemorySlot* slot = nullptr;
    if (check_handle(memory, device->memories, &slot) != HandleCheck::kOk) {
        set_last_error(RHI_ERR_STALE_HANDLE, "memory is stale");
        return;
    }
    if (slot->alias_count > 0) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "memory still has aliased resources");
        return;
    }
    memory->token.alive = false;
    slot->live = false;
    slot->generation = (slot->generation % 0xFFFFFFFFu) + 1u;
    std::shared_ptr<BackendMemory> impl = std::move(slot->impl);
    // Aliased resources keep their memory object alive through the owner's API contract; once
    // alias_count is zero no live resource references this backend allocation.
    impl.reset();
}

namespace rookie::rhi {
namespace {

rookie::base::Result<rhi_resource_t> create_aliased_resource(rhi_device* device,
                                                   rhi_memory_t memory,
                                                   const rookie::base::Result<BackendMemoryRequirements>& req,
                                                   bool texture,
                                                   const rhi_texture_desc_t* tex_desc,
                                                   const rhi_buffer_desc_t* buf_desc,
                                                   uint64_t offset) {
    if ((device->caps.modern & RHI_MODERN_MEMORY_ALIASING) == 0u) {
        return make_status(RHI_ERR_UNSUPPORTED, "memory aliasing is not supported by device");
    }
    if (memory == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "memory is null");
    }
    if (handle_device_or_null(memory) != device) {
        return make_status(RHI_ERR_STALE_HANDLE, "memory is stale or from another device");
    }
    MemorySlot* mem_slot = nullptr;
    const HandleCheck check = check_handle(memory, device->memories, &mem_slot);
    if (check != HandleCheck::kOk) {
        return make_status(check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT
                                                       : RHI_ERR_STALE_HANDLE,
                           "memory is invalid or stale");
    }
    if ((mem_slot->flags & RHI_MEMORY_ALIASABLE) == 0u) {
        return make_status(RHI_ERR_INVALID_ARGUMENT,
                           "memory object was not created with RHI_MEMORY_ALIASABLE");
    }
    if (!req.ok()) {
        return req.status();
    }
    const BackendMemoryRequirements& requirements = req.value();
    if (requirements.alignment == 0 || (offset % requirements.alignment) != 0) {
        return make_status(RHI_ERR_INVALID_ARGUMENT,
                           "alias offset is not aligned to required alignment " +
                               std::to_string(requirements.alignment));
    }
    if (offset > mem_slot->size || requirements.size > mem_slot->size - offset) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "alias range exceeds memory size");
    }
    auto result = texture ? device->impl->create_texture(*tex_desc, mem_slot->impl.get(), offset)
                          : device->impl->create_buffer(*buf_desc, mem_slot->impl.get(), offset);
    if (!result.ok()) {
        return result.status();
    }
    uint32_t index = allocate_resource_slot(device);
    ResourceSlot& slot = device->resources[index];
    slot.live = true;
    slot.impl = std::shared_ptr<BackendResource>(std::move(result.value()));
    slot.kind = texture ? RHI_RESOURCE_TEXTURE : RHI_RESOURCE_BUFFER;
    slot.is_texture = texture;
    slot.is_buffer = !texture;
    slot.alias_memory = true;
    slot.memory_index = memory->token.index;
    slot.memory_offset = offset;
    const rhi_resource_info_t info = slot.impl->info();
    slot.size_bytes = info.size_bytes;
    slot.format = info.format;
    slot.width = info.width;
    slot.height = info.height;
    slot.depth = info.depth;
    slot.plane_group = info.plane_group;
    if (texture) {
        slot.usage = tex_desc->usage;
        slot.flags = tex_desc->flags;
        slot.plane_group = tex_desc->plane_group;
    } else {
        slot.usage = buf_desc->usage;
        slot.size_bytes = buf_desc->size;
    }
    ++mem_slot->alias_count;
    rhi_resource_t handle = make_resource_token(device, index, slot.generation);
    slot.handle = handle;
    return handle;
}

}  // namespace
}  // namespace rookie::rhi

extern "C" rhi_resource_t rhi_texture_create_aliased(rhi_device_t device,
                                                     const rhi_texture_desc_t* desc,
                                                     rhi_memory_t memory, uint64_t offset) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    const rookie::base::Status valid = validate_texture_desc(desc);
    if (!valid.ok()) {
        set_last_error(valid);
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    auto result = create_aliased_resource(device, memory,
                                          device->impl->texture_memory_requirements(*desc), true,
                                          desc, nullptr, offset);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    return result.value();
}

extern "C" rhi_resource_t rhi_buffer_create_aliased(rhi_device_t device,
                                                    const rhi_buffer_desc_t* desc,
                                                    rhi_memory_t memory, uint64_t offset) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    const rookie::base::Status valid = validate_buffer_desc(desc);
    if (!valid.ok()) {
        set_last_error(valid);
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    auto result = create_aliased_resource(device, memory,
                                          device->impl->buffer_memory_requirements(*desc), false,
                                          nullptr, desc, offset);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    return result.value();
}

extern "C" void rhi_memory_make_aliasable(rhi_memory_t memory, uint64_t offset, uint64_t size) {
    using namespace rookie::rhi;
    if (memory == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "memory is null");
        return;
    }
    rhi_device* device = handle_device_or_null(memory);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "memory is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    MemorySlot* slot = nullptr;
    if (check_handle(memory, device->memories, &slot) != HandleCheck::kOk) {
        set_last_error(RHI_ERR_STALE_HANDLE, "memory is stale");
        return;
    }
    if (size == 0 || offset > slot->size || size > slot->size - offset) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "make_aliasable range is out of bounds");
        return;
    }
    device->impl->make_aliasable(slot->impl.get(), offset, size);
}

extern "C" rhi_status_t rhi_device_get_texture_memory_requirements(
    rhi_device_t device, const rhi_texture_desc_t* desc, rhi_memory_requirements_t* out) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT, "device is invalid"));
    }
    if (out == nullptr || out->struct_size < sizeof(rhi_memory_requirements_t)) {
        return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT,
                                                 "out is null or struct_size mismatch"));
    }
    const rookie::base::Status valid = validate_texture_desc(desc);
    if (!valid.ok()) {
        set_last_error(valid);
        return to_rhi_status(valid);
    }
    auto result = device->impl->texture_memory_requirements(*desc);
    if (!result.ok()) {
        set_last_error(result.status());
        return to_rhi_status(result.status());
    }
    out->size = result.value().size;
    out->alignment = result.value().alignment;
    out->memory_type = result.value().memory_type;
    return RHI_OK;
}

extern "C" rhi_status_t rhi_device_get_buffer_memory_requirements(
    rhi_device_t device, const rhi_buffer_desc_t* desc, rhi_memory_requirements_t* out) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT, "device is invalid"));
    }
    if (out == nullptr || out->struct_size < sizeof(rhi_memory_requirements_t)) {
        return resource_status_error(make_status(RHI_ERR_INVALID_ARGUMENT,
                                                 "out is null or struct_size mismatch"));
    }
    const rookie::base::Status valid = validate_buffer_desc(desc);
    if (!valid.ok()) {
        set_last_error(valid);
        return to_rhi_status(valid);
    }
    auto result = device->impl->buffer_memory_requirements(*desc);
    if (!result.ok()) {
        set_last_error(result.status());
        return to_rhi_status(result.status());
    }
    out->size = result.value().size;
    out->alignment = result.value().alignment;
    out->memory_type = result.value().memory_type;
    return RHI_OK;
}
