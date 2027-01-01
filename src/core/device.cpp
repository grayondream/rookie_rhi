#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>

#include "backends/backend_factory.h"
#include "core/core_internal.h"
#include "log/log.h"

namespace {

std::mutex g_devices_mutex;
std::deque<std::unique_ptr<rhi_device>> g_devices;
constexpr uint64_t kDeviceMagic = 0x5248494445564931ull;

bool is_known_backend(uint32_t backend) noexcept {
    return backend == RHI_BACKEND_D3D12 || backend == RHI_BACKEND_VULKAN ||
           backend == RHI_BACKEND_METAL || backend == RHI_BACKEND_GL ||
           backend == RHI_BACKEND_GLES || backend == RHI_BACKEND_AUTO;
}

}  // namespace

namespace rookie::rhi {

rhi_device* register_device(std::unique_ptr<rhi_device> device) {
    std::lock_guard lock(g_devices_mutex);
    rhi_device* raw = device.get();
    g_devices.push_back(std::move(device));
    return raw;
}

void unregister_device(rhi_device* /*device*/) {
    // Device control blocks stay in the registry so stale handles can be detected without
    // dereferencing freed memory.
}

uint64_t now_ns() {
    const auto now = std::chrono::steady_clock::now();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());
}

void drain_deferred_releases(rhi_device* device) {
    if (!device_alive(device) ||
        (device->deferred_releases.empty() && device->deferred_pipelines.empty() &&
         device->deferred_timelines.empty())) {
        return;
    }
    bool all_idle = true;
    for (QueueSlot& queue : device->queues) {
        if (queue.live && queue.impl != nullptr) {
            queue.impl->poll_completed();
            if (!queue.impl->is_idle()) {
                all_idle = false;
                break;
            }
        }
    }
    if (all_idle) {
        for (DeferredRelease& release : device->deferred_releases) {
            for (const DeferredBindlessRelease& entry : release.bindless) {
                if (entry.bindless_slot == 0 ||
                    entry.bindless_slot >= device->bindless_slots.size() ||
                    entry.kind < 1 || entry.kind > 4) {
                    continue;
                }
                BindlessSlot& bs = device->bindless_slots[entry.bindless_slot];
                if (!bs.used || bs.kind != entry.kind) {
                    continue;
                }
                bs.used = false;
                bs.resource_index = kInvalidIndex;
                bs.resource_generation = 0;
                bs.generation = (bs.generation % 255u) + 1u;
                if (device->bindless_count[entry.kind] > 0) {
                    --device->bindless_count[entry.kind];
                }
            }
        }
        device->deferred_releases.clear();
        device->deferred_pipelines.clear();
        device->deferred_timelines.clear();
    }
}

void record_command_error(rhi_device* /*device*/, CommandSlot* cmd, const rookie::base::Status& status) {
    if (cmd == nullptr || status.ok() || cmd->has_error) {
        return;
    }
    cmd->has_error = true;
    cmd->first_error = status;
}

void set_last_error_for_check(HandleCheck check, const char* what) {
    if (check == HandleCheck::kNull) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, std::string(what) + " is null");
    } else if (check == HandleCheck::kStale) {
        set_last_error(RHI_ERR_STALE_HANDLE, std::string(what) + " is stale or destroyed");
    }
}

}  // namespace rookie::rhi

extern "C" rhi_device_t rhi_device_create(const rhi_device_desc_t* desc) {
    using namespace rookie::rhi;
    if (desc == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device desc is null");
        return nullptr;
    }
    if (desc->struct_size < sizeof(rhi_device_desc_t)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device desc struct_size mismatch");
        return nullptr;
    }
    if (!is_known_backend(desc->backend)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "unknown backend");
        return nullptr;
    }

    std::unique_ptr<BackendDevice> backend;
    rookie::base::Status last_status = rookie::base::Status::success();
    if (desc->backend == RHI_BACKEND_AUTO) {
        const uint32_t candidates[] = {RHI_BACKEND_VULKAN, RHI_BACKEND_GL};
        std::string attempt_message;
        for (uint32_t candidate : candidates) {
            auto result = create_backend_device(candidate, *desc);
            if (result.ok()) {
                backend = std::move(result.value());
                break;
            }
            last_status = result.status();
            if (!attempt_message.empty()) {
                attempt_message += "; ";
            }
            attempt_message += backend_name(candidate);
            attempt_message += ": ";
            attempt_message += last_status.message();
            if (candidate == RHI_BACKEND_VULKAN && last_status.code() == rookie::base::ErrorCode::kInvalidArgument) {
                // Invalid adapter index is a caller error, not an auto-selection failure.
                set_last_error(last_status);
                return nullptr;
            }
        }
        if (backend == nullptr) {
            set_last_error(RHI_ERR_UNSUPPORTED,
                           "auto: no backend available (" + attempt_message + ")");
            return nullptr;
        }
    } else {
        auto result = create_backend_device(desc->backend, *desc);
        if (!result.ok()) {
            set_last_error(result.status());
            return nullptr;
        }
        backend = std::move(result.value());
    }

    auto device = std::make_unique<rhi_device>();
    device->magic = kDeviceMagic;
    device->alive = true;
    device->name = backend->name();
    device->backend = backend->backend();
    device->flags = desc->flags;
    device->caps = backend->caps();
    device->impl = std::move(backend);
    device->bindless_slots.resize(1);  // slot 0 is reserved/invalid

    rhi_device* raw = register_device(std::move(device));
    return raw;
}

