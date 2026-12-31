#include "backends/vulkan/vulkan_internal.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "backends/backend_factory.h"
#include "rhi_status_bridge.h"

namespace rookie::rhi::vk {
namespace {

std::string vk_call_error(const char* call, VkResult result) {
    return std::string("vulkan: ") + call + " failed (VkResult " + std::to_string(result) + ")";
}

base::Status vk_error(const char* call, VkResult result) {
    if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY || result == VK_ERROR_OUT_OF_HOST_MEMORY) {
        return make_status(RHI_ERR_OUT_OF_MEMORY, vk_call_error(call, result));
    }
    if (result == VK_ERROR_DEVICE_LOST) {
        return make_status(RHI_ERR_DEVICE_LOST, vk_call_error(call, result));
    }
    return make_status(RHI_ERR_BACKEND, vk_call_error(call, result));
}

bool has_instance_extension(const char* name) {
    uint32_t count = 0;
    if (vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr) != VK_SUCCESS) {
        return false;
    }
    std::vector<VkExtensionProperties> props(count);
    if (count > 0 &&
        vkEnumerateInstanceExtensionProperties(nullptr, &count, props.data()) != VK_SUCCESS) {
        return false;
    }
    for (const VkExtensionProperties& prop : props) {
        if (std::strcmp(prop.extensionName, name) == 0) {
            return true;
        }
    }
    return false;
}

std::vector<VkExtensionProperties> device_extensions(VkPhysicalDevice physical) {
    uint32_t count = 0;
    if (vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr) != VK_SUCCESS) {
        return {};
    }
    std::vector<VkExtensionProperties> props(count);
    if (count > 0 && vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, props.data()) !=
                         VK_SUCCESS) {
        return {};
    }
    return props;
}

bool has_extension(const std::vector<VkExtensionProperties>& props, const char* name) {
    for (const VkExtensionProperties& prop : props) {
        if (std::strcmp(prop.extensionName, name) == 0) {
            return true;
        }
    }
    return false;
}

VkFilter to_vk_filter(uint32_t filter) {
    switch (filter) {
        case RHI_FILTER_NEAREST:
            return VK_FILTER_NEAREST;
        case RHI_FILTER_LINEAR:
        case RHI_FILTER_LINEAR_MIPMAP_NEAREST:
        case RHI_FILTER_LINEAR_MIPMAP_LINEAR:
            return VK_FILTER_LINEAR;
        default:
            return VK_FILTER_NEAREST;
    }
}

VkSamplerMipmapMode to_vk_mipmap(uint32_t filter) {
    if (filter == RHI_FILTER_LINEAR_MIPMAP_NEAREST) {
        return VK_SAMPLER_MIPMAP_MODE_NEAREST;
    }
    return VK_SAMPLER_MIPMAP_MODE_LINEAR;
}

VkSamplerAddressMode to_vk_address(uint32_t mode) {
    switch (mode) {
        case RHI_ADDRESS_REPEAT:
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case RHI_ADDRESS_MIRRORED_REPEAT:
            return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case RHI_ADDRESS_CLAMP_TO_EDGE:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case RHI_ADDRESS_CLAMP_TO_BORDER:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        case RHI_ADDRESS_MIRROR_CLAMP_TO_EDGE:
            return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
        default:
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}

}  // namespace

VulkanDevice::~VulkanDevice() {
    destroy_partial();
}

void VulkanDevice::destroy_partial() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        destroy_bindless_resources();
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }
    if (instance_ != VK_NULL_HANDLE) {
        vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }
}

