#include "core/core_internal.h"

#include <limits>
#include <string>

#include "backends/backend_factory.h"

namespace rookie::rhi {
namespace {

rhi_timeline* make_timeline_token(rhi_device* device, uint32_t index, uint32_t generation) {
    device->timeline_tokens.push_back(rhi_timeline{});
    rhi_timeline* token = &device->timeline_tokens.back();
    token->token.device = device;
    token->token.index = index;
    token->token.generation = generation;
    token->token.alive = true;
    token->token.magic = kMagicTimeline;
    return token;
}

rhi_device* timeline_device_or_null(rhi_timeline* tl) {
    return handle_device_or_null(tl);
}

rhi_status_t timeline_error(const rookie::base::Status& status) {
    set_last_error(status);
    return to_rhi_status(status);
}

}  // namespace
}  // namespace rookie::rhi

extern "C" rhi_timeline_t rhi_timeline_create(rhi_device_t device, uint64_t initial_value) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    auto result = device->impl->create_timeline(initial_value);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    uint32_t index = 0;
    bool reused = false;
    for (uint32_t i = 0; i < device->timelines.size(); ++i) {
        if (!device->timelines[i].live) {
            index = i;
            reused = true;
            break;
        }
    }
    if (!reused) {
        device->timelines.emplace_back();
        index = static_cast<uint32_t>(device->timelines.size() - 1);
    }
    TimelineSlot& slot = device->timelines[index];
    slot.live = true;
    slot.impl = std::shared_ptr<BackendTimeline>(std::move(result.value()));
    slot.last_queue_index.store(0xFFFFFFFFu, std::memory_order_relaxed);
    slot.last_queue_generation.store(0, std::memory_order_relaxed);
    return make_timeline_token(device, index, slot.generation);
}

extern "C" void rhi_timeline_destroy(rhi_timeline_t tl) {
    using namespace rookie::rhi;
    if (tl == nullptr) {
        return;
    }
    rhi_device* device = timeline_device_or_null(tl);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "timeline is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    TimelineSlot* slot = nullptr;
    if (check_handle(tl, device->timelines, &slot) != HandleCheck::kOk) {
        set_last_error(RHI_ERR_STALE_HANDLE, "timeline is stale");
        return;
    }
    tl->token.alive.store(false, std::memory_order_release);
    slot->live = false;
    slot->generation = (slot->generation % 0xFFFFFFFFu) + 1u;
    slot->last_queue_index.store(0xFFFFFFFFu, std::memory_order_relaxed);
    slot->last_queue_generation.store(0, std::memory_order_relaxed);
    // A submitted command may still have the backend semaphore in flight; keep the
    // implementation alive until the queue goes idle (drained below when possible).
    if (slot->impl != nullptr) {
        device->deferred_timelines.push_back(std::move(slot->impl));
        drain_deferred_releases(device);
    }
}

extern "C" void rhi_timeline_signal(rhi_timeline_t tl, uint64_t value) {
    using namespace rookie::rhi;
    if (tl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "timeline is null");
        return;
    }
    rhi_device* device = timeline_device_or_null(tl);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "timeline is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    TimelineSlot* slot = nullptr;
    if (check_handle(tl, device->timelines, &slot) != HandleCheck::kOk) {
        set_last_error(RHI_ERR_STALE_HANDLE, "timeline is stale");
        return;
    }
    const rookie::base::Status status = slot->impl->signal_cpu(value);
    if (!status.ok()) {
        set_last_error(status);
    }
}

extern "C" rhi_status_t rhi_timeline_wait_timeout(rhi_timeline_t tl, uint64_t value,
                                                  uint64_t timeout_ns) {
    using namespace rookie::rhi;
    if (tl == nullptr) {
        return timeline_error(make_status(RHI_ERR_INVALID_ARGUMENT, "timeline is null"));
    }
    rhi_device* device = timeline_device_or_null(tl);
    if (device == nullptr) {
        return timeline_error(make_status(RHI_ERR_STALE_HANDLE, "timeline is stale"));
    }
    std::shared_ptr<BackendTimeline> impl;
    uint32_t last_queue_index = 0xFFFFFFFFu;
    uint32_t last_queue_generation = 0;
    {
        std::lock_guard lock(device->mutex);
        TimelineSlot* slot = nullptr;
        if (check_handle(tl, device->timelines, &slot) != HandleCheck::kOk) {
            return timeline_error(make_status(RHI_ERR_STALE_HANDLE, "timeline is stale"));
        }
        impl = slot->impl;
        last_queue_index = slot->last_queue_index.load(std::memory_order_relaxed);
        last_queue_generation = slot->last_queue_generation.load(std::memory_order_relaxed);
    }
    const uint64_t start = now_ns();
    const rookie::base::Status status = impl->wait_cpu(value, timeout_ns);
    const uint64_t elapsed = now_ns() - start;
    {
        std::lock_guard lock(device->mutex);
        if (last_queue_index < device->queues.size()) {
            QueueSlot& queue = device->queues[last_queue_index];
            if (queue.live && queue.generation == last_queue_generation) {
                queue.pending_wait_ns.fetch_add(elapsed, std::memory_order_relaxed);
            }
        }
        drain_deferred_releases(device);
    }
    if (!status.ok()) {
        set_last_error(status);
        return to_rhi_status(status);
    }
    return RHI_OK;
}

