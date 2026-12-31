#include "core/core_internal.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rookie::rhi {
namespace {

rhi_query_pool* make_pool_token(rhi_device* device, uint32_t index, uint32_t generation) {
    device->query_pool_tokens.push_back(rhi_query_pool{});
    rhi_query_pool* token = &device->query_pool_tokens.back();
    token->token.device = device;
    token->token.index = index;
    token->token.generation = generation;
    token->token.alive = true;
    token->token.magic = kMagicQueryPool;
    return token;
}

bool validation_enabled(const rhi_device* device) noexcept {
    return (device->flags & (RHI_DEVICE_DEBUG | RHI_DEVICE_VALIDATION)) != 0u;
}

bool markers_enabled(const rhi_device* device) noexcept {
    return (device->flags & RHI_DEVICE_PERF_MARKERS) != 0u;
}

bool timestamps_enabled(const rhi_device* device) noexcept {
    return (device->caps.timestamp & RHI_TIMESTAMP_PER_QUEUE) != 0u;
}

rhi_device* pool_device_or_null(rhi_query_pool_t pool) {
    return handle_device_or_null(pool);
}

rhi_device* cmd_device_or_null(rhi_cmd_t cmd) {
    return handle_device_or_null(cmd);
}

bool record_pool_index(CommandSlot* cmd, QueryPoolSlot* pool, uint32_t index) {
    if (cmd == nullptr || pool == nullptr || pool->handle == nullptr) {
        return false;
    }
    const uint32_t pool_index = pool->handle->token.index;
    if (std::find(cmd->query_pool_refs.begin(), cmd->query_pool_refs.end(), pool->handle) ==
        cmd->query_pool_refs.end()) {
        cmd->query_pool_refs.push_back(pool->handle);
        cmd->query_pool_keepalive.push_back(pool->impl);
    }
    const QueryPoolUse use{pool->handle, pool_index, pool->active_segment};
    bool added = false;
    const bool exists = std::any_of(
        cmd->query_pool_uses.begin(), cmd->query_pool_uses.end(), [&](const QueryPoolUse& u) {
            return u.handle == use.handle && u.segment_index == use.segment_index;
        });
    if (!exists) {
        cmd->query_pool_uses.push_back(use);
        added = true;
    }
    if (pool->has_active && pool->active_segment < pool->segments.size()) {
        const uint32_t segment_base = pool->active_segment * pool->seg_size;
        if (index >= segment_base && index < segment_base + pool->seg_size) {
            SegmentState& segment = pool->segments[pool->active_segment];
            const uint32_t offset = index - segment_base + 1u;
            if (offset > segment.used_count) {
                segment.used_count = offset;
            }
        }
    }
    return added;
}

bool allocate_timestamp_index(rhi_device* device, CommandSlot* cmd, QueryPoolSlot* pool,
                              uint32_t* out_index, bool write_timestamp) {
    if (!timestamps_enabled(device) || pool == nullptr) {
        return false;
    }
    if (!pool->has_active) {
        record_command_error(
            device, cmd,
            make_status(RHI_ERR_INVALID_ARGUMENT,
                        "query pool has no active frame segment (call begin_frame first)"));
        return false;
    }
    const uint32_t segment_end = pool->active_base + pool->seg_size;
    if (pool->cursor >= segment_end) {
        record_command_error(
            device, cmd,
            make_status(RHI_ERR_OUT_OF_MEMORY, "query pool frame segment capacity exhausted"));
        return false;
    }
    const uint32_t index = pool->cursor++;
    if (write_timestamp) {
        // Caller records the actual timestamp through the same command list.
    }
    *out_index = index;
    return true;
}

void write_timestamp_locked(rhi_device* device, CommandSlot* cmd, QueryPoolSlot* pool,
                            uint32_t index) {
    if (!timestamps_enabled(device)) {
        return;
    }
    record_pool_index(cmd, pool, index);
    ++cmd->timestamp_writes;
    cmd->impl->write_timestamp(pool->impl.get(), index);
}

}  // namespace
}  // namespace rookie::rhi