base::Status VulkanDevice::init(const rhi_device_desc_t& desc) {
    VkApplicationInfo app_info{};
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = desc.app_name != nullptr ? desc.app_name : "rookie_rhi";
    app_info.applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    app_info.pEngineName = "rookie_rhi";
    app_info.engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    app_info.apiVersion = VK_API_VERSION_1_3;

    std::vector<const char*> instance_extensions;
    if (has_instance_extension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
        instance_extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        debug_utils_enabled_ = true;
    }

    VkInstanceCreateInfo instance_info{};
    instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instance_info.pApplicationInfo = &app_info;
    instance_info.enabledExtensionCount = static_cast<uint32_t>(instance_extensions.size());
    instance_info.ppEnabledExtensionNames =
        instance_extensions.empty() ? nullptr : instance_extensions.data();
    VkResult result = vkCreateInstance(&instance_info, nullptr, &instance_);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateInstance", result);
    }

    uint32_t device_count = 0;
    result = vkEnumeratePhysicalDevices(instance_, &device_count, nullptr);
    if (result != VK_SUCCESS) {
        return vk_error("vkEnumeratePhysicalDevices", result);
    }
    if (device_count == 0) {
        return make_status(RHI_ERR_BACKEND, "vulkan: no physical device found");
    }
    if (desc.adapter_index >= device_count) {
        return base::Status::error(base::ErrorCode::kInvalidArgument,
                                   "vulkan: adapter_index out of range");
    }
    std::vector<VkPhysicalDevice> devices(device_count);
    result = vkEnumeratePhysicalDevices(instance_, &device_count, devices.data());
    if (result != VK_SUCCESS) {
        return vk_error("vkEnumeratePhysicalDevices", result);
    }
    physical_ = devices[desc.adapter_index];

    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physical_, &properties);
    api_version_ = properties.apiVersion;
    if (api_version_ < VK_API_VERSION_1_3) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           "vulkan: device does not support Vulkan 1.3 (needs sync2/timeline)");
    }
    name_ = properties.deviceName;
    device_info_.vendor_id = properties.vendorID;
    device_info_.device_id = properties.deviceID;
    device_info_.api_version = properties.apiVersion;
    device_info_.driver_version = properties.driverVersion;
    VkPhysicalDeviceDriverProperties driver_properties{};
    driver_properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
    VkPhysicalDeviceProperties2 properties2{};
    properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties2.pNext = &driver_properties;
    vkGetPhysicalDeviceProperties2(physical_, &properties2);
    device_info_.driver_name = driver_properties.driverName[0] != '\0'
                                   ? driver_properties.driverName
                                   : "vulkan";
    device_info_.driver_info = driver_properties.driverInfo[0] != '\0'
                                   ? driver_properties.driverInfo
                                   : std::to_string(properties.driverVersion);

    // Queue families.
    uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &family_count, families.data());
    graphics_family_ = 0;
    bool found_graphics = false;
    for (uint32_t i = 0; i < family_count; ++i) {
        const VkQueueFlags flags = families[i].queueFlags;
        if (!found_graphics && (flags & VK_QUEUE_GRAPHICS_BIT) != 0u && families[i].queueCount > 0) {
            graphics_family_ = i;
            found_graphics = true;
        }
        if ((flags & VK_QUEUE_COMPUTE_BIT) != 0u && (flags & VK_QUEUE_GRAPHICS_BIT) == 0u &&
            families[i].queueCount > 0) {
            compute_family_ = i;
            has_dedicated_compute_ = true;
        }
        if ((flags & VK_QUEUE_TRANSFER_BIT) != 0u && (flags & VK_QUEUE_GRAPHICS_BIT) == 0u &&
            (flags & VK_QUEUE_COMPUTE_BIT) == 0u && families[i].queueCount > 0) {
            transfer_family_ = i;
            has_dedicated_transfer_ = true;
        }
    }
    if (!found_graphics) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: no graphics queue family");
    }
    if (!has_dedicated_compute_) {
        compute_family_ = graphics_family_;
    }
    if (!has_dedicated_transfer_) {
        transfer_family_ = graphics_family_;
    }

    // Supported features.
    VkPhysicalDeviceFeatures supported_features{};
    VkPhysicalDeviceVulkan12Features supported12{};
    supported12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    VkPhysicalDeviceVulkan13Features supported13{};
    supported13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    VkPhysicalDeviceFeatures2 features_query{};
    features_query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features_query.pNext = &supported12;
    supported12.pNext = &supported13;
    vkGetPhysicalDeviceFeatures2(physical_, &features_query);
    supported_features = features_query.features;

    if (supported12.timelineSemaphore == VK_FALSE) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: timeline semaphores not supported");
    }
    if (supported13.synchronization2 == VK_FALSE) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: synchronization2 not supported");
    }

    // Device extensions.
    const std::vector<VkExtensionProperties> available_extensions = device_extensions(physical_);
    std::vector<const char*> enabled_extensions;
    if (has_extension(available_extensions, VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME)) {
        enabled_extensions.push_back(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME);
        external_memory_fd_ = true;
    }
    if (has_extension(available_extensions, VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME)) {
        enabled_extensions.push_back(VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME);
        external_semaphore_fd_ = true;
    }
    if (has_extension(available_extensions, VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME)) {
        enabled_extensions.push_back(VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME);
    }

    // Enable features we can use.
    VkPhysicalDeviceFeatures enabled_features{};
    enabled_features.samplerAnisotropy = supported_features.samplerAnisotropy;

    VkPhysicalDeviceVulkan12Features enabled12{};
    enabled12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    enabled12.timelineSemaphore = VK_TRUE;
    enabled12.hostQueryReset = supported12.hostQueryReset;
    enabled12.drawIndirectCount = supported12.drawIndirectCount;
    enabled12.descriptorIndexing = supported12.descriptorIndexing;
    if (supported12.descriptorIndexing == VK_TRUE) {
        enabled12.runtimeDescriptorArray = supported12.runtimeDescriptorArray;
        enabled12.descriptorBindingPartiallyBound = supported12.descriptorBindingPartiallyBound;
        enabled12.descriptorBindingSampledImageUpdateAfterBind =
            supported12.descriptorBindingSampledImageUpdateAfterBind;
        enabled12.descriptorBindingStorageImageUpdateAfterBind =
            supported12.descriptorBindingStorageImageUpdateAfterBind;
        enabled12.descriptorBindingStorageBufferUpdateAfterBind =
            supported12.descriptorBindingStorageBufferUpdateAfterBind;
        enabled12.descriptorBindingUniformBufferUpdateAfterBind =
            supported12.descriptorBindingUniformBufferUpdateAfterBind;
        enabled12.descriptorBindingUniformTexelBufferUpdateAfterBind =
            supported12.descriptorBindingUniformTexelBufferUpdateAfterBind;
        enabled12.descriptorBindingStorageTexelBufferUpdateAfterBind =
            supported12.descriptorBindingStorageTexelBufferUpdateAfterBind;
        enabled12.descriptorBindingVariableDescriptorCount =
            supported12.descriptorBindingVariableDescriptorCount;
        enabled12.shaderSampledImageArrayNonUniformIndexing =
            supported12.shaderSampledImageArrayNonUniformIndexing;
        enabled12.shaderStorageImageArrayNonUniformIndexing =
            supported12.shaderStorageImageArrayNonUniformIndexing;
        enabled12.shaderStorageBufferArrayNonUniformIndexing =
            supported12.shaderStorageBufferArrayNonUniformIndexing;
        enabled12.shaderUniformBufferArrayNonUniformIndexing =
            supported12.shaderUniformBufferArrayNonUniformIndexing;
    }
    VkPhysicalDeviceVulkan13Features enabled13{};
    enabled13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    enabled13.synchronization2 = VK_TRUE;
    enabled13.dynamicRendering = supported13.dynamicRendering;

    VkPhysicalDeviceFeatures2 enabled_features2{};
    enabled_features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    enabled_features2.pNext = &enabled12;
    enabled_features2.features = enabled_features;
    enabled12.pNext = &enabled13;

    draw_indirect_count_enabled_ = enabled12.drawIndirectCount == VK_TRUE;
    host_query_reset_enabled_ = enabled12.hostQueryReset == VK_TRUE;
    dynamic_rendering_enabled_ = enabled13.dynamicRendering == VK_TRUE;
    bindless_eligible_ = enabled12.descriptorIndexing == VK_TRUE &&
                         enabled12.descriptorBindingPartiallyBound == VK_TRUE &&
                         enabled12.runtimeDescriptorArray == VK_TRUE &&
                         enabled12.shaderSampledImageArrayNonUniformIndexing == VK_TRUE &&
                         enabled12.shaderStorageImageArrayNonUniformIndexing == VK_TRUE &&
                         enabled12.shaderStorageBufferArrayNonUniformIndexing == VK_TRUE;
    bindless_update_after_bind_ =
        enabled12.descriptorBindingSampledImageUpdateAfterBind == VK_TRUE &&
        enabled12.descriptorBindingStorageImageUpdateAfterBind == VK_TRUE &&
        enabled12.descriptorBindingStorageBufferUpdateAfterBind == VK_TRUE;
    bindless_runtime_array_ = enabled12.runtimeDescriptorArray == VK_TRUE;

    struct QueueRequest {
        uint32_t family;
    };
    std::vector<QueueRequest> queue_requests;
    queue_requests.push_back({graphics_family_});
    if (has_dedicated_compute_) {
        queue_requests.push_back({compute_family_});
    }
    if (has_dedicated_transfer_) {
        queue_requests.push_back({transfer_family_});
    }
    std::vector<VkDeviceQueueCreateInfo> queue_infos(queue_requests.size());
    const float priority = 1.0f;
    for (size_t i = 0; i < queue_requests.size(); ++i) {
        queue_infos[i] = VkDeviceQueueCreateInfo{};
        queue_infos[i].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queue_infos[i].queueFamilyIndex = queue_requests[i].family;
        queue_infos[i].queueCount = 1;
        queue_infos[i].pQueuePriorities = &priority;
    }

    VkDeviceCreateInfo device_info{};
    device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    device_info.pNext = &enabled_features2;
    device_info.queueCreateInfoCount = static_cast<uint32_t>(queue_infos.size());
    device_info.pQueueCreateInfos = queue_infos.data();
    device_info.enabledExtensionCount = static_cast<uint32_t>(enabled_extensions.size());
    device_info.ppEnabledExtensionNames =
        enabled_extensions.empty() ? nullptr : enabled_extensions.data();
    result = vkCreateDevice(physical_, &device_info, nullptr, &device_);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateDevice", result);
    }

    vkGetDeviceQueue(device_, graphics_family_, 0, &graphics_queue_);
    if (has_dedicated_compute_) {
        vkGetDeviceQueue(device_, compute_family_, 0, &compute_queue_);
    }
    if (has_dedicated_transfer_) {
        vkGetDeviceQueue(device_, transfer_family_, 0, &transfer_queue_);
    }

    if (debug_utils_enabled_) {
        cmd_begin_label_ = reinterpret_cast<PFN_vkCmdBeginDebugUtilsLabelEXT>(
            vkGetDeviceProcAddr(device_, "vkCmdBeginDebugUtilsLabelEXT"));
        cmd_end_label_ = reinterpret_cast<PFN_vkCmdEndDebugUtilsLabelEXT>(
            vkGetDeviceProcAddr(device_, "vkCmdEndDebugUtilsLabelEXT"));
        cmd_insert_label_ = reinterpret_cast<PFN_vkCmdInsertDebugUtilsLabelEXT>(
            vkGetDeviceProcAddr(device_, "vkCmdInsertDebugUtilsLabelEXT"));
        if (cmd_begin_label_ == nullptr || cmd_end_label_ == nullptr ||
            cmd_insert_label_ == nullptr) {
            debug_utils_enabled_ = false;
        }
    }
    if (external_memory_fd_) {
        get_memory_fd_ = reinterpret_cast<PFN_vkGetMemoryFdKHR>(
            vkGetDeviceProcAddr(device_, "vkGetMemoryFdKHR"));
        if (get_memory_fd_ == nullptr) {
            external_memory_fd_ = false;
        }
    }
    if (external_semaphore_fd_) {
        get_semaphore_fd_ = reinterpret_cast<PFN_vkGetSemaphoreFdKHR>(
            vkGetDeviceProcAddr(device_, "vkGetSemaphoreFdKHR"));
        import_semaphore_fd_ = reinterpret_cast<PFN_vkImportSemaphoreFdKHR>(
            vkGetDeviceProcAddr(device_, "vkImportSemaphoreFdKHR"));
        if (get_semaphore_fd_ == nullptr || import_semaphore_fd_ == nullptr) {
            external_semaphore_fd_ = false;
        }
    }

    vkGetPhysicalDeviceMemoryProperties(physical_, &memory_properties_);
    probe_capabilities(desc);
    if (caps_.bindless != RHI_BINDLESS_NONE) {
        if (!create_bindless_resources().ok()) {
            caps_.bindless = RHI_BINDLESS_NONE;
            for (uint32_t i = 0; i < 5; ++i) {
                caps_.bindless_limit[i] = 0;
            }
            bindless_limit_ = 0;
        }
    }
    return base::Status::success();
}

