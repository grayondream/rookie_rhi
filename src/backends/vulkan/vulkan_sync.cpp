#include "backends/vulkan/vulkan_internal.h"

#include <algorithm>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

#include "rhi_status_bridge.h"

namespace rookie::rhi::vk {
namespace {

base::Status vk_error(const char* call, VkResult result) {
    if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY || result == VK_ERROR_OUT_OF_HOST_MEMORY) {
        return make_status(RHI_ERR_OUT_OF_MEMORY,
                           std::string("vulkan: ") + call + " failed (VkResult " +
                               std::to_string(result) + ")");
    }
    if (result == VK_ERROR_DEVICE_LOST) {
        return make_status(RHI_ERR_DEVICE_LOST,
                           std::string("vulkan: ") + call + " failed (VkResult " +
                               std::to_string(result) + ")");
    }
    return make_status(RHI_ERR_BACKEND, std::string("vulkan: ") + call + " failed (VkResult " +
                                             std::to_string(result) + ")");
}

void add_semaphore_value(std::vector<std::pair<VkSemaphore, uint64_t>>& list, VkSemaphore semaphore,
                         uint64_t value) {
    for (auto& item : list) {
        if (item.first == semaphore) {
            item.second = std::max(item.second, value);
            return;
        }
    }
    list.emplace_back(semaphore, value);
}

}  // namespace

VulkanTimeline::VulkanTimeline(VulkanDevice* device, VkSemaphore semaphore, bool owns_semaphore)
    : device_(device), semaphore_(semaphore), owns_semaphore_(owns_semaphore) {}

VulkanTimeline::~VulkanTimeline() {
    if (owns_semaphore_ && semaphore_ != VK_NULL_HANDLE && device_ != nullptr) {
        vkDestroySemaphore(device_->vk_device(), semaphore_, nullptr);
    }
}

uint64_t VulkanTimeline::value() const {
    uint64_t result = 0;
    if (device_ != nullptr && semaphore_ != VK_NULL_HANDLE) {
        vkGetSemaphoreCounterValue(device_->vk_device(), semaphore_, &result);
    }
    return result;
}

base::Status VulkanTimeline::signal_cpu(uint64_t value) {
    if (device_ == nullptr || semaphore_ == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: timeline is not initialized");
    }
    if (value <= this->value()) {
        return base::Status::success();
    }
    VkSemaphoreSignalInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO;
    info.semaphore = semaphore_;
    info.value = value;
    const VkResult result = vkSignalSemaphore(device_->vk_device(), &info);
    if (result != VK_SUCCESS) {
        return vk_error("vkSignalSemaphore", result);
    }
    return base::Status::success();
}

base::Status VulkanTimeline::wait_cpu(uint64_t value, uint64_t timeout_ns) {
    if (device_ == nullptr || semaphore_ == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: timeline is not initialized");
    }
    if (this->value() >= value) {
        return base::Status::success();
    }
    VkSemaphoreWaitInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
    info.semaphoreCount = 1;
    info.pSemaphores = &semaphore_;
    info.pValues = &value;
    const uint64_t timeout = timeout_ns == std::numeric_limits<uint64_t>::max()
                                 ? std::numeric_limits<uint64_t>::max()
                                 : timeout_ns;
    const VkResult result = vkWaitSemaphores(device_->vk_device(), &info, timeout);
    if (result == VK_TIMEOUT) {
        return make_status(RHI_ERR_TIMEOUT, "vulkan: timeline wait timed out");
    }
    if (result != VK_SUCCESS) {
        return vk_error("vkWaitSemaphores", result);
    }
    return base::Status::success();
}

base::Status VulkanTimeline::export_external(uint32_t handle_type,
                                             rhi_external_timeline_desc_t* out) {
#if defined(__unix__) || defined(__APPLE__)
    if (device_ == nullptr || semaphore_ == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: timeline is not initialized");
    }
    if (handle_type != RHI_TIMELINE_HANDLE_VULKAN_SEMAPHORE_FD ||
        !device_->external_semaphore_fd() || !device_->external_semaphore_export() ||
        device_->get_semaphore_fd() == nullptr) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           "vulkan: external semaphore export unsupported");
    }
    VkSemaphoreGetFdInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR;
    info.semaphore = semaphore_;
    info.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
    int fd = -1;
    const VkResult result = device_->get_semaphore_fd()(device_->vk_device(), &info, &fd);
    if (result != VK_SUCCESS) {
        return vk_error("vkGetSemaphoreFdKHR", result);
    }
    out->struct_size = sizeof(rhi_external_timeline_desc_t);
    out->handle_type = handle_type;
    out->native_handle = reinterpret_cast<void*>(static_cast<intptr_t>(fd));
    out->initial_value = this->value();
    return base::Status::success();
