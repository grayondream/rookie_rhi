#include "backends/gl/gl_internal.h"

#include <chrono>
#include <limits>
#include <string>
#include <vector>

#include "rhi_status_bridge.h"

namespace rookie::rhi::gl {

GlTimeline::GlTimeline(uint64_t initial_value) : value_(initial_value) {}

uint64_t GlTimeline::value() const {
    std::lock_guard lock(mutex_);
    return value_;
}

base::Status GlTimeline::signal_cpu(uint64_t value) {
    {
        std::lock_guard lock(mutex_);
        if (value <= value_) {
            return base::Status::success();
        }
        value_ = value;
    }
    cv_.notify_all();
    return base::Status::success();
}

base::Status GlTimeline::wait_cpu(uint64_t value, uint64_t timeout_ns) {
    std::unique_lock lock(mutex_);
    const auto ready = [&] { return value_ >= value; };
    if (ready()) {
        return base::Status::success();
    }
    if (timeout_ns == std::numeric_limits<uint64_t>::max()) {
        cv_.wait(lock, ready);
        return base::Status::success();
    }
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::nanoseconds(timeout_ns);
    if (!cv_.wait_until(lock, deadline, ready)) {
        return make_status(RHI_ERR_TIMEOUT, "gl: timeline wait timed out");
    }
    return base::Status::success();
}

base::Status GlTimeline::export_external(uint32_t /*handle_type*/,
                                         rhi_external_timeline_desc_t* /*out*/) {
    return make_status(RHI_ERR_UNSUPPORTED, "gl: external timeline export unsupported");
}

GlQueue::GlQueue(GlDevice* device) : device_(device) {}

GlQueue::~GlQueue() {
    wait_idle();
}

void GlQueue::wait_idle() {
    if (device_ != nullptr) {
        device_->wait_idle();
    }
}

base::Status GlQueue::submit(const std::vector<BackendCommandList*>& cmds,
                             BackendTimeline* timeline, uint64_t signal_value) {
    if (device_ == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "gl: queue has no device");
    }
    std::vector<GlCommandList*> lists;
    lists.reserve(cmds.size());
    for (BackendCommandList* base : cmds) {
        auto* list = dynamic_cast<GlCommandList*>(base);
        if (list == nullptr) {
            return make_status(RHI_ERR_INVALID_ARGUMENT, "gl: invalid command list");
        }
        if (list->recording_) {
            return make_status(RHI_ERR_INVALID_ARGUMENT,
                               "gl: command list must be ended before submit");
        }
        for (const GlCommandList::Wait& wait : list->waits_) {
            if (wait.timeline == nullptr) {
                continue;
            }
            if (wait.timeline->value() < wait.value) {
                return make_status(
                    RHI_ERR_NOT_READY,
                    "gl: command timeline wait is not satisfied at synchronous submit");
            }
        }
        lists.push_back(list);
    }
    GlTimeline* submit_timeline = nullptr;
    if (timeline != nullptr) {
        submit_timeline = dynamic_cast<GlTimeline*>(timeline);
        if (submit_timeline == nullptr) {
            return make_status(RHI_ERR_INVALID_ARGUMENT, "gl: invalid timeline");
        }
    }

    GlContextScope scope(&device_->context());
    if (!scope.ok()) {
        return make_status(RHI_ERR_BACKEND, "gl: failed to make context current");
    }
    while (glGetError() != GL_NO_ERROR) {
    }
    for (GlCommandList* list : lists) {
        const base::Status status = replay_gl_command_list(device_, list);
        if (!status.ok()) {
            return status;
        }
    }
    glFinish();
    const GLenum error = glGetError();
    if (error != GL_NO_ERROR) {
        return make_status(RHI_ERR_BACKEND,
                           std::string("gl: queue submit failed (") + gl_error_name(error) + ")");
    }
    for (GlCommandList* list : lists) {
        for (const GlCommandList::Signal& signal : list->signals_) {
            if (signal.timeline != nullptr) {
                const base::Status status = signal.timeline->signal_cpu(signal.value);
                if (!status.ok()) {
                    return status;
                }
            }
        }
    }
    if (submit_timeline != nullptr) {
        const base::Status status = submit_timeline->signal_cpu(signal_value);
        if (!status.ok()) {
            return status;
        }
    }
    return base::Status::success();
}

}  // namespace rookie::rhi::gl