void VulkanDevice::probe_capabilities(const rhi_device_desc_t& /*desc*/) {
    caps_ = BackendCaps{};
    caps_.timestamp_period_ns = 0.0;

    VkPhysicalDeviceProperties2 properties2{};
    properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    VkPhysicalDeviceSubgroupProperties subgroup_props{};
    subgroup_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    properties2.pNext = &subgroup_props;
    vkGetPhysicalDeviceProperties2(physical_, &properties2);

    VkPhysicalDeviceDescriptorIndexingProperties indexing_props{};
    indexing_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES;
    VkPhysicalDeviceProperties2 indexing_query{};
    indexing_query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    indexing_query.pNext = &indexing_props;
    vkGetPhysicalDeviceProperties2(physical_, &indexing_query);

    VkPhysicalDeviceFeatures2 features_query{};
    features_query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    VkPhysicalDeviceVulkan12Features features12{};
    features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    VkPhysicalDeviceVulkan13Features features13{};
    features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    features_query.pNext = &features12;
    features12.pNext = &features13;
    vkGetPhysicalDeviceFeatures2(physical_, &features_query);

    // Subgroup.
    const VkSubgroupFeatureFlags ops = subgroup_props.supportedOperations;
    if (subgroup_props.subgroupSize > 0 && ops != 0) {
        if ((ops & VK_SUBGROUP_FEATURE_BASIC_BIT) != 0u) {
            caps_.subgroup |= RHI_SUBGROUP_BASIC;
        }
        if ((ops & VK_SUBGROUP_FEATURE_BALLOT_BIT) != 0u) {
            caps_.subgroup |= RHI_SUBGROUP_BALLOT;
        }
        if ((ops & VK_SUBGROUP_FEATURE_SHUFFLE_BIT) != 0u) {
            caps_.subgroup |= RHI_SUBGROUP_SHUFFLE;
        }
        if ((ops & VK_SUBGROUP_FEATURE_ARITHMETIC_BIT) != 0u) {
            caps_.subgroup |= RHI_SUBGROUP_REDUCE;
        }
        caps_.subgroup_min = subgroup_props.subgroupSize;
        caps_.subgroup_max = subgroup_props.subgroupSize;
        caps_.subgroup_preferred = subgroup_props.subgroupSize;
    }

    // Timestamp: graphics family.
    uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &family_count, families.data());
    if (graphics_family_ < families.size() && families[graphics_family_].timestampValidBits > 0) {
        caps_.timestamp = RHI_TIMESTAMP_PER_QUEUE | RHI_TIMESTAMP_BOTTOM_OF_PIPE |
                          RHI_TIMESTAMP_STAGE_BOUNDARY | RHI_TIMESTAMP_PER_DISPATCH |
                          RHI_TIMESTAMP_64BIT;
        caps_.timestamp_period_ns = static_cast<double>(properties2.properties.limits.timestampPeriod);
    } else {
        caps_.timestamp = RHI_TIMESTAMP_NONE;
        caps_.timestamp_period_ns = 0.0;
    }

    // Modern / indirect.
    caps_.modern |= RHI_MODERN_MEMORY_ALIASING;
    if (features13.synchronization2 == VK_TRUE) {
        caps_.modern |= RHI_MODERN_ENHANCED_BARRIERS;
    }
    if (draw_indirect_count_enabled_) {
        caps_.modern |= RHI_MODERN_INDIRECT_COUNT;
    }
    caps_.indirect |= RHI_INDIRECT_DRAW | RHI_INDIRECT_DISPATCH | RHI_INDIRECT_LAYOUT_VULKAN;
    caps_.queue_caps = RHI_QUEUE_CAP_ASYNC_SUBMIT | RHI_QUEUE_CAP_GPU_TIMELINE_WAIT;
    if (draw_indirect_count_enabled_) {
        caps_.indirect |= RHI_INDIRECT_COUNT_NATIVE;
    }

    // Bindless: bounded descriptor arrays with partial binding / update-after-bind.
    caps_.bindless = RHI_BINDLESS_NONE;
    for (uint32_t i = 0; i < 5; ++i) {
        caps_.bindless_limit[i] = 0;
    }
    bindless_limit_ = 0;
    if (bindless_eligible_) {
        const VkPhysicalDeviceLimits& limits = properties2.properties.limits;
        const bool uab = bindless_update_after_bind_;
        auto min_limit = [](uint64_t a, uint64_t b) -> uint64_t {
            if (a == 0) {
                return b;
            }
            if (b == 0) {
                return a;
            }
            return a < b ? a : b;
        };
        uint64_t sampled = uab
            ? min_limit(indexing_props.maxPerStageDescriptorUpdateAfterBindSampledImages,
                        indexing_props.maxDescriptorSetUpdateAfterBindSampledImages)
            : min_limit(limits.maxPerStageDescriptorSampledImages,
                        limits.maxDescriptorSetSampledImages);
        uint64_t storage_image = uab
            ? min_limit(indexing_props.maxPerStageDescriptorUpdateAfterBindStorageImages,
                        indexing_props.maxDescriptorSetUpdateAfterBindStorageImages)
            : min_limit(limits.maxPerStageDescriptorStorageImages,
                        limits.maxDescriptorSetStorageImages);
        uint64_t storage_buffer = uab
            ? min_limit(indexing_props.maxPerStageDescriptorUpdateAfterBindStorageBuffers,
                        indexing_props.maxDescriptorSetUpdateAfterBindStorageBuffers)
            : min_limit(limits.maxPerStageDescriptorStorageBuffers,
                        limits.maxDescriptorSetStorageBuffers);
        uint64_t sampler = min_limit(limits.maxPerStageDescriptorSamplers,
                                     limits.maxDescriptorSetSamplers);
        uint64_t limit = sampled;
        const uint64_t others[] = {storage_image, storage_buffer, sampler};
        for (uint64_t value : others) {
            if (value < limit) {
                limit = value;
            }
        }
        if (uab && indexing_props.maxUpdateAfterBindDescriptorsInAllPools > 0) {
            const uint64_t pool_limit =
                indexing_props.maxUpdateAfterBindDescriptorsInAllPools / 4u;
            if (pool_limit < limit) {
                limit = pool_limit;
            }
        }
        constexpr uint64_t kBindlessLimitCap = 4096;
        if (limit > kBindlessLimitCap) {
            limit = kBindlessLimitCap;
        }
        if (limit > 0) {
            bindless_limit_ = static_cast<uint32_t>(limit);
            for (uint32_t i = 1; i <= 4; ++i) {
                caps_.bindless_limit[i] = bindless_limit_;
            }
            caps_.bindless = RHI_BINDLESS_PARTIALLY_BOUND | RHI_BINDLESS_BUFFER |
                             RHI_BINDLESS_SAMPLED_IMAGE | RHI_BINDLESS_STORAGE_IMAGE |
                             RHI_BINDLESS_SAMPLER;
            if (bindless_update_after_bind_) {
                caps_.bindless |= RHI_BINDLESS_UPDATE_AFTER_BIND;
            }
            if (bindless_runtime_array_) {
                caps_.bindless |= RHI_BINDLESS_UNBOUNDED;
            }
        }
    }

    // External memory / fence capabilities.
    uint32_t external = 0;
    if (external_memory_fd_) {
        const VkExternalMemoryHandleTypeFlagBits handle_types[] = {
            VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT,
            VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
        };
        bool importable = false;
        bool exportable = false;
        for (VkExternalMemoryHandleTypeFlagBits handle_type : handle_types) {
            VkPhysicalDeviceExternalImageFormatInfo external_image_info{};
            external_image_info.sType =
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO;
            external_image_info.handleType = handle_type;
            VkPhysicalDeviceImageFormatInfo2 image_info{};
            image_info.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2;
            image_info.pNext = &external_image_info;
            image_info.format = VK_FORMAT_R8G8B8A8_UNORM;
            image_info.type = VK_IMAGE_TYPE_2D;
            image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
            image_info.usage =
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            VkExternalImageFormatProperties external_props{};
            external_props.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES;
            VkImageFormatProperties2 image_props{};
            image_props.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2;
            image_props.pNext = &external_props;
            const VkResult result =
                vkGetPhysicalDeviceImageFormatProperties2(physical_, &image_info, &image_props);
            if (result != VK_SUCCESS) {
                continue;
            }
            const VkExternalMemoryFeatureFlags memory_features =
                external_props.externalMemoryProperties.externalMemoryFeatures;
            if ((memory_features & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) != 0u) {
                importable = true;
            }
            if ((memory_features & VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT) != 0u) {
                exportable = true;
            }
        }
        if (importable) {
            external |= RHI_EXTERNAL_IMPORT | RHI_EXTERNAL_VULKAN_FD | RHI_EXTERNAL_MULTI_PLANE;
        }
        if (exportable) {
            external |= RHI_EXTERNAL_EXPORT;
        }
    }
    if (external_semaphore_fd_) {
        VkPhysicalDeviceExternalSemaphoreInfo info{};
        info.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO;
        info.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
        VkExternalSemaphoreProperties props{};
        props.sType = VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES;
        vkGetPhysicalDeviceExternalSemaphoreProperties(physical_, &info, &props);
        external_semaphore_export_ =
            (props.externalSemaphoreFeatures & VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT) != 0u;
        if ((props.externalSemaphoreFeatures & VK_EXTERNAL_SEMAPHORE_FEATURE_IMPORTABLE_BIT) != 0u) {
            external |= RHI_EXTERNAL_FENCE_IMPORT;
        }
    }
    caps_.external = external;
}

