#include "core/core_internal.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace rookie::rhi {
namespace {

rhi_queue* make_queue_token(rhi_device* device, uint32_t index, uint32_t generation) {
    device->queue_tokens.push_back(rhi_queue{});
    rhi_queue* token = &device->queue_tokens.back();
    token->token.device = device;
    token->token.index = index;
    token->token.generation = generation;
    token->token.alive = true;
    token->token.magic = kMagicQueue;
    return token;
}

rhi_cmd* make_command_token(rhi_device* device, uint32_t index, uint32_t generation) {
    device->command_tokens.push_back(rhi_cmd{});
    rhi_cmd* token = &device->command_tokens.back();
    token->token.device = device;
    token->token.index = index;
    token->token.generation = generation;
    token->token.alive = true;
    token->token.magic = kMagicCommand;
    return token;
}

bool valid_stage_mask(uint32_t mask) noexcept {
    return (mask & ~0xFFFFu) == 0u;
}

bool valid_access_mask(uint32_t mask) noexcept {
    return (mask & ~0x3FFFu) == 0u;
}

bool valid_layout(uint32_t layout) noexcept {
    return layout <= RHI_LAYOUT_PRESENT;
}

bool validation_enabled(const rhi_device* device) noexcept {
    return (device->flags & (RHI_DEVICE_DEBUG | RHI_DEVICE_VALIDATION)) != 0u;
}

rhi_device* command_device(rhi_cmd_t cmd) {
    return handle_device_or_null(cmd);
}

CommandSlot* require_recording(rhi_device* device, rhi_cmd_t cmd, rookie::base::Status* error) {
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

bool resolve_queue_family(rhi_device* device, uint32_t queue_id, uint32_t* family) {
    if (queue_id == 0) {
        *family = 0xFFFFFFFFu;
        return true;
    }
    for (uint32_t i = 0; i < device->queues.size(); ++i) {
        QueueSlot& queue = device->queues[i];
        if (queue.live && queue.id == queue_id) {
            *family = queue.impl->family_index();
            return true;
        }
    }
    return false;
}

rhi_status_t submit_batch_locked(rhi_device* device, rhi_queue_t queue,
                                 const rhi_cmd_t* cmds, uint32_t count, rhi_timeline_t timeline,
                                 uint64_t signal_value) {
    if (queue == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "queue is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    QueueSlot* queue_slot = nullptr;
    const HandleCheck qcheck = check_handle(queue, device->queues, &queue_slot);
    if (qcheck != HandleCheck::kOk) {
        set_last_error_for_check(qcheck, "queue");
        return qcheck == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE;
    }
    if (cmds == nullptr || count == 0) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list array is null or empty");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    std::vector<BackendCommandList*> impls;
    impls.reserve(count);
    std::vector<uint32_t> command_indices;
    command_indices.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        if (cmds[i] == nullptr) {
            set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list entry is null");
            return RHI_ERR_INVALID_ARGUMENT;
        }
        rhi_device* cmd_device = handle_device_or_null(cmds[i]);
        if (cmd_device != device) {
            set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale or from another device");
            return RHI_ERR_STALE_HANDLE;
        }
        CommandSlot* slot = nullptr;
        const HandleCheck ccheck = check_handle(cmds[i], device->commands, &slot);
        if (ccheck != HandleCheck::kOk) {
            set_last_error_for_check(ccheck, "command list");
            return ccheck == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE;
        }
        if (slot->state == CommandSlot::State::kPoisoned ||
            (slot->has_error && slot->state != CommandSlot::State::kRecording)) {
            set_last_error(slot->first_error);
            return to_rhi_status(slot->first_error);
        }
        if (slot->state != CommandSlot::State::kClosed) {
            set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list must be closed before submit");
            return RHI_ERR_INVALID_ARGUMENT;
        }
        if (slot->queue_type != queue_slot->queue_type) {
            set_last_error(RHI_ERR_INVALID_ARGUMENT,
                           "command list queue type does not match target queue type");
            return RHI_ERR_INVALID_ARGUMENT;
        }
        for (rhi_timeline_t ref : slot->timeline_refs) {
            TimelineSlot* ref_slot = nullptr;
            const HandleCheck ref_check = check_handle(ref, device->timelines, &ref_slot);
            if (ref == nullptr || handle_device_or_null(ref) != device ||
                ref_check != HandleCheck::kOk) {
                set_last_error(RHI_ERR_STALE_HANDLE,
                               "command list references a stale timeline");
                return RHI_ERR_STALE_HANDLE;
            }
        }
        for (rhi_pipeline_t ref : slot->pipeline_refs) {
            PipelineSlot* ref_slot = nullptr;
            const HandleCheck ref_check = check_handle(ref, device->pipelines, &ref_slot);
            if (ref == nullptr || handle_device_or_null(ref) != device ||
                ref_check != HandleCheck::kOk) {
                set_last_error(RHI_ERR_STALE_HANDLE,
                               "command list references a stale pipeline");
                return RHI_ERR_STALE_HANDLE;
            }
        }
        impls.push_back(slot->impl.get());
        command_indices.push_back(cmds[i]->token.index);
    }
    BackendTimeline* timeline_impl = nullptr;
    if (timeline != nullptr) {
        rhi_device* timeline_device = handle_device_or_null(timeline);
        if (timeline_device != device) {
            set_last_error(RHI_ERR_STALE_HANDLE, "timeline is stale or from another device");
            return RHI_ERR_STALE_HANDLE;
        }
        TimelineSlot* tslot = nullptr;
        const HandleCheck tcheck = check_handle(timeline, device->timelines, &tslot);
        if (tcheck != HandleCheck::kOk) {
            set_last_error_for_check(tcheck, "timeline");
            return tcheck == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE;
        }
        timeline_impl = tslot->impl.get();
    }

    const uint64_t submit_start = now_ns();
    const rookie::base::Status submit_status =
        queue_slot->impl->submit(impls, timeline_impl, signal_value);
    if (!submit_status.ok()) {
        set_last_error(submit_status);
        return to_rhi_status(submit_status);
    }
    const uint64_t submit_end = now_ns();

    uint32_t frame_index = 0;
    const uint32_t last = queue_slot->last_frame_index.load(std::memory_order_relaxed);
    if (last != 0xFFFFFFFFu) {
        frame_index = last + 1;
    }
    queue_slot->last_frame_index.store(frame_index, std::memory_order_relaxed);

    rhi_frame_stats_t stats{};
    stats.struct_size = sizeof(rhi_frame_stats_t);
    stats.frame_index = frame_index;
    stats.submit_ns = submit_end >= submit_start ? submit_end - submit_start : 0;
    stats.wait_ns = device->pending_wait_ns.exchange(0, std::memory_order_relaxed);
    stats.frame_ns = queue_slot->has_submitted && submit_start >= queue_slot->last_submit_ns
                         ? submit_start - queue_slot->last_submit_ns
                         : 0;
    queue_slot->last_submit_ns = submit_start;
    queue_slot->has_submitted = true;

    std::vector<uint32_t> pool_indices;
    for (uint32_t i = 0; i < count; ++i) {
        CommandSlot& cmd = device->commands[command_indices[i]];
        cmd.state = CommandSlot::State::kSubmitted;
        cmd.has_last_queue = true;
        cmd.last_queue_index = queue->token.index;
        cmd.last_queue_generation = queue_slot->generation;
        cmd.submit_frame_index = frame_index;
        stats.record_ns += cmd.record_ns;
        stats.draw_calls += cmd.draw_calls;
        stats.dispatches += cmd.dispatches;
        stats.barriers += cmd.barriers;
        stats.bindless_binds += cmd.bindless_binds;
        stats.markers += cmd.markers;
        stats.timestamp_writes += cmd.timestamp_writes;
        for (uint32_t pool_index : cmd.query_pool_indices) {
            if (std::find(pool_indices.begin(), pool_indices.end(), pool_index) ==
                pool_indices.end()) {
                pool_indices.push_back(pool_index);
            }
        }
    }
    for (uint32_t pool_index : pool_indices) {
        if (pool_index >= device->query_pools.size()) {
            continue;
        }
        QueryPoolSlot& pool = device->query_pools[pool_index];
        if (!pool.live || !pool.has_active || pool.active_segment >= pool.segments.size()) {
            continue;
        }
        SegmentState& segment = pool.segments[pool.active_segment];
        segment.submitted = true;
    }
    {
        std::lock_guard stats_lock(queue_slot->stats_mutex);
        FrameStatsEntry& entry = queue_slot->stats[frame_index % kFrameStatsRingDepth];
        entry.valid = true;
        entry.frame_index = frame_index;
        entry.stats = stats;
    }
    clear_last_error();
    return RHI_OK;
}

}  // namespace
}  // namespace rookie::rhi