#else
    (void)handle_type;
    (void)out;
    return make_status(RHI_ERR_UNSUPPORTED, "vulkan: external semaphore export unsupported");
#endif
}

base::Result<std::unique_ptr<BackendTimeline>> VulkanDevice::create_timeline(
    uint64_t initial_value) {
    VkSemaphoreTypeCreateInfo type_info{};
    type_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
    type_info.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    type_info.initialValue = initial_value;
    VkExportSemaphoreCreateInfo export_info{};
    export_info.sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO;
    export_info.handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
    if (external_semaphore_fd_ && external_semaphore_export_) {
        type_info.pNext = &export_info;
    }
    VkSemaphoreCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    info.pNext = &type_info;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    const VkResult result = vkCreateSemaphore(device_, &info, nullptr, &semaphore);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateSemaphore(timeline)", result);
    }
    std::unique_ptr<BackendTimeline> out =
        std::make_unique<VulkanTimeline>(this, semaphore, true);
    return out;
}

base::Result<std::unique_ptr<BackendTimeline>> VulkanDevice::import_timeline(
    const rhi_external_timeline_desc_t& desc) {
#if defined(__unix__) || defined(__APPLE__)
    if (desc.handle_type != RHI_TIMELINE_HANDLE_VULKAN_SEMAPHORE_FD ||
        !external_semaphore_fd_ || import_semaphore_fd_ == nullptr) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           "vulkan: external timeline import unsupported");
    }
    const int fd = static_cast<int>(reinterpret_cast<intptr_t>(desc.native_handle));
    if (fd < 0) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: invalid semaphore fd");
    }
    const int dup_fd = dup(fd);
    if (dup_fd < 0) {
        return make_status(RHI_ERR_BACKEND, "vulkan: dup(semaphore fd) failed");
    }
    VkSemaphoreTypeCreateInfo type_info{};
    type_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
    type_info.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    type_info.initialValue = desc.initial_value;
    VkExportSemaphoreCreateInfo export_info{};
    export_info.sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO;
    export_info.handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
    if (external_semaphore_export_) {
        type_info.pNext = &export_info;
    }
    VkSemaphoreCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    info.pNext = &type_info;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    VkResult result = vkCreateSemaphore(device_, &info, nullptr, &semaphore);
    if (result != VK_SUCCESS) {
        close(dup_fd);
        return vk_error("vkCreateSemaphore(timeline import)", result);
    }
    VkImportSemaphoreFdInfoKHR import{};
    import.sType = VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR;
    import.semaphore = semaphore;
    import.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
    import.fd = dup_fd;
    result = import_semaphore_fd_(device_, &import);
    if (result != VK_SUCCESS) {
        vkDestroySemaphore(device_, semaphore, nullptr);
        close(dup_fd);
        return vk_error("vkImportSemaphoreFdKHR", result);
    }
    std::unique_ptr<BackendTimeline> out =
        std::make_unique<VulkanTimeline>(this, semaphore, true);
    return out;
#else
    (void)desc;
    return make_status(RHI_ERR_UNSUPPORTED, "vulkan: external timeline import unsupported");
#endif
}

VulkanQueue::VulkanQueue(VulkanDevice* device, VkQueue queue, uint32_t family_index)
    : device_(device), queue_(queue), family_index_(family_index) {}

VulkanQueue::~VulkanQueue() {
    wait_idle();
}