base::Status VulkanDevice::create_bindless_resources() {
    if (device_ == VK_NULL_HANDLE || bindless_limit_ == 0) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: bindless descriptors unavailable");
    }

    VkDescriptorSetLayoutCreateInfo empty_info{};
    empty_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    VkResult result = vkCreateDescriptorSetLayout(device_, &empty_info, nullptr,
                                                  &empty_descriptor_set_layout_);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateDescriptorSetLayout(empty)", result);
    }

    const uint32_t bindings[4] = {
        kBindlessBindingSampledImage,
        kBindlessBindingBuffer,
        kBindlessBindingStorageImage,
        kBindlessBindingSampler,
    };
    const VkDescriptorType types[4] = {
        VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
        VK_DESCRIPTOR_TYPE_SAMPLER,
    };
    VkDescriptorSetLayoutBinding layout_bindings[4]{};
    VkDescriptorBindingFlags binding_flags[4]{};
    VkDescriptorPoolSize pool_sizes[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        layout_bindings[i].binding = bindings[i];
        layout_bindings[i].descriptorType = types[i];
        layout_bindings[i].descriptorCount = bindless_limit_;
        layout_bindings[i].stageFlags =
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT |
            VK_SHADER_STAGE_COMPUTE_BIT;
        binding_flags[i] = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
        if (bindless_update_after_bind_) {
            binding_flags[i] |= VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
        }
        pool_sizes[i].type = types[i];
        pool_sizes[i].descriptorCount = bindless_limit_;
    }

    VkDescriptorSetLayoutBindingFlagsCreateInfo flags_info{};
    flags_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    flags_info.bindingCount = 4;
    flags_info.pBindingFlags = binding_flags;
    VkDescriptorSetLayoutCreateInfo bindless_info{};
    bindless_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    bindless_info.pNext = &flags_info;
    bindless_info.bindingCount = 4;
    bindless_info.pBindings = layout_bindings;
    result = vkCreateDescriptorSetLayout(device_, &bindless_info, nullptr,
                                         &bindless_descriptor_set_layout_);
    if (result != VK_SUCCESS) {
        destroy_bindless_resources();
        return vk_error("vkCreateDescriptorSetLayout(bindless)", result);
    }

    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    if (bindless_update_after_bind_) {
        pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    }
    pool_info.maxSets = 1;
    pool_info.poolSizeCount = 4;
    pool_info.pPoolSizes = pool_sizes;
    result = vkCreateDescriptorPool(device_, &pool_info, nullptr,
                                    &bindless_descriptor_pool_);
    if (result != VK_SUCCESS) {
        destroy_bindless_resources();
        return vk_error("vkCreateDescriptorPool(bindless)", result);
    }

    VkDescriptorSetLayout set_layout = bindless_descriptor_set_layout_;
    VkDescriptorSetAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc_info.descriptorPool = bindless_descriptor_pool_;
    alloc_info.descriptorSetCount = 1;
    alloc_info.pSetLayouts = &set_layout;
    result = vkAllocateDescriptorSets(device_, &alloc_info, &bindless_descriptor_set_);
    if (result != VK_SUCCESS) {
        destroy_bindless_resources();
        return vk_error("vkAllocateDescriptorSets(bindless)", result);
    }

    VkDescriptorSetLayoutBinding index_binding{};
    index_binding.binding = kBindlessIndexBinding;
    index_binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    index_binding.descriptorCount = 1;
    index_binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT |
                               VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo index_info{};
    index_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    index_info.bindingCount = 1;
    index_info.pBindings = &index_binding;
    result = vkCreateDescriptorSetLayout(device_, &index_info, nullptr,
                                         &index_descriptor_set_layout_);
    if (result != VK_SUCCESS) {
        destroy_bindless_resources();
        return vk_error("vkCreateDescriptorSetLayout(index)", result);
    }
    return base::Status::success();
}