extern "C" rhi_query_pool_t rhi_query_pool_create(rhi_device_t device, uint32_t capacity) {
    rhi_query_pool_t pool = nullptr;
    const rhi_status_t status =
        rhi_query_pool_create_ex(device, capacity, RHI_QUERY_POOL_DEFAULT_RING_DEPTH, &pool);
    if (status != RHI_OK) {
        return nullptr;
    }
    return pool;
}

extern "C" rhi_status_t rhi_query_pool_create_ex(rhi_device_t device, uint32_t capacity,
                                                 uint32_t ring_depth, rhi_query_pool_t* out) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    if (out == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "out is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    if (capacity == 0 || ring_depth == 0) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "capacity and ring_depth must be > 0");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    if (capacity < ring_depth) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "capacity must be >= ring_depth");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    auto result = device->impl->create_query_pool(capacity);
    if (!result.ok()) {
        set_last_error(result.status());
        return to_rhi_status(result.status());
    }
    std::lock_guard lock(device->mutex);
    uint32_t index = 0;
    bool reused = false;
    for (uint32_t i = 0; i < device->query_pools.size(); ++i) {
        if (!device->query_pools[i].live) {
            index = i;
            reused = true;
            break;
        }
    }
    if (!reused) {
        device->query_pools.emplace_back();
        index = static_cast<uint32_t>(device->query_pools.size() - 1);
    }
    QueryPoolSlot& slot = device->query_pools[index];
    slot.live = true;
    slot.impl = std::shared_ptr<BackendQueryPool>(std::move(result.value()));
    slot.capacity = capacity;
    slot.ring_depth = ring_depth;
    slot.seg_size = capacity / ring_depth;
    slot.segments.assign(ring_depth, SegmentState{});
    slot.resolved_flags.assign(capacity, 0);
    slot.bound_queue_index = 0xFFFFFFFFu;
    slot.bound_queue_generation = 0;
    slot.handle = make_pool_token(device, index, slot.generation);
    slot.has_active = false;
    slot.active_segment = 0;
    slot.active_frame_index = 0;
    slot.active_base = 0;
    slot.cursor = 0;
    slot.has_begun = false;
    slot.latest_frame_index = 0;
    *out = slot.handle;
    return RHI_OK;
}

extern "C" void rhi_query_pool_destroy(rhi_query_pool_t pool) {
    using namespace rookie::rhi;
    if (pool == nullptr) {
        return;
    }
    rhi_device* device = pool_device_or_null(pool);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "query pool is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    QueryPoolSlot* slot = nullptr;
    if (check_handle(pool, device->query_pools, &slot) != HandleCheck::kOk) {
        set_last_error(RHI_ERR_STALE_HANDLE, "query pool is stale");
        return;
    }
    pool->token.alive.store(false, std::memory_order_release);
    slot->live = false;
    slot->generation = (slot->generation % 0xFFFFFFFFu) + 1u;
    slot->handle = nullptr;
    slot->impl.reset();
    slot->segments.clear();
    slot->resolved_flags.clear();
    slot->bound_queue_index = 0xFFFFFFFFu;
    slot->bound_queue_generation = 0;
}