extern "C" rhi_queue_t rhi_queue_create(rhi_device_t device, uint32_t queue_type) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    if (queue_type > RHI_QUEUE_TRANSFER) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "unknown queue type");
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    const uint32_t queue_id = device->next_queue_id;
    auto result = device->impl->create_queue(queue_type, queue_id);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    uint32_t index = 0;
    bool reused = false;
    for (uint32_t i = 0; i < device->queues.size(); ++i) {
        if (!device->queues[i].live) {
            index = i;
            reused = true;
            break;
        }
    }
    if (!reused) {
        device->queues.emplace_back();
        index = static_cast<uint32_t>(device->queues.size() - 1);
    }
    QueueSlot& slot = device->queues[index];
    slot.live = true;
    slot.id = queue_id;
    slot.queue_type = queue_type;
    slot.impl = std::move(result.value());
    slot.last_frame_index.store(0xFFFFFFFFu, std::memory_order_relaxed);
    slot.last_submit_ns = 0;
    slot.has_submitted = false;
    slot.stats.fill(FrameStatsEntry{});
    ++device->next_queue_id;
    return make_queue_token(device, index, slot.generation);
}

extern "C" void rhi_queue_destroy(rhi_queue_t queue) {
    using namespace rookie::rhi;
    if (queue == nullptr) {
        return;
    }
    rhi_device* device = handle_device_or_null(queue);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "queue is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    QueueSlot* slot = nullptr;
    if (check_handle(queue, device->queues, &slot) != HandleCheck::kOk) {
        set_last_error(RHI_ERR_STALE_HANDLE, "queue is stale");
        return;
    }
    slot->impl->wait_idle();
    queue->token.alive = false;
    slot->live = false;
    slot->generation = (slot->generation % 0xFFFFFFFFu) + 1u;
    slot->impl.reset();
}