void VulkanDevice::destroy_bindless_resources() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    if (bindless_descriptor_pool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, bindless_descriptor_pool_, nullptr);
        bindless_descriptor_pool_ = VK_NULL_HANDLE;
    }
    bindless_descriptor_set_ = VK_NULL_HANDLE;
    if (bindless_descriptor_set_layout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, bindless_descriptor_set_layout_, nullptr);
        bindless_descriptor_set_layout_ = VK_NULL_HANDLE;
    }
    if (index_descriptor_set_layout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, index_descriptor_set_layout_, nullptr);
        index_descriptor_set_layout_ = VK_NULL_HANDLE;
    }
    if (empty_descriptor_set_layout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, empty_descriptor_set_layout_, nullptr);
        empty_descriptor_set_layout_ = VK_NULL_HANDLE;
    }
}

base::Status VulkanDevice::write_bindless_descriptor(uint32_t slot, uint32_t kind,
                                                     VulkanResource* resource) {
    if (bindless_descriptor_set_ == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: bindless descriptors unavailable");
    }
    if (slot == 0 || slot >= bindless_limit_) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: bindless slot out of range");
    }
    if (resource == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: bindless resource is null");
    }

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = bindless_descriptor_set_;
    write.dstArrayElement = slot;
    write.descriptorCount = 1;
    VkDescriptorImageInfo image_info{};
    VkDescriptorBufferInfo buffer_info{};
    const VkImageLayout image_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    switch (kind) {
        case RHI_BINDLESS_KIND_SAMPLED_IMAGE:
            if (resource->image_view_ == VK_NULL_HANDLE) {
                return make_status(RHI_ERR_INVALID_ARGUMENT,
                                   "vulkan: bindless resource has no image view");
            }
            write.dstBinding = kBindlessBindingSampledImage;
            write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            image_info.imageView = resource->image_view_;
            image_info.imageLayout = image_layout;
            write.pImageInfo = &image_info;
            break;
        case RHI_BINDLESS_KIND_STORAGE_IMAGE:
            if (resource->image_view_ == VK_NULL_HANDLE) {
                return make_status(RHI_ERR_INVALID_ARGUMENT,
                                   "vulkan: bindless resource has no image view");
            }
            write.dstBinding = kBindlessBindingStorageImage;
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            image_info.imageView = resource->image_view_;
            image_info.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            write.pImageInfo = &image_info;
            break;
        case RHI_BINDLESS_KIND_BUFFER:
            if (resource->buffer_ == VK_NULL_HANDLE) {
                return make_status(RHI_ERR_INVALID_ARGUMENT,
                                   "vulkan: bindless resource has no buffer");
            }
            write.dstBinding = kBindlessBindingBuffer;
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            buffer_info.buffer = resource->buffer_;
            buffer_info.offset = 0;
            buffer_info.range = VK_WHOLE_SIZE;
            write.pBufferInfo = &buffer_info;
            break;
        case RHI_BINDLESS_KIND_SAMPLER:
            if (resource->sampler_ == VK_NULL_HANDLE) {
                return make_status(RHI_ERR_INVALID_ARGUMENT,
                                   "vulkan: bindless resource has no sampler");
            }
            write.dstBinding = kBindlessBindingSampler;
            write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
            image_info.sampler = resource->sampler_;
            write.pImageInfo = &image_info;
            break;
        default:
            return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: unknown bindless kind");
    }
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    return base::Status::success();
}