extern "C" rhi_status_t rhi_query_pool_begin_frame(rhi_query_pool_t pool, uint32_t frame_index,
                                                   uint32_t* out_base) {
    using namespace rookie::rhi;
    if (pool == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "query pool is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    rhi_device* device = pool_device_or_null(pool);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "query pool is stale");
        return RHI_ERR_STALE_HANDLE;
    }
    if (out_base == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "out_base is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    std::lock_guard lock(device->mutex);
    QueryPoolSlot* slot = nullptr;
    const HandleCheck check = check_handle(pool, device->query_pools, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "query pool");
        return check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE;
    }
    const uint32_t segment_index = frame_index % slot->ring_depth;
    SegmentState& segment = slot->segments[segment_index];
    if (segment.state == SegmentState::State::kRecording ||
        segment.state == SegmentState::State::kSubmitted) {
        set_last_error(RHI_ERR_NOT_READY,
                       "query pool segment was not resolved before reuse");
        return RHI_ERR_NOT_READY;
    }
    const bool reused = segment.state == SegmentState::State::kResolved;
    segment.state = SegmentState::State::kRecording;
    segment.frame_index = frame_index;
    segment.submitted = false;
    segment.reused = reused;
    segment.used_count = 0;
    const uint32_t base = segment_index * slot->seg_size;
    slot->has_active = true;
    slot->active_segment = segment_index;
    slot->active_frame_index = frame_index;
    slot->active_base = base;
    slot->cursor = base;
    slot->has_begun = true;
    slot->latest_frame_index = frame_index;
    std::fill(slot->resolved_flags.begin() + base,
              slot->resolved_flags.begin() + base + slot->seg_size, 0);
    slot->impl->reset_segment(base, slot->seg_size);
    *out_base = base;
    return RHI_OK;
}

extern "C" rhi_status_t rhi_query_pool_get_segment(rhi_query_pool_t pool, uint32_t frame_index,
                                                   uint32_t* out_base, uint32_t* out_count) {
    using namespace rookie::rhi;
    if (pool == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "query pool is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    rhi_device* device = pool_device_or_null(pool);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "query pool is stale");
        return RHI_ERR_STALE_HANDLE;
    }
    if (out_base == nullptr || out_count == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "out_base or out_count is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    std::lock_guard lock(device->mutex);
    QueryPoolSlot* slot = nullptr;
    const HandleCheck check = check_handle(pool, device->query_pools, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "query pool");
        return check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE;
    }
    if (!slot->has_begun || frame_index > slot->latest_frame_index) {
        set_last_error(RHI_ERR_NOT_READY, "frame_index has not begun in this query pool");
        return RHI_ERR_NOT_READY;
    }
    const uint32_t segment_index = frame_index % slot->ring_depth;
    const SegmentState& segment = slot->segments[segment_index];
    if (segment.state == SegmentState::State::kFree || segment.frame_index != frame_index) {
        set_last_error(RHI_ERR_NOT_READY, "frame segment is not active for this frame_index");
        return RHI_ERR_NOT_READY;
    }
    *out_base = segment_index * slot->seg_size;
    *out_count = slot->seg_size;
    return RHI_OK;
}