base::Status VulkanQueue::submit(const std::vector<BackendCommandList*>& cmds,
                                 BackendTimeline* timeline, uint64_t signal_value) {
    std::vector<VkCommandBuffer> command_buffers;
    command_buffers.reserve(cmds.size());
    std::vector<std::pair<VkSemaphore, uint64_t>> wait_list;
    std::vector<std::pair<VkSemaphore, uint64_t>> signal_list;
    for (BackendCommandList* base_cmd : cmds) {
        auto* cmd = dynamic_cast<VulkanCommandList*>(base_cmd);
        if (cmd == nullptr || cmd->vk_cmd() == VK_NULL_HANDLE) {
            return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: invalid command list");
        }
        command_buffers.push_back(cmd->vk_cmd());
        for (const auto& wait : cmd->waits_) {
            add_semaphore_value(wait_list, wait.timeline->vk_semaphore(), wait.value);
        }
        for (const auto& signal : cmd->signals_) {
            add_semaphore_value(signal_list, signal.timeline->vk_semaphore(), signal.value);
        }
    }
    if (timeline != nullptr) {
        auto* vk_timeline = dynamic_cast<VulkanTimeline*>(timeline);
        if (vk_timeline == nullptr) {
            return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: invalid timeline");
        }
        add_semaphore_value(signal_list, vk_timeline->vk_semaphore(), signal_value);
    }

    std::vector<VkSemaphore> wait_semaphores;
    std::vector<uint64_t> wait_values;
    for (const auto& item : wait_list) {
        wait_semaphores.push_back(item.first);
        wait_values.push_back(item.second);
    }
    std::vector<VkSemaphore> signal_semaphores;
    std::vector<uint64_t> signal_values;
    for (const auto& item : signal_list) {
        signal_semaphores.push_back(item.first);
        signal_values.push_back(item.second);
    }

    VkTimelineSemaphoreSubmitInfo timeline_info{};
    timeline_info.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
    timeline_info.waitSemaphoreValueCount = static_cast<uint32_t>(wait_values.size());
    timeline_info.pWaitSemaphoreValues = wait_values.empty() ? nullptr : wait_values.data();
    timeline_info.signalSemaphoreValueCount = static_cast<uint32_t>(signal_values.size());
    timeline_info.pSignalSemaphoreValues = signal_values.empty() ? nullptr : signal_values.data();

    VkSubmitInfo submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit_info.pNext = &timeline_info;
    submit_info.waitSemaphoreCount = static_cast<uint32_t>(wait_semaphores.size());
    submit_info.pWaitSemaphores = wait_semaphores.empty() ? nullptr : wait_semaphores.data();
    submit_info.pWaitDstStageMask = nullptr;
    submit_info.commandBufferCount = static_cast<uint32_t>(command_buffers.size());
    submit_info.pCommandBuffers = command_buffers.data();
    submit_info.signalSemaphoreCount = static_cast<uint32_t>(signal_semaphores.size());
    submit_info.pSignalSemaphores =
        signal_semaphores.empty() ? nullptr : signal_semaphores.data();
    // pWaitDstStageMask is required if waitSemaphoreCount > 0; use a static mask.
    std::vector<VkPipelineStageFlags> wait_stages(wait_semaphores.size(),
                                                  VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT);
    if (!wait_stages.empty()) {
        submit_info.pWaitDstStageMask = wait_stages.data();
    }

    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence = VK_NULL_HANDLE;
    VkResult result = vkCreateFence(device_->vk_device(), &fence_info, nullptr, &fence);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateFence", result);
    }

    {
        std::lock_guard lock(mutex_);
        result = vkQueueSubmit(queue_, 1, &submit_info, fence);
        if (result != VK_SUCCESS) {
            vkDestroyFence(device_->vk_device(), fence, nullptr);
            return vk_error("vkQueueSubmit", result);
        }
        submissions_.push_back({fence});
    }
    return base::Status::success();
}

bool VulkanQueue::is_idle() const {
    std::lock_guard lock(mutex_);
    auto it = submissions_.begin();
    while (it != submissions_.end()) {
        const VkResult result = vkGetFenceStatus(device_->vk_device(), it->fence);
        if (result == VK_SUCCESS) {
            vkDestroyFence(device_->vk_device(), it->fence, nullptr);
            it = submissions_.erase(it);
        } else {
            ++it;
        }
    }
    return submissions_.empty();
}

void VulkanQueue::poll_completed() {
    (void)is_idle();
}

void VulkanQueue::wait_idle() {
    std::lock_guard lock(mutex_);
    if (!submissions_.empty()) {
        std::vector<VkFence> fences;
        fences.reserve(submissions_.size());
        for (const Submission& submission : submissions_) {
            fences.push_back(submission.fence);
        }
        vkWaitForFences(device_->vk_device(), static_cast<uint32_t>(fences.size()), fences.data(),
                        VK_TRUE, std::numeric_limits<uint64_t>::max());
        for (VkFence fence : fences) {
            vkDestroyFence(device_->vk_device(), fence, nullptr);
        }
        submissions_.clear();
    }
    if (queue_ != VK_NULL_HANDLE) {
        vkQueueWaitIdle(queue_);
    }
}

}  // namespace rookie::rhi::vk