base::Status VulkanDevice::get_subgroup_size(uint32_t /*shader_stage*/, uint32_t* min_size,
                                             uint32_t* max_size, uint32_t* preferred_size) {
    if (caps_.subgroup == 0 || caps_.subgroup_min == 0) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: subgroup size unsupported");
    }
    *min_size = caps_.subgroup_min;
    *max_size = caps_.subgroup_max;
    *preferred_size = caps_.subgroup_preferred;
    return base::Status::success();
}

uint32_t VulkanDevice::find_memory_type(uint32_t type_bits, uint32_t rhi_memory_type,
                                        uint32_t /*flags*/) const {
    int best = -1;
    int best_score = -1;
    for (uint32_t i = 0; i < memory_properties_.memoryTypeCount; ++i) {
        if ((type_bits & (1u << i)) == 0u) {
            continue;
        }
        const VkMemoryPropertyFlags property = memory_properties_.memoryTypes[i].propertyFlags;
        int score = 0;
        if (rhi_memory_type == RHI_MEMORY_HOST_VISIBLE) {
            if ((property & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) == 0u) {
                continue;
            }
            if ((property & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0u) {
                score += 2;
            }
            if ((property & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0u) {
                score += 1;
            }
        } else {
            if ((property & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0u) {
                score += 4;
            }
            if ((property & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) == 0u) {
                score += 1;
            }
        }
        if (score > best_score) {
            best_score = score;
            best = static_cast<int>(i);
        }
    }
    if (best < 0) {
        return 0xFFFFFFFFu;
    }
    return static_cast<uint32_t>(best);
}

base::Result<VulkanMemoryAllocation> VulkanDevice::allocate_memory(VkMemoryRequirements requirements,
                                                                   uint32_t rhi_memory_type,
                                                                   uint32_t flags) {
    const uint32_t type_index = find_memory_type(requirements.memoryTypeBits, rhi_memory_type, flags);
    if (type_index == 0xFFFFFFFFu) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           "vulkan: no compatible memory type for allocation");
    }
    VkMemoryAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc_info.allocationSize = requirements.size;
    alloc_info.memoryTypeIndex = type_index;
    VkExportMemoryAllocateInfo export_info{};
    if ((flags & RHI_MEMORY_SHARE_EXTERNAL) != 0u && external_memory_fd_) {
        export_info.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO;
        export_info.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
        alloc_info.pNext = &export_info;
    }
    VkDeviceMemory memory = VK_NULL_HANDLE;
    const VkResult result = vkAllocateMemory(device_, &alloc_info, nullptr, &memory);
    if (result != VK_SUCCESS) {
        return vk_error("vkAllocateMemory", result);
    }
    VulkanMemoryAllocation allocation{};
    allocation.memory = memory;
    allocation.size = requirements.size;
    allocation.memory_type_index = type_index;
    allocation.property_flags = memory_properties_.memoryTypes[type_index].propertyFlags;
    allocation.host_visible =
        (allocation.property_flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0u;
    return allocation;
}

void VulkanDevice::wait_idle() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
}

base::Result<std::unique_ptr<BackendQueue>> VulkanDevice::create_queue(uint32_t queue_type,
                                                                       uint32_t /*queue_id*/) {
    uint32_t family = 0;
    VkQueue queue = VK_NULL_HANDLE;
    switch (queue_type) {
        case RHI_QUEUE_GRAPHICS:
            family = graphics_family_;
            queue = graphics_queue_;
            break;
        case RHI_QUEUE_COMPUTE:
            if (!has_dedicated_compute_) {
                return make_status(RHI_ERR_UNSUPPORTED,
                                   "vulkan: no dedicated compute queue family");
            }
            family = compute_family_;
            queue = compute_queue_;
            break;
        case RHI_QUEUE_TRANSFER:
            if (!has_dedicated_transfer_) {
                return make_status(RHI_ERR_UNSUPPORTED,
                                   "vulkan: no dedicated transfer queue family");
            }
            family = transfer_family_;
            queue = transfer_queue_;
            break;
        default:
            return base::Status::error(base::ErrorCode::kInvalidArgument,
                                       "unknown queue type");
    }
    std::unique_ptr<BackendQueue> result = std::make_unique<VulkanQueue>(this, queue, family);
    return result;
}

base::Result<std::unique_ptr<BackendCommandList>> VulkanDevice::create_command_list(
    uint32_t queue_type) {
    uint32_t family = 0;
    switch (queue_type) {
        case RHI_QUEUE_GRAPHICS:
            family = graphics_family_;
            break;
        case RHI_QUEUE_COMPUTE:
            family = has_dedicated_compute_ ? compute_family_ : graphics_family_;
            break;
        case RHI_QUEUE_TRANSFER:
            family = has_dedicated_transfer_ ? transfer_family_ : graphics_family_;
            break;
        default:
            return base::Status::error(base::ErrorCode::kInvalidArgument,
                                       "unknown command queue type");
    }
    auto list = std::make_unique<VulkanCommandList>(this, queue_type, family);
    std::unique_ptr<BackendCommandList> out = std::move(list);
    return out;
}

base::Result<std::unique_ptr<BackendQueryPool>> VulkanDevice::create_query_pool(uint32_t capacity) {
    // Guard against absurd capacities before handing the count to the driver, which may try to
    // reserve a huge host/driver allocation and trigger the OOM killer instead of returning an error.
    constexpr uint32_t kMaxQueryPoolCapacity = 1u << 20;
    if (capacity > kMaxQueryPoolCapacity) {
        return make_status(RHI_ERR_OUT_OF_MEMORY,
                           "vulkan: query pool capacity exceeds backend limit");
    }
    auto pool = std::make_unique<VulkanQueryPool>(this, capacity);
    if (pool->vk_pool() == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_BACKEND, "vulkan: vkCreateQueryPool failed");
    }
    std::unique_ptr<BackendQueryPool> out = std::move(pool);
    return out;
}