extern "C" rhi_timestamp_readback_t rhi_query_pool_resolve(rhi_query_pool_t pool, uint32_t start,
                                                           uint32_t count) {
    using namespace rookie::rhi;
    rhi_timestamp_readback_t empty{nullptr, nullptr, 0};
    if (pool == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "query pool is null");
        return empty;
    }
    rhi_device* device = pool_device_or_null(pool);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "query pool is stale");
        return empty;
    }
    if (count == 0) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "resolve count must be > 0");
        return empty;
    }
    std::lock_guard lock(device->mutex);
    QueryPoolSlot* slot = nullptr;
    const HandleCheck check = check_handle(pool, device->query_pools, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "query pool");
        return empty;
    }
    const uint64_t end = static_cast<uint64_t>(start) + count;
    if (end > slot->capacity) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "resolve range is out of bounds");
        return empty;
    }
    const uint32_t segment_index = start / slot->seg_size;
    const uint32_t segment_end_index = static_cast<uint32_t>((end - 1) / slot->seg_size);
    const uint32_t segment_base = segment_index * slot->seg_size;
    if (segment_index != segment_end_index || start < segment_base ||
        end > segment_base + slot->seg_size) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "resolve range crosses query pool segments");
        return empty;
    }
    SegmentState& segment = slot->segments[segment_index];
    if (segment.state == SegmentState::State::kFree) {
        set_last_error(RHI_ERR_NOT_READY, "query pool segment has not been begun");
        return empty;
    }
    if (segment.reused && !segment.submitted) {
        set_last_error(RHI_ERR_NOT_READY,
                       "query pool segment was reused and new frame is not submitted");
        return empty;
    }
    BackendTimestampResult backend = slot->impl->resolve(start, count);
    if (backend.values.size() != count || backend.available.size() != count) {
        backend.values.assign(count, 0);
        backend.available.assign(count, 0);
    }
    const bool has_timestamps = timestamps_enabled(device);
    uint64_t* values = static_cast<uint64_t*>(std::malloc(sizeof(uint64_t) * count));
    uint8_t* available = static_cast<uint8_t*>(std::malloc(sizeof(uint8_t) * count));
    if (values == nullptr || available == nullptr) {
        std::free(values);
        std::free(available);
        set_last_error(RHI_ERR_OUT_OF_MEMORY, "timestamp readback allocation failed");
        return empty;
    }
    const uint32_t segment_local_start = start - segment_base;
    for (uint32_t i = 0; i < count; ++i) {
        const bool ready = has_timestamps && backend.available[i] != 0;
        available[i] = ready ? 1 : 0;
        values[i] = ready ? backend.values[i] : 0;
        if (ready && start + i < slot->resolved_flags.size()) {
            slot->resolved_flags[start + i] = 1;
        }
    }
    bool all_resolved = true;
    for (uint32_t i = 0; i < segment.used_count; ++i) {
        const uint32_t flag_index = segment_base + i;
        if (flag_index >= slot->resolved_flags.size() ||
            slot->resolved_flags[flag_index] == 0) {
            all_resolved = false;
            break;
        }
    }
    (void)segment_local_start;
    if (all_resolved && (segment.used_count == 0 || segment.used_count <= slot->seg_size)) {
        segment.state = SegmentState::State::kResolved;
    }
    rhi_timestamp_readback_t result{};
    result.values = values;
    result.available = available;
    result.count = count;
    return result;
}

extern "C" void rhi_timestamp_readback_release(rhi_timestamp_readback_t rb) {
    std::free(rb.values);
    std::free(rb.available);
}

extern "C" void rhi_cmd_write_timestamp(rhi_cmd_t cmd, rhi_query_pool_t pool, uint32_t index) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = cmd_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    CommandSlot* command = nullptr;
    const HandleCheck ccheck = check_handle(cmd, device->commands, &command);
    if (ccheck != HandleCheck::kOk) {
        set_last_error_for_check(ccheck, "command list");
        return;
    }
    if (command->state != CommandSlot::State::kRecording) {
        record_command_error(device, command,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "command list is not recording"));
        return;
    }
    if (pool == nullptr) {
        record_command_error(device, command,
                             make_status(RHI_ERR_INVALID_ARGUMENT, "query pool is null"));
        return;
    }
    if (pool_device_or_null(pool) != device) {
        record_command_error(device, command,
                             make_status(RHI_ERR_STALE_HANDLE, "query pool is stale"));
        return;
    }
    QueryPoolSlot* pool_slot = nullptr;
    const HandleCheck pcheck = check_handle(pool, device->query_pools, &pool_slot);
    if (pcheck != HandleCheck::kOk) {
        record_command_error(device, command,
                             make_status(pcheck == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                                       : RHI_ERR_INVALID_ARGUMENT,
                                         "query pool is invalid"));
        return;
    }
    if (!timestamps_enabled(device)) {
        return;
    }
    if (!pool_slot->has_active) {
        record_command_error(
            device, command,
            make_status(RHI_ERR_INVALID_ARGUMENT,
                        "query pool has no active frame segment (call begin_frame first)"));
        return;
    }
    const uint32_t segment_end = pool_slot->active_base + pool_slot->seg_size;
    if (index < pool_slot->active_base || index >= segment_end) {
        record_command_error(
            device, command,
            make_status(RHI_ERR_INVALID_ARGUMENT,
                        "timestamp index is outside the active query pool frame segment"));
        return;
    }
    if (index >= pool_slot->cursor) {
        pool_slot->cursor = index + 1;
    }
    record_pool_index(command, pool_slot, index);
    ++command->timestamp_writes;
    command->impl->write_timestamp(pool_slot->impl.get(), index);
}

