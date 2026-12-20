#include "backends/vulkan/vulkan_internal.h"

#include <cstring>

#include "rhi_status_bridge.h"

namespace rookie::rhi::vk {

VulkanQueryPool::VulkanQueryPool(VulkanDevice* device, uint32_t capacity)
    : device_(device), capacity_(capacity) {
    VkQueryPoolCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = capacity;
    const VkResult result = vkCreateQueryPool(device_->vk_device(), &info, nullptr, &pool_);
    if (result != VK_SUCCESS) {
        pool_ = VK_NULL_HANDLE;
    }
}

VulkanQueryPool::~VulkanQueryPool() {
    if (pool_ != VK_NULL_HANDLE && device_ != nullptr) {
        vkDestroyQueryPool(device_->vk_device(), pool_, nullptr);
    }
}

void VulkanQueryPool::reset_segment(uint32_t base, uint32_t count) {
    if (device_ == nullptr || pool_ == VK_NULL_HANDLE || !device_->host_query_reset()) {
        return;
    }
    if (base >= capacity_) {
        return;
    }
    const uint32_t clamped = std::min(count, capacity_ - base);
    if (clamped > 0) {
        vkResetQueryPool(device_->vk_device(), pool_, base, clamped);
    }
}

BackendTimestampResult VulkanQueryPool::resolve(uint32_t start, uint32_t count) {
    BackendTimestampResult result;
    result.values.assign(count, 0);
    result.available.assign(count, 0);
    if (device_ == nullptr || pool_ == VK_NULL_HANDLE) {
        return result;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t index = start + i;
        if (index >= capacity_) {
            break;
        }
        uint64_t raw[2] = {0, 0};
        const VkResult status = vkGetQueryPoolResults(
            device_->vk_device(), pool_, index, 1, sizeof(raw), raw, sizeof(raw),
            VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        if (status == VK_SUCCESS) {
            if (raw[1] != 0) {
                result.values[i] = raw[0];
                result.available[i] = 1;
            }
        } else if (status == VK_NOT_READY) {
            result.values[i] = 0;
            result.available[i] = 0;
        } else {
            result.values[i] = 0;
            result.available[i] = 0;
        }
    }
    return result;
}

}  // namespace rookie::rhi::vk