extern "C" uint32_t rhi_queue_get_id(rhi_queue_t queue) {
    using namespace rookie::rhi;
    if (queue == nullptr) {
        return 0;
    }
    rhi_device* device = handle_device_or_null(queue);
    if (device == nullptr) {
        return 0;
    }
    std::lock_guard lock(device->mutex);
    QueueSlot* slot = nullptr;
    if (check_handle(queue, device->queues, &slot) != HandleCheck::kOk) {
        return 0;
    }
    return slot->id;
}

extern "C" rhi_cmd_t rhi_cmd_create(rhi_device_t device, uint32_t queue_type) {
    using namespace rookie::rhi;
    if (!device_alive(device) || device->impl == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "device is null or destroyed");
        return nullptr;
    }
    if (queue_type > RHI_QUEUE_TRANSFER) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "unknown queue type");
        return nullptr;
    }
    std::lock_guard lock(device->mutex);
    auto result = device->impl->create_command_list(queue_type);
    if (!result.ok()) {
        set_last_error(result.status());
        return nullptr;
    }
    uint32_t index = 0;
    bool reused = false;
    for (uint32_t i = 0; i < device->commands.size(); ++i) {
        if (!device->commands[i].live) {
            index = i;
            reused = true;
            break;
        }
    }
    if (!reused) {
        device->commands.push_back(CommandSlot{});
        index = static_cast<uint32_t>(device->commands.size() - 1);
    }
    CommandSlot& slot = device->commands[index];
    slot.live = true;
    slot.state = CommandSlot::State::kCreated;
    slot.queue_type = queue_type;
    slot.impl = std::move(result.value());
    slot.has_error = false;
    slot.first_error = rookie::base::Status::success();
    slot.marker_depth = 0;
    slot.scope_stack.clear();
    slot.record_start_ns = 0;
    slot.record_ns = 0;
    slot.draw_calls = 0;
    slot.dispatches = 0;
    slot.barriers = 0;
    slot.bindless_binds = 0;
    slot.markers = 0;
    slot.timestamp_writes = 0;
    slot.query_pool_indices.clear();
    slot.timeline_refs.clear();
    slot.pipeline_refs.clear();
    slot.in_render = false;
    slot.bound_pipeline = nullptr;
    slot.render_color_format = 0;
    slot.has_last_queue = false;
    return make_command_token(device, index, slot.generation);
}

extern "C" void rhi_cmd_destroy(rhi_cmd_t cmd) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        return;
    }
    rhi_device* device = handle_device_or_null(cmd);
    if (device == nullptr) {
        return;
    }
    std::lock_guard lock(device->mutex);
    CommandSlot* slot = nullptr;
    if (check_handle(cmd, device->commands, &slot) != HandleCheck::kOk) {
        return;
    }
    if (slot->has_last_queue) {
        // Ensure the command pool is not destroyed while GPU work is still pending.
        if (slot->last_queue_index < device->queues.size()) {
            QueueSlot& queue = device->queues[slot->last_queue_index];
            if (queue.live && queue.generation == slot->last_queue_generation &&
                queue.impl != nullptr) {
                queue.impl->poll_completed();
                if (!queue.impl->is_idle()) {
                    queue.impl->wait_idle();
                }
            }
        }
    }
    cmd->token.alive = false;
    slot->live = false;
    slot->generation = (slot->generation % 0xFFFFFFFFu) + 1u;
    slot->impl.reset();
    slot->scope_stack.clear();
    slot->timeline_refs.clear();
    slot->pipeline_refs.clear();
    slot->in_render = false;
    slot->bound_pipeline = nullptr;
    slot->render_color_format = 0;
}