extern "C" void rhi_cmd_begin_marker(rhi_cmd_t cmd, const char* name, uint32_t color) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = cmd_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    CommandSlot* command = nullptr;
    if (check_handle(cmd, device->commands, &command) != HandleCheck::kOk) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    if (!markers_enabled(device)) {
        return;
    }
    if (command->state != CommandSlot::State::kRecording) {
        record_command_error(device, command,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "command list is not recording"));
        return;
    }
    command->impl->begin_marker(name != nullptr ? name : "", color);
    ++command->marker_depth;
    ++command->markers;
}

extern "C" void rhi_cmd_end_marker(rhi_cmd_t cmd) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = cmd_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    CommandSlot* command = nullptr;
    if (check_handle(cmd, device->commands, &command) != HandleCheck::kOk) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    if (!markers_enabled(device)) {
        return;
    }
    if (command->state != CommandSlot::State::kRecording) {
        record_command_error(device, command,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "command list is not recording"));
        return;
    }
    if (command->marker_depth == 0) {
        if (validation_enabled(device)) {
            record_command_error(device, command,
                                 make_status(RHI_ERR_VALIDATION,
                                             "rhi_cmd_end_marker without matching begin_marker"));
        }
        return;
    }
    --command->marker_depth;
    command->impl->end_marker();
    ++command->markers;
}

extern "C" void rhi_cmd_marker_msg(rhi_cmd_t cmd, const char* msg, uint32_t color) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = cmd_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    CommandSlot* command = nullptr;
    if (check_handle(cmd, device->commands, &command) != HandleCheck::kOk) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    if (!markers_enabled(device)) {
        return;
    }
    if (command->state != CommandSlot::State::kRecording) {
        record_command_error(device, command,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "command list is not recording"));
        return;
    }
    command->impl->marker_msg(msg != nullptr ? msg : "", color);
    ++command->markers;
}

extern "C" rhi_perf_scope_t rhi_cmd_perf_begin(rhi_cmd_t cmd, const char* name, uint32_t color,
                                               rhi_query_pool_t pool) {
    using namespace rookie::rhi;
    rhi_perf_scope_t scope{};
    scope.struct_size = sizeof(rhi_perf_scope_t);
    scope.name = name;
    scope.color = color;
    scope.pool = pool;
    scope.begin_index = 0xFFFFFFFFu;
    scope.end_index = 0xFFFFFFFFu;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return scope;
    }
    rhi_device* device = cmd_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return scope;
    }
    std::lock_guard lock(device->mutex);
    CommandSlot* command = nullptr;
    const HandleCheck ccheck = check_handle(cmd, device->commands, &command);
    if (ccheck != HandleCheck::kOk) {
        set_last_error_for_check(ccheck, "command list");
        return scope;
    }
    if (command->state != CommandSlot::State::kRecording) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is not recording");
        record_command_error(device, command,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "command list is not recording"));
        return scope;
    }
    QueryPoolSlot* pool_slot = nullptr;
    if (pool != nullptr) {
        if (pool_device_or_null(pool) != device) {
            record_command_error(device, command,
                                 make_status(RHI_ERR_STALE_HANDLE, "query pool is stale"));
            scope.pool = nullptr;
        } else {
            const HandleCheck pcheck = check_handle(pool, device->query_pools, &pool_slot);
            if (pcheck != HandleCheck::kOk) {
                record_command_error(
                    device, command,
                    make_status(pcheck == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                               : RHI_ERR_INVALID_ARGUMENT,
                                "query pool is invalid"));
                scope.pool = nullptr;
            }
        }
    }
    if (pool_slot != nullptr) {
        uint32_t index = 0;
        if (allocate_timestamp_index(device, command, pool_slot, &index, true)) {
            scope.begin_index = index;
            write_timestamp_locked(device, command, pool_slot, index);
        }
    }
    if (markers_enabled(device)) {
        command->impl->begin_marker(name != nullptr ? name : "", color);
        ++command->marker_depth;
        ++command->markers;
    }
    command->scope_stack.push_back(scope);
    return scope;
}