extern "C" void rhi_timeline_wait(rhi_timeline_t tl, uint64_t value) {
    using namespace rookie::rhi;
    if (tl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "timeline is null");
        return;
    }
    (void)rhi_timeline_wait_timeout(tl, value, std::numeric_limits<uint64_t>::max());
}

extern "C" uint64_t rhi_timeline_get_value(rhi_timeline_t tl) {
    using namespace rookie::rhi;
    if (tl == nullptr) {
        return 0;
    }
    rhi_device* device = timeline_device_or_null(tl);
    if (device == nullptr) {
        return 0;
    }
    std::lock_guard lock(device->mutex);
    TimelineSlot* slot = nullptr;
    if (check_handle(tl, device->timelines, &slot) != HandleCheck::kOk) {
        return 0;
    }
    return slot->impl->value();
}

extern "C" rhi_timeline_t rhi_external_timeline_import(rhi_device_t device,
                                                       const rhi_external_timeline_desc_t* desc) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    if (desc == nullptr || desc->struct_size < sizeof(rhi_external_timeline_desc_t)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "external timeline desc is null or struct_size mismatch");
        return nullptr;
    }
    if (desc->handle_type < RHI_TIMELINE_HANDLE_D3D12_SHARED_FENCE ||
        desc->handle_type > RHI_TIMELINE_HANDLE_MTL_SHARED_EVENT) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "unknown timeline handle_type");
        return nullptr;
    }
    if (desc->native_handle == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "timeline native_handle is null");
        return nullptr;
    }
    const bool is_vulkan_handle = desc->handle_type == RHI_TIMELINE_HANDLE_VULKAN_SEMAPHORE_FD;
    const uint32_t backend = device->backend;
    if (!is_vulkan_handle || backend != RHI_BACKEND_VULKAN ||
        (device->caps.external & RHI_EXTERNAL_FENCE_IMPORT) == 0u) {
        set_last_error(RHI_ERR_UNSUPPORTED,
                       std::string("external timeline type unsupported on ") +
                           backend_name(backend));
        return nullptr;
    }
    auto result = device->impl->import_timeline(*desc);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    uint32_t index = 0;
    bool reused = false;
    for (uint32_t i = 0; i < device->timelines.size(); ++i) {
        if (!device->timelines[i].live) {
            index = i;
            reused = true;
            break;
        }
    }
    if (!reused) {
        device->timelines.emplace_back();
        index = static_cast<uint32_t>(device->timelines.size() - 1);
    }
    TimelineSlot& slot = device->timelines[index];
    slot.live = true;
    slot.impl = std::shared_ptr<BackendTimeline>(std::move(result.value()));
    slot.last_queue_index.store(0xFFFFFFFFu, std::memory_order_relaxed);
    slot.last_queue_generation.store(0, std::memory_order_relaxed);
    return make_timeline_token(device, index, slot.generation);
}

extern "C" rhi_status_t rhi_timeline_export(rhi_timeline_t tl, uint32_t handle_type,
                                            rhi_external_timeline_desc_t* out) {
    using namespace rookie::rhi;
    if (out == nullptr || out->struct_size < sizeof(rhi_external_timeline_desc_t)) {
        return timeline_error(make_status(RHI_ERR_INVALID_ARGUMENT,
                                          "out is null or struct_size mismatch"));
    }
    if (tl == nullptr) {
        return timeline_error(make_status(RHI_ERR_INVALID_ARGUMENT, "timeline is null"));
    }
    if (handle_type < RHI_TIMELINE_HANDLE_D3D12_SHARED_FENCE ||
        handle_type > RHI_TIMELINE_HANDLE_MTL_SHARED_EVENT) {
        return timeline_error(make_status(RHI_ERR_INVALID_ARGUMENT, "unknown handle_type"));
    }
    rhi_device* device = timeline_device_or_null(tl);
    if (device == nullptr) {
        return timeline_error(make_status(RHI_ERR_STALE_HANDLE, "timeline is stale"));
    }
    std::shared_ptr<BackendTimeline> impl;
    {
        std::lock_guard lock(device->mutex);
        TimelineSlot* slot = nullptr;
        if (check_handle(tl, device->timelines, &slot) != HandleCheck::kOk) {
            return timeline_error(make_status(RHI_ERR_STALE_HANDLE, "timeline is stale"));
        }
        impl = slot->impl;
    }
    if (handle_type != RHI_TIMELINE_HANDLE_VULKAN_SEMAPHORE_FD ||
        (device->caps.external & RHI_EXTERNAL_FENCE_IMPORT) == 0u) {
        return timeline_error(make_status(RHI_ERR_UNSUPPORTED,
                                          "external timeline export unsupported on " +
                                              std::string(backend_name(device->backend))));
    }
    out->handle_type = handle_type;
    const rookie::base::Status status = impl->export_external(handle_type, out);
    if (!status.ok()) {
        set_last_error(status);
        return to_rhi_status(status);
    }
    out->struct_size = sizeof(rhi_external_timeline_desc_t);
    return RHI_OK;
}