extern "C" rhi_status_t rhi_cmd_begin(rhi_cmd_t cmd) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    rhi_device* device = command_device(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return RHI_ERR_STALE_HANDLE;
    }
    std::lock_guard lock(device->mutex);
    CommandSlot* slot = nullptr;
    const HandleCheck check = check_handle(cmd, device->commands, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "command list");
        return check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE;
    }
    if (slot->state != CommandSlot::State::kCreated) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is not in created state");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    const rookie::base::Status status = slot->impl->begin();
    if (!status.ok()) {
        set_last_error(status);
        record_command_error(device, slot, status);
        return to_rhi_status(status);
    }
    slot->state = CommandSlot::State::kRecording;
    slot->record_start_ns = now_ns();
    slot->has_error = false;
    slot->first_error = rookie::base::Status::success();
    slot->marker_depth = 0;
    slot->scope_stack.clear();
    slot->draw_calls = 0;
    slot->dispatches = 0;
    slot->barriers = 0;
    slot->bindless_binds = 0;
    slot->markers = 0;
    slot->timestamp_writes = 0;
    slot->query_pool_indices.clear();
    slot->timeline_refs.clear();
    slot->pipeline_refs.clear();
    slot->in_render = false;
    slot->bound_pipeline = nullptr;
    slot->render_color_format = 0;
    return RHI_OK;
}

extern "C" rhi_status_t rhi_cmd_end(rhi_cmd_t cmd) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    rhi_device* device = command_device(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return RHI_ERR_STALE_HANDLE;
    }
    std::lock_guard lock(device->mutex);
    CommandSlot* slot = nullptr;
    const HandleCheck check = check_handle(cmd, device->commands, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "command list");
        return check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE;
    }
    if (slot->state != CommandSlot::State::kRecording) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is not recording");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    if (validation_enabled(device) && slot->marker_depth > 0) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "unbalanced debug marker scope at rhi_cmd_end"));
    }
    if (validation_enabled(device) && !slot->scope_stack.empty()) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "unbalanced perf scope stack at rhi_cmd_end"));
    }
    if (slot->in_render) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_VALIDATION,
                                         "unclosed render pass at rhi_cmd_end"));
        slot->impl->end_render();
        slot->in_render = false;
        slot->bound_pipeline = nullptr;
        slot->render_color_format = 0;
    }
    const rookie::base::Status end_status = slot->impl->end();
    if (!end_status.ok()) {
        record_command_error(device, slot, end_status);
    }
    const uint64_t end_ns = now_ns();
    slot->record_ns += end_ns >= slot->record_start_ns ? end_ns - slot->record_start_ns : 0;
    if (slot->has_error) {
        slot->state = CommandSlot::State::kPoisoned;
        set_last_error(slot->first_error);
        return to_rhi_status(slot->first_error);
    }
    slot->state = CommandSlot::State::kClosed;
    return RHI_OK;
}

extern "C" rhi_status_t rhi_cmd_reset(rhi_cmd_t cmd) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    rhi_device* device = command_device(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return RHI_ERR_STALE_HANDLE;
    }
    std::lock_guard lock(device->mutex);
    CommandSlot* slot = nullptr;
    const HandleCheck check = check_handle(cmd, device->commands, &slot);
    if (check != HandleCheck::kOk) {
        set_last_error_for_check(check, "command list");
        return check == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE;
    }
    if (slot->state == CommandSlot::State::kRecording) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "cannot reset a recording command list");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    if (slot->state == CommandSlot::State::kSubmitted && slot->has_last_queue) {
        bool queue_idle = true;
        if (slot->last_queue_index < device->queues.size()) {
            QueueSlot& queue = device->queues[slot->last_queue_index];
            if (queue.live && queue.generation == slot->last_queue_generation &&
                queue.impl != nullptr) {
                queue.impl->poll_completed();
                queue_idle = queue.impl->is_idle();
            }
        }
        if (!queue_idle) {
            set_last_error(RHI_ERR_INVALID_ARGUMENT,
                           "cannot reset command list before submitted GPU work completes");
            return RHI_ERR_INVALID_ARGUMENT;
        }
    }
    const rookie::base::Status status = slot->impl->reset();
    if (!status.ok()) {
        set_last_error(status);
        return to_rhi_status(status);
    }
    slot->state = CommandSlot::State::kCreated;
    slot->has_error = false;
    slot->first_error = rookie::base::Status::success();
    slot->marker_depth = 0;
    slot->scope_stack.clear();
    slot->record_start_ns = 0;
    slot->record_ns = 0;
    slot->draw_calls = 0;
    slot->dispatches = 0;
    slot->barriers = 0;
    slot->bindless_binds = 0;
    slot->markers = 0;
    slot->timestamp_writes = 0;
    slot->query_pool_indices.clear();
    slot->timeline_refs.clear();
    slot->pipeline_refs.clear();
    slot->in_render = false;
    slot->bound_pipeline = nullptr;
    slot->render_color_format = 0;
    slot->has_last_queue = false;
    return RHI_OK;
}