base::Result<std::unique_ptr<BackendMemory>> VulkanDevice::create_memory(
    const rhi_memory_desc_t& desc) {
    VkMemoryRequirements requirements{};
    requirements.size = desc.size;
    requirements.alignment = 1;
    requirements.memoryTypeBits = 0xFFFFFFFFu;
    auto allocation = allocate_memory(requirements, desc.memory_type, desc.flags);
    if (!allocation.ok()) {
        return allocation.status();
    }
    std::unique_ptr<BackendMemory> out =
        std::make_unique<VulkanMemory>(this, allocation.value(), desc.memory_type, desc.flags);
    return out;
}

void VulkanDevice::make_aliasable(BackendMemory* /*memory*/, uint64_t /*offset*/,
                                  uint64_t /*size*/) {
    // Vulkan has no explicit heap make-aliasable operation; aliasing is purely bind-based.
}

base::Result<std::unique_ptr<BackendResource>> VulkanDevice::create_sampler(
    const rhi_sampler_desc_t& desc) {
    VkSamplerCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    info.magFilter = to_vk_filter(desc.mag_filter);
    info.minFilter = to_vk_filter(desc.min_filter);
    info.mipmapMode = to_vk_mipmap(desc.mip_filter);
    info.addressModeU = to_vk_address(desc.address_u);
    info.addressModeV = to_vk_address(desc.address_v);
    info.addressModeW = to_vk_address(desc.address_w);
    info.anisotropyEnable = desc.anisotropy > 1 ? VK_TRUE : VK_FALSE;
    info.maxAnisotropy = desc.anisotropy > 1 ? static_cast<float>(desc.anisotropy) : 1.0f;
    info.mipLodBias = desc.lod_bias;
    info.minLod = desc.min_lod;
    info.maxLod = desc.max_lod;
    VkSampler sampler = VK_NULL_HANDLE;
    const VkResult result = vkCreateSampler(device_, &info, nullptr, &sampler);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateSampler", result);
    }
    auto resource = std::make_unique<VulkanResource>(this, RHI_RESOURCE_UNKNOWN);
    resource->sampler_ = sampler;
    resource->info_.struct_size = sizeof(rhi_resource_info_t);
    resource->info_.kind = RHI_RESOURCE_UNKNOWN;
    resource->info_.format = 0;
    std::unique_ptr<BackendResource> out = std::move(resource);
    return out;
}

}  // namespace rookie::rhi::vk

namespace rookie::rhi {

base::Result<std::unique_ptr<BackendDevice>> create_vulkan_device(const rhi_device_desc_t& desc) {
    auto device = std::make_unique<vk::VulkanDevice>();
    const base::Status status = device->init(desc);
    if (!status.ok()) {
        return status;
    }
    std::unique_ptr<BackendDevice> out = std::move(device);
    return out;
}

}  // namespace rookie::rhi