extern "C" void rhi_device_destroy(rhi_device_t device) {
    using namespace rookie::rhi;
    if (device == nullptr) {
        return;
    }
    std::lock_guard lock(device->mutex);
    if (!device->alive.load(std::memory_order_acquire)) {
        return;
    }
    device->alive.store(false, std::memory_order_release);
    if (device->impl != nullptr) {
        for (QueueSlot& queue : device->queues) {
            if (queue.live && queue.impl != nullptr) {
                queue.impl->wait_idle();
            }
        }
        device->impl->wait_idle();
    }

    for (CommandSlot& cmd : device->commands) {
        cmd.impl.reset();
        cmd.live = false;
    }
    for (QueryPoolSlot& pool : device->query_pools) {
        pool.impl.reset();
        pool.live = false;
    }
    for (VideoFrameSlot& frame : device->video_frames) {
        frame.live = false;
    }
    device->resources.clear();
    device->deferred_releases.clear();
    device->deferred_pipelines.clear();
    device->deferred_timelines.clear();
    device->pipelines.clear();
    device->shaders.clear();
    device->memories.clear();
    device->timelines.clear();
    for (QueueSlot& queue : device->queues) {
        queue.impl.reset();
        queue.live = false;
    }
    device->queues.clear();
    device->query_pools.clear();
    device->commands.clear();
    device->video_frames.clear();
    device->impl.reset();
    device->alive = false;
    unregister_device(device);
}

extern "C" rhi_status_t rhi_device_get_info(rhi_device_t device, rhi_device_info_t* out) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    if (out == nullptr || out->struct_size < sizeof(rhi_device_info_t)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT,
                       "device info is null or struct_size mismatch");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    const BackendDeviceInfo info = device->impl->info();
    std::memset(out->device_name, 0, sizeof(out->device_name));
    std::memset(out->driver_name, 0, sizeof(out->driver_name));
    std::memset(out->driver_info, 0, sizeof(out->driver_info));
    out->backend = device->backend;
    out->vendor_id = info.vendor_id;
    out->device_id = info.device_id;
    out->api_version = info.api_version;
    out->driver_version = info.driver_version;
    std::snprintf(out->device_name, sizeof(out->device_name), "%s", device->name.c_str());
    std::snprintf(out->driver_name, sizeof(out->driver_name), "%s", info.driver_name.c_str());
    std::snprintf(out->driver_info, sizeof(out->driver_info), "%s", info.driver_info.c_str());
    return RHI_OK;
}

extern "C" const char* rhi_device_get_name(rhi_device_t device) {
    if (!rookie::rhi::device_alive(device)) {
        return nullptr;
    }
    return device->name.c_str();
}

extern "C" uint32_t rhi_device_get_backend(rhi_device_t device) {
    if (!rookie::rhi::device_alive(device)) {
        return 0;
    }
    return device->backend;
}

extern "C" uint32_t rhi_device_get_bindless_caps(rhi_device_t device) {
    return rookie::rhi::device_alive(device) ? device->caps.bindless : 0u;
}

extern "C" uint32_t rhi_device_get_modern_caps(rhi_device_t device) {
    return rookie::rhi::device_alive(device) ? device->caps.modern : 0u;
}

extern "C" uint32_t rhi_device_get_subgroup_caps(rhi_device_t device) {
    return rookie::rhi::device_alive(device) ? device->caps.subgroup : 0u;
}

extern "C" uint32_t rhi_device_get_timestamp_caps(rhi_device_t device) {
    return rookie::rhi::device_alive(device) ? device->caps.timestamp : 0u;
}

extern "C" uint32_t rhi_device_get_external_caps(rhi_device_t device) {
    return rookie::rhi::device_alive(device) ? device->caps.external : 0u;
}

extern "C" uint32_t rhi_device_get_indirect_caps(rhi_device_t device) {
    return rookie::rhi::device_alive(device) ? device->caps.indirect : 0u;
}

extern "C" uint32_t rhi_device_get_queue_caps(rhi_device_t device) {
    return rookie::rhi::device_alive(device) ? device->caps.queue_caps : 0u;
}

extern "C" double rhi_device_get_timestamp_period_ns(rhi_device_t device) {
    if (!rookie::rhi::device_alive(device) || (device->caps.timestamp & RHI_TIMESTAMP_PER_QUEUE) == 0u) {
        return 0.0;
    }
    return device->caps.timestamp_period_ns;
}

extern "C" uint32_t rhi_device_get_bindless_slot_limit(rhi_device_t device, uint32_t kind) {
    if (!rookie::rhi::device_alive(device) || kind < 1u || kind > 4u) {
        return 0u;
    }
    return device->caps.bindless_limit[kind];
}

extern "C" rhi_status_t rhi_device_get_subgroup_size(rhi_device_t device, uint32_t shader_stage,
                                                     rhi_subgroup_size_t* out) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    if (out == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "out is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    if (out->struct_size < sizeof(rhi_subgroup_size_t)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "subgroup size struct_size mismatch");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    uint32_t min_size = 0;
    uint32_t max_size = 0;
    uint32_t preferred = 0;
    const rookie::base::Status status =
        device->impl->get_subgroup_size(shader_stage, &min_size, &max_size, &preferred);
    if (!status.ok()) {
        set_last_error(status);
        return to_rhi_status(status);
    }
    out->min_size = min_size;
    out->max_size = max_size;
    out->preferred_size = preferred;
    return RHI_OK;
}