extern "C" rhi_status_t rhi_queue_submit(rhi_queue_t queue, rhi_cmd_t cmd, rhi_timeline_t timeline,
                                         uint64_t signal_value) {
    using namespace rookie::rhi;
    if (queue == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "queue is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    rhi_device* device = handle_device_or_null(queue);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "queue is stale");
        return RHI_ERR_STALE_HANDLE;
    }
    std::lock_guard lock(device->mutex);
    return submit_batch_locked(device, queue, &cmd, 1, timeline, signal_value);
}

extern "C" rhi_status_t rhi_queue_submit_batch(rhi_queue_t queue, const rhi_cmd_t* cmds,
                                               uint32_t count, rhi_timeline_t timeline,
                                               uint64_t signal_value) {
    using namespace rookie::rhi;
    if (queue == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "queue is null");
        return RHI_ERR_INVALID_ARGUMENT;
    }
    rhi_device* device = handle_device_or_null(queue);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "queue is stale");
        return RHI_ERR_STALE_HANDLE;
    }
    std::lock_guard lock(device->mutex);
    return submit_batch_locked(device, queue, cmds, count, timeline, signal_value);
}

extern "C" uint32_t rhi_queue_get_last_submitted_frame_index(rhi_queue_t queue) {
    using namespace rookie::rhi;
    if (queue == nullptr) {
        return 0xFFFFFFFFu;
    }
    rhi_device* device = handle_device_or_null(queue);
    if (device == nullptr) {
        return 0xFFFFFFFFu;
    }
    std::lock_guard lock(device->mutex);
    QueueSlot* slot = nullptr;
    if (check_handle(queue, device->queues, &slot) != HandleCheck::kOk) {
        return 0xFFFFFFFFu;
    }
    return slot->last_frame_index.load(std::memory_order_relaxed);
}

extern "C" void rhi_cmd_wait_timeline(rhi_cmd_t cmd, rhi_timeline_t tl, uint64_t value) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = command_device(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        set_last_error(error);
        return;
    }
    if (tl == nullptr) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT, "timeline is null"));
        return;
    }
    if (handle_device_or_null(tl) != device) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_STALE_HANDLE, "timeline is stale"));
        return;
    }
    TimelineSlot* timeline_slot = nullptr;
    const HandleCheck tcheck = check_handle(tl, device->timelines, &timeline_slot);
    if (tcheck != HandleCheck::kOk) {
        record_command_error(
            device, slot,
            make_status(tcheck == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT
                                                      : RHI_ERR_STALE_HANDLE,
                        "timeline is invalid"));
        return;
    }
    slot->timeline_refs.push_back(tl);
    slot->impl->wait_timeline(timeline_slot->impl.get(), value);
}

extern "C" void rhi_cmd_signal_timeline(rhi_cmd_t cmd, rhi_timeline_t tl, uint64_t value) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = command_device(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        set_last_error(error);
        return;
    }
    if (tl == nullptr) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT, "timeline is null"));
        return;
    }
    if (handle_device_or_null(tl) != device) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_STALE_HANDLE, "timeline is stale"));
        return;
    }
    TimelineSlot* timeline_slot = nullptr;
    const HandleCheck tcheck = check_handle(tl, device->timelines, &timeline_slot);
    if (tcheck != HandleCheck::kOk) {
        record_command_error(
            device, slot,
            make_status(tcheck == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT
                                                      : RHI_ERR_STALE_HANDLE,
                        "timeline is invalid"));
        return;
    }
    slot->timeline_refs.push_back(tl);
    slot->impl->signal_timeline(timeline_slot->impl.get(), value);
}