extern "C" rhi_perf_scope_t rhi_cmd_perf_end(rhi_cmd_t cmd, rhi_perf_scope_t scope) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return scope;
    }
    rhi_device* device = cmd_device_or_null(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return scope;
    }
    std::lock_guard lock(device->mutex);
    CommandSlot* command = nullptr;
    const HandleCheck ccheck = check_handle(cmd, device->commands, &command);
    if (ccheck != HandleCheck::kOk) {
        set_last_error_for_check(ccheck, "command list");
        return scope;
    }
    if (command->state != CommandSlot::State::kRecording) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is not recording");
        record_command_error(device, command,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "command list is not recording"));
        return scope;
    }
    const bool stack_ok = !command->scope_stack.empty() &&
                          command->scope_stack.back().begin_index == scope.begin_index &&
                          command->scope_stack.back().pool == scope.pool;
    if (!stack_ok && validation_enabled(device)) {
        record_command_error(
            device, command,
            make_status(RHI_ERR_VALIDATION,
                        "rhi_cmd_perf_end scope does not match the top of the scope stack"));
        return scope;
    }
    if (!command->scope_stack.empty()) {
        command->scope_stack.pop_back();
    }
    QueryPoolSlot* pool_slot = nullptr;
    if (scope.pool != nullptr) {
        if (pool_device_or_null(scope.pool) == device) {
            if (check_handle(scope.pool, device->query_pools, &pool_slot) != HandleCheck::kOk) {
                pool_slot = nullptr;
            }
        }
    }
    if (pool_slot != nullptr) {
        uint32_t index = 0;
        if (allocate_timestamp_index(device, command, pool_slot, &index, true)) {
            scope.end_index = index;
            write_timestamp_locked(device, command, pool_slot, index);
        }
    }
    if (markers_enabled(device)) {
        if (command->marker_depth > 0) {
            --command->marker_depth;
            command->impl->end_marker();
            ++command->markers;
        }
    }
    return scope;
}

extern "C" void rhi_queue_get_frame_stats(rhi_queue_t queue, uint32_t frame_index,
                                          rhi_frame_stats_t* out) {
    using namespace rookie::rhi;
    if (queue == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "queue is null");
        return;
    }
    rhi_device* device = handle_device_or_null(queue);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "queue is stale");
        return;
    }
    if (out == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "out is null");
        return;
    }
    if (out->struct_size < sizeof(rhi_frame_stats_t)) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "frame stats struct_size mismatch");
        return;
    }
    std::lock_guard lock(device->mutex);
    QueueSlot* queue_slot = nullptr;
    const HandleCheck check = check_handle(queue, device->queues, &queue_slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "queue");
        return;
    }
    const uint32_t latest = queue_slot->last_frame_index.load(std::memory_order_relaxed);
    if (latest == 0xFFFFFFFFu || frame_index > latest) {
        set_last_error(RHI_ERR_NOT_READY, "frame stats are not available yet");
        return;
    }
    std::lock_guard stats_lock(queue_slot->stats_mutex);
    for (const FrameStatsEntry& entry : queue_slot->stats) {
        if (entry.valid && entry.frame_index == frame_index) {
            out->frame_index = entry.stats.frame_index;
            out->record_ns = entry.stats.record_ns;
            out->submit_ns = entry.stats.submit_ns;
            out->wait_ns = entry.stats.wait_ns;
            out->frame_ns = entry.stats.frame_ns;
            out->draw_calls = entry.stats.draw_calls;
            out->dispatches = entry.stats.dispatches;
            out->barriers = entry.stats.barriers;
            out->bindless_binds = entry.stats.bindless_binds;
            out->markers = entry.stats.markers;
            out->timestamp_writes = entry.stats.timestamp_writes;
            out->reserved[0] = entry.stats.reserved[0];
            out->reserved[1] = entry.stats.reserved[1];
            clear_last_error();
            return;
        }
    }
    set_last_error(RHI_ERR_NOT_READY, "frame stats were overwritten in the ring buffer");
}