extern "C" void rhi_cmd_barrier_enhanced(rhi_cmd_t cmd, const rhi_barrier_desc_t* barriers,
                                         uint32_t count) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = command_device(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        set_last_error(error);
        return;
    }
    if (count == 0) {
        return;
    }
    if (barriers == nullptr) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_INVALID_ARGUMENT, "barriers is null but count > 0"));
        return;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const rhi_barrier_desc_t& desc = barriers[i];
        if (desc.struct_size != sizeof(rhi_barrier_desc_t)) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_INVALID_ARGUMENT, "barrier struct_size mismatch"));
            return;
        }
        if (!valid_stage_mask(desc.before_stage_mask) ||
            !valid_stage_mask(desc.after_stage_mask)) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_INVALID_ARGUMENT, "barrier has unknown stage bits"));
            return;
        }
        if (!valid_access_mask(desc.before_access_mask) ||
            !valid_access_mask(desc.after_access_mask)) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_INVALID_ARGUMENT, "barrier has unknown access bits"));
            return;
        }
        if (!valid_layout(desc.layout)) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_INVALID_ARGUMENT, "barrier has unknown layout"));
            return;
        }
        BackendBarrierOp op{};
        op.before_stage = desc.before_stage_mask;
        op.before_access = desc.before_access_mask;
        op.after_stage = desc.after_stage_mask;
        op.after_access = desc.after_access_mask;
        op.new_layout = desc.layout;
        op.old_layout = RHI_LAYOUT_UNDEFINED;
        uint32_t src_family = 0xFFFFFFFFu;
        uint32_t dst_family = 0xFFFFFFFFu;
        if (!resolve_queue_family(device, desc.src_queue, &src_family) ||
            !resolve_queue_family(device, desc.dst_queue, &dst_family)) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_INVALID_ARGUMENT, "barrier references unknown queue id"));
            return;
        }
        op.src_queue_family = src_family;
        op.dst_queue_family = dst_family;
        if (desc.resource == nullptr) {
            if (desc.layout != RHI_LAYOUT_UNDEFINED) {
                record_command_error(
                    device, slot,
                    make_status(RHI_ERR_INVALID_ARGUMENT,
                                "global barrier must use RHI_LAYOUT_UNDEFINED"));
                return;
            }
            if (desc.src_queue != 0 || desc.dst_queue != 0) {
                record_command_error(
                    device, slot,
                    make_status(RHI_ERR_INVALID_ARGUMENT,
                                "global barrier must not set src_queue/dst_queue"));
                return;
            }
            op.resource_kind = RHI_RESOURCE_UNKNOWN;
            op.resource = nullptr;
            slot->impl->barrier(op);
            ++slot->barriers;
            continue;
        }
        if (handle_device_or_null(desc.resource) != device) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_STALE_HANDLE, "barrier resource is stale"));
            return;
        }
        ResourceSlot* resource = nullptr;
        const HandleCheck rcheck = check_handle(desc.resource, device->resources, &resource);
        if (rcheck != HandleCheck::kOk) {
            record_command_error(
                device, slot,
                make_status(rcheck == HandleCheck::kNull ? RHI_ERR_INVALID_ARGUMENT
                                                         : RHI_ERR_STALE_HANDLE,
                            "barrier resource is invalid"));
            return;
        }
        if (resource->is_sampler) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_INVALID_ARGUMENT, "sampler cannot be used in a barrier"));
            return;
        }
        if (resource->is_buffer && desc.layout != RHI_LAYOUT_UNDEFINED) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_INVALID_ARGUMENT,
                            "buffer barrier must use RHI_LAYOUT_UNDEFINED"));
            return;
        }
        const uint32_t old_layout =
            resource->is_texture ? resource->layout : static_cast<uint32_t>(RHI_LAYOUT_UNDEFINED);
        op.old_layout = old_layout;
        op.new_layout =
            resource->is_texture ? desc.layout : static_cast<uint32_t>(RHI_LAYOUT_UNDEFINED);
        op.resource_kind = resource->kind;
        op.resource = resource->impl.get();
        if (resource->is_texture) {
            resource->layout = desc.layout;
            if (resource->plane_group != 0u) {
                for (ResourceSlot& group_member : device->resources) {
                    if (group_member.live && group_member.is_texture &&
                        group_member.plane_group == resource->plane_group) {
                        group_member.layout = desc.layout;
                    }
                }
            }
        }
        slot->impl->barrier(op);
        ++slot->barriers;
    }
}

extern "C" void rhi_cmd_set_bindless_indices(rhi_cmd_t cmd,
                                             const rhi_bindless_dispatch_desc_t* desc) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = command_device(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        set_last_error(error);
        return;
    }
    if (desc == nullptr || desc->struct_size != sizeof(rhi_bindless_dispatch_desc_t)) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_INVALID_ARGUMENT,
                        "bindless dispatch desc is null or struct_size mismatch"));
        return;
    }
    if (desc->index_buffer == nullptr) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_INVALID_ARGUMENT, "bindless index_buffer is null"));
        return;
    }
    if (handle_device_or_null(desc->index_buffer) != device) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_STALE_HANDLE, "bindless index_buffer is stale"));
        return;
    }
    ResourceSlot* buffer = nullptr;
    const HandleCheck check =
        check_handle(desc->index_buffer, device->resources, &buffer);
    if (check != HandleCheck::kOk || !buffer->is_buffer) {
        record_command_error(
            device, slot,
            make_status(check == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                      : RHI_ERR_INVALID_ARGUMENT,
                        "bindless index_buffer must be a live buffer"));
        return;
    }
    if ((desc->index_offset & 7u) != 0u) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_INVALID_ARGUMENT, "bindless index_offset must be 8-byte aligned"));
        return;
    }
    if (desc->index_offset > buffer->size_bytes) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_INVALID_ARGUMENT, "bindless index_offset is out of bounds"));
        return;
    }
    if (desc->root_constant_offset != RHI_BINDLESS_NO_ROOT_CONSTANT &&
        (desc->root_constant_offset & 3u) != 0u) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_INVALID_ARGUMENT,
                        "bindless root_constant_offset must be 4-byte aligned"));
        return;
    }
    slot->impl->set_bindless_indices(buffer->impl.get(), desc->index_offset,
                                     desc->root_constant_offset);
    ++slot->bindless_binds;
}

extern "C" void rhi_cmd_bind_texture(rhi_cmd_t cmd, uint32_t slot_index, rhi_resource_t res) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = command_device(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        set_last_error(error);
        return;
    }
    if (res == nullptr || handle_device_or_null(res) != device) {
        record_command_error(
            device, slot,
            make_status(res == nullptr ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE,
                        "bind_texture resource is invalid"));
        return;
    }
    ResourceSlot* resource = nullptr;
    const HandleCheck check = check_handle(res, device->resources, &resource);
    if (check != HandleCheck::kOk || !resource->is_texture) {
        record_command_error(
            device, slot,
            make_status(check == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                      : RHI_ERR_INVALID_ARGUMENT,
                        "bind_texture resource must be a live texture"));
        return;
    }
    if (slot_index >= RHI_BINDING_UAV_BASE + RHI_BINDING_SLOTS_PER_CLASS) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "bind_texture slot is out of range"));
        return;
    }
    slot->impl->bind_texture(slot_index, resource->impl.get());
    ++slot->bindless_binds;
}

extern "C" void rhi_cmd_bind_sampler(rhi_cmd_t cmd, uint32_t slot_index, rhi_resource_t sampler) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = command_device(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        set_last_error(error);
        return;
    }
    if (sampler == nullptr || handle_device_or_null(sampler) != device) {
        record_command_error(
            device, slot,
            make_status(sampler == nullptr ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE,
                        "bind_sampler resource is invalid"));
        return;
    }
    ResourceSlot* resource = nullptr;
    const HandleCheck check = check_handle(sampler, device->resources, &resource);
    if (check != HandleCheck::kOk || !resource->is_sampler) {
        record_command_error(
            device, slot,
            make_status(check == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                      : RHI_ERR_INVALID_ARGUMENT,
                        "bind_sampler resource must be a live sampler"));
        return;
    }
    if (slot_index >= RHI_BINDING_SLOTS_PER_CLASS) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "bind_sampler slot is out of range"));
        return;
    }
    slot->impl->bind_sampler(slot_index, resource->impl.get());
    ++slot->bindless_binds;
}

extern "C" void rhi_cmd_bind_buffer(rhi_cmd_t cmd, uint32_t slot_index, rhi_resource_t res) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = command_device(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        set_last_error(error);
        return;
    }
    if (res == nullptr || handle_device_or_null(res) != device) {
        record_command_error(
            device, slot,
            make_status(res == nullptr ? RHI_ERR_INVALID_ARGUMENT : RHI_ERR_STALE_HANDLE,
                        "bind_buffer resource is invalid"));
        return;
    }
    ResourceSlot* resource = nullptr;
    const HandleCheck check = check_handle(res, device->resources, &resource);
    if (check != HandleCheck::kOk || !resource->is_buffer) {
        record_command_error(
            device, slot,
            make_status(check == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                      : RHI_ERR_INVALID_ARGUMENT,
                        "bind_buffer resource must be a live buffer"));
        return;
    }
    if (slot_index >= RHI_BINDING_UAV_BASE + RHI_BINDING_SLOTS_PER_CLASS) {
        record_command_error(device, slot,
                             make_status(RHI_ERR_INVALID_ARGUMENT,
                                         "bind_buffer slot is out of range"));
        return;
    }
    slot->impl->bind_buffer(slot_index, resource->impl.get());
    ++slot->bindless_binds;
}

extern "C" void rhi_cmd_execute_indirect(rhi_cmd_t cmd, rhi_resource_t commands_buffer,
                                         uint64_t commands_offset, rhi_resource_t count_buffer,
                                         uint64_t count_offset, uint32_t max_count,
                                         uint32_t command_type) {
    using namespace rookie::rhi;
    if (cmd == nullptr) {
        set_last_error(RHI_ERR_INVALID_ARGUMENT, "command list is null");
        return;
    }
    rhi_device* device = command_device(cmd);
    if (device == nullptr) {
        set_last_error(RHI_ERR_STALE_HANDLE, "command list is stale");
        return;
    }
    std::lock_guard lock(device->mutex);
    rookie::base::Status error;
    CommandSlot* slot = require_recording(device, cmd, &error);
    if (slot == nullptr) {
        set_last_error(error);
        return;
    }
    if (max_count == 0) {
        return;
    }
    if (command_type != RHI_INDIRECT_COMMAND_DRAW &&
        command_type != RHI_INDIRECT_COMMAND_DISPATCH) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_INVALID_ARGUMENT, "unknown indirect command_type"));
        return;
    }
    if (command_type == RHI_INDIRECT_COMMAND_DISPATCH) {
        if (slot->in_render) {
            record_command_error(device, slot,
                                 make_status(RHI_ERR_VALIDATION,
                                             "indirect dispatch cannot be recorded inside a render "
                                             "pass"));
            return;
        }
        if (slot->bound_pipeline == nullptr) {
            record_command_error(device, slot,
                                 make_status(RHI_ERR_VALIDATION,
                                             "indirect dispatch requires a bound compute pipeline"));
            return;
        }
        PipelineSlot* pipeline_slot = nullptr;
        if (check_handle(slot->bound_pipeline, device->pipelines, &pipeline_slot) !=
                HandleCheck::kOk ||
            !pipeline_slot->is_compute) {
            record_command_error(device, slot,
                                 make_status(RHI_ERR_VALIDATION,
                                             "indirect dispatch requires a bound compute pipeline"));
            return;
        }
        if (count_buffer != nullptr) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_UNSUPPORTED,
                            "indirect dispatch count_buffer is not supported"));
            return;
        }
    }
    const uint32_t required_cap =
        command_type == RHI_INDIRECT_COMMAND_DRAW ? RHI_INDIRECT_DRAW : RHI_INDIRECT_DISPATCH;
    if ((device->caps.indirect & required_cap) == 0u) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_UNSUPPORTED, "indirect command type unsupported by device"));
        return;
    }
    const bool use_d3d_layout = (device->caps.indirect & RHI_INDIRECT_LAYOUT_D3D12) != 0u;
    const uint64_t stride =
        command_type == RHI_INDIRECT_COMMAND_DRAW
            ? (use_d3d_layout ? sizeof(rhi_indirect_draw_d3d12_t) : sizeof(rhi_indirect_draw_vk_t))
            : sizeof(rhi_indirect_dispatch_vk_t);
    if (commands_buffer == nullptr) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_INVALID_ARGUMENT, "indirect commands_buffer is null"));
        return;
    }
    if (handle_device_or_null(commands_buffer) != device) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_STALE_HANDLE, "indirect commands_buffer is stale"));
        return;
    }
    ResourceSlot* commands = nullptr;
    const HandleCheck cmd_check = check_handle(commands_buffer, device->resources, &commands);
    if (cmd_check != HandleCheck::kOk || !commands->is_buffer) {
        record_command_error(
            device, slot,
            make_status(cmd_check == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                          : RHI_ERR_INVALID_ARGUMENT,
                        "indirect commands_buffer must be a live buffer"));
        return;
    }
    if (validation_enabled(device) && (commands->usage & RHI_USAGE_INDIRECT) == 0u) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_VALIDATION,
                        "indirect commands_buffer was not created with RHI_USAGE_INDIRECT"));
        return;
    }
    if ((commands_offset & 3u) != 0u) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_INVALID_ARGUMENT, "commands_offset must be 4-byte aligned"));
        return;
    }
    if (commands_offset > commands->size_bytes ||
        static_cast<uint64_t>(max_count) > (commands->size_bytes - commands_offset) / stride) {
        record_command_error(
            device, slot,
            make_status(RHI_ERR_INVALID_ARGUMENT, "indirect commands range is out of bounds"));
        return;
    }
    ResourceSlot* count = nullptr;
    if (count_buffer != nullptr) {
        if (handle_device_or_null(count_buffer) != device) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_STALE_HANDLE, "indirect count_buffer is stale"));
            return;
        }
        const HandleCheck count_check = check_handle(count_buffer, device->resources, &count);
        if (count_check != HandleCheck::kOk || !count->is_buffer) {
            record_command_error(
                device, slot,
                make_status(count_check == HandleCheck::kStale ? RHI_ERR_STALE_HANDLE
                                                                : RHI_ERR_INVALID_ARGUMENT,
                            "indirect count_buffer must be a live buffer"));
            return;
        }
        if ((device->caps.indirect & RHI_INDIRECT_COUNT_NATIVE) == 0u) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_UNSUPPORTED,
                            "indirect count_buffer requires RHI_INDIRECT_COUNT_NATIVE"));
            return;
        }
        if (validation_enabled(device) &&
            (count->usage & (RHI_USAGE_STORAGE | RHI_USAGE_INDIRECT)) !=
                (RHI_USAGE_STORAGE | RHI_USAGE_INDIRECT)) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_VALIDATION,
                            "indirect count_buffer must have STORAGE | INDIRECT usage"));
            return;
        }
        if ((count_offset & 3u) != 0u || count_offset > count->size_bytes ||
            count->size_bytes - count_offset < 4u) {
            record_command_error(
                device, slot,
                make_status(RHI_ERR_INVALID_ARGUMENT, "indirect count_offset is out of bounds"));
            return;
        }
    }
    const rookie::base::Status indirect_status =
        slot->impl->execute_indirect(commands->impl.get(), commands_offset,
                                     count != nullptr ? count->impl.get() : nullptr,
                                     count_offset, max_count, command_type);
    if (!indirect_status.ok()) {
        record_command_error(device, slot, indirect_status);
        return;
    }
    if (command_type == RHI_INDIRECT_COMMAND_DRAW) {
        slot->draw_calls += max_count;
    } else {
        slot->dispatches += max_count;
    }
}
