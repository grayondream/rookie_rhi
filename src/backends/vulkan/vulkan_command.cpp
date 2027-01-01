#include "backends/vulkan/vulkan_internal.h"

#include <string>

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

VkPipelineStageFlags2 to_vk_stage(uint32_t mask) {
    VkPipelineStageFlags2 flags = 0;
    if ((mask & RHI_STAGE_TOP_OF_PIPE) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
    }
    if ((mask & RHI_STAGE_DRAW_INDIRECT) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT;
    }
    if ((mask & RHI_STAGE_VERTEX_INPUT) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT;
    }
    if ((mask & RHI_STAGE_VERTEX_SHADER) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT;
    }
    if ((mask & RHI_STAGE_TESSELLATION) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_TESSELLATION_CONTROL_SHADER_BIT |
                 VK_PIPELINE_STAGE_2_TESSELLATION_EVALUATION_SHADER_BIT;
    }
    if ((mask & RHI_STAGE_GEOMETRY_SHADER) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_GEOMETRY_SHADER_BIT;
    }
    if ((mask & RHI_STAGE_FRAGMENT_SHADER) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    }
    if ((mask & RHI_STAGE_EARLY_DEPTH) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT;
    }
    if ((mask & RHI_STAGE_LATE_DEPTH) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    }
    if ((mask & RHI_STAGE_COLOR_ATTACHMENT) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    }
    if ((mask & RHI_STAGE_COMPUTE_SHADER) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    }
    if ((mask & RHI_STAGE_TRANSFER) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_COPY_BIT;
    }
    if ((mask & RHI_STAGE_HOST) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_HOST_BIT;
    }
    if ((mask & RHI_STAGE_BOTTOM_OF_PIPE) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
    }
    if ((mask & RHI_STAGE_ALL_GRAPHICS) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT;
    }
    if ((mask & RHI_STAGE_ALL_COMMANDS) != 0u) {
        flags |= VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    }
    return flags;
}

VkAccessFlags2 to_vk_access(uint32_t mask) {
    VkAccessFlags2 flags = 0;
    if ((mask & RHI_ACCESS_INDIRECT_READ) != 0u) {
        flags |= VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT;
    }
    if ((mask & RHI_ACCESS_INDEX_READ) != 0u) {
        flags |= VK_ACCESS_2_INDEX_READ_BIT;
    }
    if ((mask & RHI_ACCESS_VERTEX_READ) != 0u) {
        flags |= VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT;
    }
    if ((mask & RHI_ACCESS_UNIFORM_READ) != 0u) {
        flags |= VK_ACCESS_2_UNIFORM_READ_BIT;
    }
    if ((mask & RHI_ACCESS_SHADER_READ) != 0u) {
        flags |= VK_ACCESS_2_SHADER_READ_BIT;
    }
    if ((mask & RHI_ACCESS_SHADER_WRITE) != 0u) {
        flags |= VK_ACCESS_2_SHADER_WRITE_BIT;
    }
    if ((mask & RHI_ACCESS_COLOR_ATTACHMENT_WRITE) != 0u) {
        flags |= VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    }
    if ((mask & RHI_ACCESS_DEPTH_STENCIL_WRITE) != 0u) {
        flags |= VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    }
    if ((mask & RHI_ACCESS_TRANSFER_READ) != 0u) {
        flags |= VK_ACCESS_2_TRANSFER_READ_BIT;
    }
    if ((mask & RHI_ACCESS_TRANSFER_WRITE) != 0u) {
        flags |= VK_ACCESS_2_TRANSFER_WRITE_BIT;
    }
    if ((mask & RHI_ACCESS_HOST_READ) != 0u) {
        flags |= VK_ACCESS_2_HOST_READ_BIT;
    }
    if ((mask & RHI_ACCESS_HOST_WRITE) != 0u) {
        flags |= VK_ACCESS_2_HOST_WRITE_BIT;
    }
    if ((mask & RHI_ACCESS_MEMORY_READ) != 0u) {
        flags |= VK_ACCESS_2_MEMORY_READ_BIT;
    }
    if ((mask & RHI_ACCESS_MEMORY_WRITE) != 0u) {
        flags |= VK_ACCESS_2_MEMORY_WRITE_BIT;
    }
    return flags;
}

VkImageLayout to_vk_layout(uint32_t layout) {
    switch (layout) {
        case RHI_LAYOUT_GENERAL:
            return VK_IMAGE_LAYOUT_GENERAL;
        case RHI_LAYOUT_COLOR_ATTACHMENT:
            return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        case RHI_LAYOUT_DEPTH_STENCIL_ATTACHMENT:
            return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        case RHI_LAYOUT_DEPTH_STENCIL_READ_ONLY:
            return VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        case RHI_LAYOUT_SHADER_READ_ONLY:
            return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        case RHI_LAYOUT_TRANSFER_SRC:
            return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        case RHI_LAYOUT_TRANSFER_DST:
            return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        case RHI_LAYOUT_PRESENT:
            return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        case RHI_LAYOUT_UNDEFINED:
        default:
            return VK_IMAGE_LAYOUT_UNDEFINED;
    }
}

void color_to_float(uint32_t color, float out[4]) {
    out[0] = static_cast<float>((color >> 16) & 0xFFu) / 255.0f;
    out[1] = static_cast<float>((color >> 8) & 0xFFu) / 255.0f;
    out[2] = static_cast<float>(color & 0xFFu) / 255.0f;
    out[3] = 1.0f;
}

VkShaderStageFlags to_vk_shader_stages(uint32_t mask) {
    VkShaderStageFlags flags = 0;
    if ((mask & RHI_SHADER_STAGE_VERTEX) != 0u) {
        flags |= VK_SHADER_STAGE_VERTEX_BIT;
    }
    if ((mask & RHI_SHADER_STAGE_FRAGMENT) != 0u) {
        flags |= VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    if ((mask & RHI_SHADER_STAGE_COMPUTE) != 0u) {
        flags |= VK_SHADER_STAGE_COMPUTE_BIT;
    }
    return flags;
}

}  // namespace

VulkanCommandList::VulkanCommandList(VulkanDevice* device, uint32_t queue_type,
                                     uint32_t family_index)
    : device_(device), queue_type_(queue_type), family_index_(family_index) {
    if (device_ == nullptr) {
        return;
    }
    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.queueFamilyIndex = family_index_;
    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkResult result = vkCreateCommandPool(device_->vk_device(), &pool_info, nullptr, &pool_);
    if (result != VK_SUCCESS) {
        pool_ = VK_NULL_HANDLE;
        return;
    }
    VkCommandBufferAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc_info.commandPool = pool_;
    alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc_info.commandBufferCount = 1;
    result = vkAllocateCommandBuffers(device_->vk_device(), &alloc_info, &cmd_);
    if (result != VK_SUCCESS) {
        cmd_ = VK_NULL_HANDLE;
    }
}

VulkanCommandList::~VulkanCommandList() {
    reset_descriptor_pools();
    if (pool_ != VK_NULL_HANDLE && device_ != nullptr) {
        vkDestroyCommandPool(device_->vk_device(), pool_, nullptr);
    }
}

void VulkanCommandList::clear_binding_state() {
    bound_buffers_.fill(nullptr);
    bound_textures_.fill(nullptr);
    bound_samplers_.fill(nullptr);
    bindless_index_buffer_ = nullptr;
    bindless_index_offset_ = 0;
    bindless_root_constant_offset_ = RHI_BINDLESS_NO_ROOT_CONSTANT;
}

void VulkanCommandList::reset_descriptor_pools() {
    if (device_ == nullptr) {
        descriptor_pools_.clear();
        return;
    }
    for (VkDescriptorPool pool : descriptor_pools_) {
        if (pool != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(device_->vk_device(), pool, nullptr);
        }
    }
    descriptor_pools_.clear();
}

base::Status VulkanCommandList::materialize_descriptor_set(VulkanPipeline* pipeline,
                                                           VkDescriptorSet* out_set) {
    if (out_set == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: descriptor set output is null");
    }
    *out_set = VK_NULL_HANDLE;
    if (pipeline == nullptr || device_ == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: invalid descriptor pipeline");
    }
    const auto& bindings = pipeline->descriptor_bindings();
    if (bindings.empty()) {
        return base::Status::success();
    }

    const VkDescriptorSetLayout set_layout = pipeline->vk_descriptor_set_layout();
    if (set_layout == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_BACKEND, "vulkan: compute pipeline has no descriptor layout");
    }

    std::vector<VkDescriptorPoolSize> sizes;
    for (const VulkanDescriptorBinding& binding : bindings) {
        bool found = false;
        for (VkDescriptorPoolSize& size : sizes) {
            if (size.type == binding.type) {
                ++size.descriptorCount;
                found = true;
                break;
            }
        }
        if (!found) {
            sizes.push_back(VkDescriptorPoolSize{binding.type, 1});
        }
    }

    VkDescriptorSet set = VK_NULL_HANDLE;
    VkResult result = VK_ERROR_OUT_OF_POOL_MEMORY;
    if (!descriptor_pools_.empty()) {
        VkDescriptorSetAllocateInfo alloc{};
        alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        alloc.descriptorPool = descriptor_pools_.back();
        alloc.descriptorSetCount = 1;
        alloc.pSetLayouts = &set_layout;
        result = vkAllocateDescriptorSets(device_->vk_device(), &alloc, &set);
    }
    if (set == VK_NULL_HANDLE) {
        VkDescriptorPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_info.maxSets = 64;
        std::vector<VkDescriptorPoolSize> pool_sizes = sizes;
        for (VkDescriptorPoolSize& size : pool_sizes) {
            size.descriptorCount *= 64;
        }
        pool_info.poolSizeCount = static_cast<uint32_t>(pool_sizes.size());
        pool_info.pPoolSizes = pool_sizes.data();
        VkDescriptorPool pool = VK_NULL_HANDLE;
        result = vkCreateDescriptorPool(device_->vk_device(), &pool_info, nullptr, &pool);
        if (result != VK_SUCCESS) {
            return vk_error("vkCreateDescriptorPool", result);
        }
        descriptor_pools_.push_back(pool);
        VkDescriptorSetAllocateInfo alloc{};
        alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        alloc.descriptorPool = pool;
        alloc.descriptorSetCount = 1;
        alloc.pSetLayouts = &set_layout;
        result = vkAllocateDescriptorSets(device_->vk_device(), &alloc, &set);
        if (result != VK_SUCCESS) {
            return vk_error("vkAllocateDescriptorSets", result);
        }
    }

    std::vector<VkDescriptorImageInfo> image_infos(bindings.size());
    std::vector<VkDescriptorBufferInfo> buffer_infos(bindings.size());
    std::vector<VkWriteDescriptorSet> writes;
    writes.reserve(bindings.size());
    for (size_t i = 0; i < bindings.size(); ++i) {
        const VulkanDescriptorBinding& binding = bindings[i];
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = set;
        write.dstBinding = binding.binding;
        write.descriptorCount = 1;
        write.descriptorType = binding.type;
        switch (binding.type) {
            case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
            case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER: {
                VulkanResource* resource =
                    binding.slot < bound_buffers_.size() ? bound_buffers_[binding.slot] : nullptr;
                if (resource == nullptr || resource->vk_buffer() == VK_NULL_HANDLE) {
                    return make_status(RHI_ERR_VALIDATION,
                                       "vulkan: compute dispatch buffer binding is not set");
                }
                const uint32_t required = binding.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
                                              ? RHI_USAGE_STORAGE
                                              : RHI_USAGE_UNIFORM;
                if ((resource->usage() & required) == 0u) {
                    return make_status(RHI_ERR_VALIDATION,
                                       "vulkan: compute dispatch buffer usage is invalid");
                }
                buffer_infos[i].buffer = resource->vk_buffer();
                buffer_infos[i].offset = 0;
                buffer_infos[i].range = VK_WHOLE_SIZE;
                write.pBufferInfo = &buffer_infos[i];
                writes.push_back(write);
                break;
            }
            case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
            case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: {
                VulkanResource* resource =
                    binding.slot < bound_textures_.size() ? bound_textures_[binding.slot] : nullptr;
                if (resource == nullptr || resource->vk_image_view() == VK_NULL_HANDLE) {
                    return make_status(RHI_ERR_VALIDATION,
                                       "vulkan: compute dispatch image binding is not set");
                }
                const uint32_t required = binding.type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
                                              ? RHI_USAGE_SAMPLED
                                              : RHI_USAGE_STORAGE;
                if ((resource->usage() & required) == 0u) {
                    return make_status(RHI_ERR_VALIDATION,
                                       "vulkan: compute dispatch image usage is invalid");
                }
                image_infos[i].sampler = VK_NULL_HANDLE;
                image_infos[i].imageView = resource->vk_image_view();
                image_infos[i].imageLayout =
                    binding.type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
                        ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                        : VK_IMAGE_LAYOUT_GENERAL;
                write.pImageInfo = &image_infos[i];
                writes.push_back(write);
                break;
            }
            case VK_DESCRIPTOR_TYPE_SAMPLER: {
                VulkanResource* resource =
                    binding.slot < bound_samplers_.size() ? bound_samplers_[binding.slot] : nullptr;
                if (resource == nullptr || resource->vk_sampler() == VK_NULL_HANDLE) {
                    return make_status(RHI_ERR_VALIDATION,
                                       "vulkan: compute dispatch sampler binding is not set");
                }
                image_infos[i].sampler = resource->vk_sampler();
                image_infos[i].imageView = VK_NULL_HANDLE;
                image_infos[i].imageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                write.pImageInfo = &image_infos[i];
                writes.push_back(write);
                break;
            }
            default:
                return make_status(RHI_ERR_UNSUPPORTED,
                                   "vulkan: unsupported compute descriptor type");
        }
    }
    if (!writes.empty()) {
        vkUpdateDescriptorSets(device_->vk_device(), static_cast<uint32_t>(writes.size()),
                               writes.data(), 0, nullptr);
    }
    *out_set = set;
    return base::Status::success();
}

base::Status VulkanCommandList::materialize_bindless_index_set(VkDescriptorSet* out_set) {
    if (out_set == nullptr) {
        return make_status(RHI_ERR_INVALID_ARGUMENT,
                           "vulkan: bindless index descriptor output is null");
    }
    *out_set = VK_NULL_HANDLE;
    if (device_ == nullptr || !device_->bindless_available()) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: bindless descriptors unavailable");
    }
    if (bindless_index_buffer_ == nullptr ||
        bindless_index_buffer_->vk_buffer() == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_VALIDATION,
                           "vulkan: bindless index buffer is not set");
    }
    if (bindless_index_offset_ >= bindless_index_buffer_->device_size()) {
        return make_status(RHI_ERR_VALIDATION,
                           "vulkan: bindless index buffer offset is out of range");
    }
    const VkDescriptorSetLayout set_layout = device_->index_descriptor_set_layout();
    if (set_layout == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_BACKEND,
                           "vulkan: bindless index descriptor layout is unavailable");
    }

    VkDescriptorSet set = VK_NULL_HANDLE;
    VkResult result = VK_ERROR_OUT_OF_POOL_MEMORY;
    if (!descriptor_pools_.empty()) {
        VkDescriptorSetAllocateInfo alloc{};
        alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        alloc.descriptorPool = descriptor_pools_.back();
        alloc.descriptorSetCount = 1;
        alloc.pSetLayouts = &set_layout;
        result = vkAllocateDescriptorSets(device_->vk_device(), &alloc, &set);
    }
    if (set == VK_NULL_HANDLE) {
        VkDescriptorPoolSize pool_size{};
        pool_size.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        pool_size.descriptorCount = 64;
        VkDescriptorPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_info.maxSets = 64;
        pool_info.poolSizeCount = 1;
        pool_info.pPoolSizes = &pool_size;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        result = vkCreateDescriptorPool(device_->vk_device(), &pool_info, nullptr, &pool);
        if (result != VK_SUCCESS) {
            return vk_error("vkCreateDescriptorPool", result);
        }
        descriptor_pools_.push_back(pool);
        VkDescriptorSetAllocateInfo alloc{};
        alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        alloc.descriptorPool = pool;
        alloc.descriptorSetCount = 1;
        alloc.pSetLayouts = &set_layout;
        result = vkAllocateDescriptorSets(device_->vk_device(), &alloc, &set);
        if (result != VK_SUCCESS) {
            return vk_error("vkAllocateDescriptorSets", result);
        }
    }

    VkDescriptorBufferInfo buffer_info{};
    buffer_info.buffer = bindless_index_buffer_->vk_buffer();
    buffer_info.offset = static_cast<VkDeviceSize>(bindless_index_offset_);
    buffer_info.range = VK_WHOLE_SIZE;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = set;
    write.dstBinding = kBindlessIndexBinding;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.descriptorCount = 1;
    write.pBufferInfo = &buffer_info;
    vkUpdateDescriptorSets(device_->vk_device(), 1, &write, 0, nullptr);
    *out_set = set;
    return base::Status::success();
}

base::Status VulkanCommandList::bind_bindless_sets(VkPipelineBindPoint bind_point) {
    if (device_ == nullptr || !device_->bindless_available() || current_pipeline_ == nullptr ||
        cmd_ == VK_NULL_HANDLE) {
        return base::Status::success();
    }
    if (current_pipeline_->vk_layout() == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_VALIDATION,
                           "vulkan: pipeline layout is unavailable for bindless binding");
    }
    VkDescriptorSet sets[2] = {device_->bindless_descriptor_set(), VK_NULL_HANDLE};
    uint32_t set_count = 1;
    if (bindless_index_buffer_ != nullptr) {
        const base::Status status = materialize_bindless_index_set(&sets[1]);
        if (!status.ok()) {
            return status;
        }
        set_count = 2;
    }
    vkCmdBindDescriptorSets(cmd_, bind_point, current_pipeline_->vk_layout(),
                            kBindlessSetIndex, set_count, sets, 0, nullptr);
    return base::Status::success();
}

base::Status VulkanCommandList::begin() {
    if (device_ == nullptr || cmd_ == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: command buffer is not available");
    }
    VkResult result = vkResetCommandBuffer(cmd_, 0);
    if (result != VK_SUCCESS) {
        return vk_error("vkResetCommandBuffer", result);
    }
    waits_.clear();
    signals_.clear();
    in_render_ = false;
    current_pipeline_ = nullptr;
    clear_binding_state();
    reset_descriptor_pools();
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    result = vkBeginCommandBuffer(cmd_, &begin_info);
    if (result != VK_SUCCESS) {
        return vk_error("vkBeginCommandBuffer", result);
    }
    recording_ = true;
    return base::Status::success();
}

base::Status VulkanCommandList::end() {
    if (device_ == nullptr || cmd_ == VK_NULL_HANDLE || !recording_) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: command buffer is not recording");
    }
    const VkResult result = vkEndCommandBuffer(cmd_);
    recording_ = false;
    if (result != VK_SUCCESS) {
        return vk_error("vkEndCommandBuffer", result);
    }
    return base::Status::success();
}

base::Status VulkanCommandList::reset() {
    if (device_ == nullptr || pool_ == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: command pool is not available");
    }
    const VkResult result = vkResetCommandPool(device_->vk_device(), pool_, 0);
    if (result != VK_SUCCESS) {
        return vk_error("vkResetCommandPool", result);
    }
    waits_.clear();
    signals_.clear();
    recording_ = false;
    in_render_ = false;
    current_pipeline_ = nullptr;
    clear_binding_state();
    reset_descriptor_pools();
    return base::Status::success();
}

void VulkanCommandList::wait_timeline(BackendTimeline* timeline, uint64_t value) {
    auto* vk_timeline = dynamic_cast<VulkanTimeline*>(timeline);
    if (vk_timeline != nullptr) {
        waits_.push_back({vk_timeline, value});
    }
}

void VulkanCommandList::signal_timeline(BackendTimeline* timeline, uint64_t value) {
    auto* vk_timeline = dynamic_cast<VulkanTimeline*>(timeline);
    if (vk_timeline != nullptr) {
        signals_.push_back({vk_timeline, value});
    }
}

void VulkanCommandList::barrier(const BackendBarrierOp& op) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE) {
        return;
    }
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    if (op.resource == nullptr) {
        VkMemoryBarrier2 memory_barrier{};
        memory_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        memory_barrier.srcStageMask = to_vk_stage(op.before_stage);
        memory_barrier.srcAccessMask = to_vk_access(op.before_access);
        memory_barrier.dstStageMask = to_vk_stage(op.after_stage);
        memory_barrier.dstAccessMask = to_vk_access(op.after_access);
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &memory_barrier;
        vkCmdPipelineBarrier2(cmd_, &dependency);
        return;
    }
    auto* resource = static_cast<VulkanResource*>(op.resource);
    if (resource->vk_buffer() != VK_NULL_HANDLE) {
        VkBufferMemoryBarrier2 buffer_barrier{};
        buffer_barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
        buffer_barrier.srcStageMask = to_vk_stage(op.before_stage);
        buffer_barrier.srcAccessMask = to_vk_access(op.before_access);
        buffer_barrier.dstStageMask = to_vk_stage(op.after_stage);
        buffer_barrier.dstAccessMask = to_vk_access(op.after_access);
        buffer_barrier.srcQueueFamilyIndex = op.src_queue_family;
        buffer_barrier.dstQueueFamilyIndex = op.dst_queue_family;
        buffer_barrier.buffer = resource->vk_buffer();
        buffer_barrier.offset = op.buffer_offset;
        buffer_barrier.size =
            op.buffer_size == 0 ? VK_WHOLE_SIZE : static_cast<VkDeviceSize>(op.buffer_size);
        dependency.bufferMemoryBarrierCount = 1;
        dependency.pBufferMemoryBarriers = &buffer_barrier;
        vkCmdPipelineBarrier2(cmd_, &dependency);
        return;
    }
    if (resource->vk_image() != VK_NULL_HANDLE) {
        VkImageMemoryBarrier2 image_barrier{};
        image_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        image_barrier.srcStageMask = to_vk_stage(op.before_stage);
        image_barrier.srcAccessMask = to_vk_access(op.before_access);
        image_barrier.dstStageMask = to_vk_stage(op.after_stage);
        image_barrier.dstAccessMask = to_vk_access(op.after_access);
        image_barrier.oldLayout = to_vk_layout(op.old_layout);
        image_barrier.newLayout = to_vk_layout(op.new_layout);
        image_barrier.srcQueueFamilyIndex = op.src_queue_family;
        image_barrier.dstQueueFamilyIndex = op.dst_queue_family;
        image_barrier.image = resource->vk_image();
        image_barrier.subresourceRange.aspectMask = resource->aspect_mask();
        image_barrier.subresourceRange.baseMipLevel = op.base_mip_level;
        image_barrier.subresourceRange.levelCount =
            op.level_count == 0 ? VK_REMAINING_MIP_LEVELS : op.level_count;
        image_barrier.subresourceRange.baseArrayLayer = op.base_array_layer;
        image_barrier.subresourceRange.layerCount =
            op.layer_count == 0 ? VK_REMAINING_ARRAY_LAYERS : op.layer_count;
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &image_barrier;
        vkCmdPipelineBarrier2(cmd_, &dependency);
    }
}

void VulkanCommandList::set_bindless_indices(BackendResource* index_buffer, uint64_t offset,
                                             uint32_t root_constant_offset) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE) {
        return;
    }
    bindless_index_buffer_ = static_cast<VulkanResource*>(index_buffer);
    bindless_index_offset_ = offset;
    bindless_root_constant_offset_ = root_constant_offset;
}

void VulkanCommandList::bind_texture(uint32_t slot, BackendResource* resource) {
    if (slot < bound_textures_.size()) {
        bound_textures_[slot] = static_cast<VulkanResource*>(resource);
    }
}

void VulkanCommandList::bind_sampler(uint32_t slot, BackendResource* resource) {
    if (slot < bound_samplers_.size()) {
        bound_samplers_[slot] = static_cast<VulkanResource*>(resource);
    }
}

void VulkanCommandList::bind_buffer(uint32_t slot, BackendResource* resource) {
    if (slot < bound_buffers_.size()) {
        bound_buffers_[slot] = static_cast<VulkanResource*>(resource);
    }
}

base::Status VulkanCommandList::execute_indirect(BackendResource* commands,
                                                 uint64_t commands_offset,
                                                 BackendResource* count,
                                                 uint64_t count_offset, uint32_t max_count,
                                                 uint32_t command_type) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: command buffer is not recording");
    }
    auto* command_buffer = static_cast<VulkanResource*>(commands);
    if (command_buffer == nullptr || command_buffer->vk_buffer() == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_INVALID_ARGUMENT,
                           "vulkan: indirect commands buffer is invalid");
    }
    if (command_type == RHI_INDIRECT_COMMAND_DRAW) {
        if (current_pipeline_ == nullptr || current_pipeline_->is_compute()) {
            return make_status(RHI_ERR_VALIDATION,
                               "vulkan: indirect draw requires a bound graphics pipeline");
        }
        if (!in_render_) {
            return make_status(RHI_ERR_VALIDATION,
                               "vulkan: indirect draw must be recorded inside a render pass");
        }
        const base::Status bind_status = bind_bindless_sets(VK_PIPELINE_BIND_POINT_GRAPHICS);
        if (!bind_status.ok()) {
            return bind_status;
        }
        VulkanResource* count_buffer = static_cast<VulkanResource*>(count);
        if (count_buffer != nullptr && count_buffer->vk_buffer() != VK_NULL_HANDLE) {
            if (!device_->draw_indirect_count()) {
                return make_status(RHI_ERR_UNSUPPORTED,
                                   "vulkan: drawIndirectCount is not enabled");
            }
            vkCmdDrawIndirectCount(cmd_, command_buffer->vk_buffer(),
                                   static_cast<VkDeviceSize>(commands_offset),
                                   count_buffer->vk_buffer(),
                                   static_cast<VkDeviceSize>(count_offset), max_count,
                                   sizeof(rhi_indirect_draw_vk_t));
        } else {
            for (uint32_t i = 0; i < max_count; ++i) {
                vkCmdDrawIndirect(
                    cmd_, command_buffer->vk_buffer(),
                    static_cast<VkDeviceSize>(commands_offset) +
                        static_cast<VkDeviceSize>(i) * sizeof(rhi_indirect_draw_vk_t),
                    1, sizeof(rhi_indirect_draw_vk_t));
            }
        }
        return base::Status::success();
    }
    if (current_pipeline_ == nullptr || !current_pipeline_->is_compute()) {
        return make_status(RHI_ERR_VALIDATION,
                           "vulkan: indirect dispatch requires a bound compute pipeline");
    }
    if (count != nullptr) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           "vulkan: indirect dispatch count_buffer is not supported");
    }
    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
    const base::Status status = materialize_descriptor_set(current_pipeline_, &descriptor_set);
    if (!status.ok()) {
        return status;
    }
    if (descriptor_set != VK_NULL_HANDLE) {
        vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE,
                                current_pipeline_->vk_layout(), 0, 1, &descriptor_set, 0,
                                nullptr);
    }
    const base::Status bind_status = bind_bindless_sets(VK_PIPELINE_BIND_POINT_COMPUTE);
    if (!bind_status.ok()) {
        return bind_status;
    }
    for (uint32_t i = 0; i < max_count; ++i) {
        vkCmdDispatchIndirect(
            cmd_, command_buffer->vk_buffer(),
            static_cast<VkDeviceSize>(commands_offset) +
                static_cast<VkDeviceSize>(i) * sizeof(rhi_indirect_dispatch_vk_t));
    }
    return base::Status::success();
}

void VulkanCommandList::write_timestamp(BackendQueryPool* pool, uint32_t index) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || pool == nullptr) {
        return;
    }
    auto* query_pool = static_cast<VulkanQueryPool*>(pool);
    vkCmdWriteTimestamp2(cmd_, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, query_pool->vk_pool(),
                         index);
}

void VulkanCommandList::begin_marker(const char* name, uint32_t color) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || device_ == nullptr ||
        !device_->debug_utils() || device_->cmd_begin_label() == nullptr) {
        return;
    }
    VkDebugUtilsLabelEXT label{};
    label.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
    label.pLabelName = name != nullptr ? name : "";
    color_to_float(color, label.color);
    device_->cmd_begin_label()(cmd_, &label);
}

void VulkanCommandList::end_marker() {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || device_ == nullptr ||
        !device_->debug_utils() || device_->cmd_end_label() == nullptr) {
        return;
    }
    device_->cmd_end_label()(cmd_);
}

void VulkanCommandList::marker_msg(const char* msg, uint32_t color) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || device_ == nullptr ||
        !device_->debug_utils() || device_->cmd_insert_label() == nullptr) {
        return;
    }
    VkDebugUtilsLabelEXT label{};
    label.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
    label.pLabelName = msg != nullptr ? msg : "";
    color_to_float(color, label.color);
    device_->cmd_insert_label()(cmd_, &label);
}

void VulkanCommandList::begin_render(BackendResource* color_texture,
                                     BackendResource* depth_texture, uint32_t load_op,
                                     const float clear_color[4], uint32_t depth_load_op,
                                     float clear_depth, uint32_t clear_stencil, uint32_t width,
                                     uint32_t height) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || color_texture == nullptr) {
        return;
    }
    auto* resource = static_cast<VulkanResource*>(color_texture);
    VkClearValue clear{};
    clear.color.float32[0] = clear_color[0];
    clear.color.float32[1] = clear_color[1];
    clear.color.float32[2] = clear_color[2];
    clear.color.float32[3] = clear_color[3];

    VkRenderingAttachmentInfo attachment{};
    attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView = resource->vk_image_view();
    attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.loadOp = load_op == RHI_LOAD_OP_CLEAR ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                                     : VK_ATTACHMENT_LOAD_OP_LOAD;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.clearValue = clear;

    VkRenderingAttachmentInfo depth_attachment{};
    const bool has_depth = depth_texture != nullptr;
    bool has_stencil = false;
    if (has_depth) {
        auto* depth = static_cast<VulkanResource*>(depth_texture);
        VkClearValue depth_clear{};
        depth_clear.depthStencil.depth = clear_depth;
        depth_clear.depthStencil.stencil = clear_stencil;
        depth_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depth_attachment.imageView = depth->vk_image_view();
        depth_attachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth_attachment.loadOp = depth_load_op == RHI_LOAD_OP_CLEAR
                                      ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                      : VK_ATTACHMENT_LOAD_OP_LOAD;
        depth_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth_attachment.clearValue = depth_clear;
        has_stencil = depth->vk_format() == VK_FORMAT_D24_UNORM_S8_UINT ||
                      depth->vk_format() == VK_FORMAT_D32_SFLOAT_S8_UINT;
    }

    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea.offset = {0, 0};
    rendering.renderArea.extent = {width, height};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &attachment;
    if (has_depth) {
        rendering.pDepthAttachment = &depth_attachment;
        if (has_stencil) {
            rendering.pStencilAttachment = &depth_attachment;
        }
    }
    vkCmdBeginRendering(cmd_, &rendering);

    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = static_cast<float>(width);
    viewport.height = static_cast<float>(height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(cmd_, 0, 1, &viewport);
    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = {width, height};
    vkCmdSetScissor(cmd_, 0, 1, &scissor);
    in_render_ = true;
    current_pipeline_ = nullptr;
}

void VulkanCommandList::end_render() {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || !in_render_) {
        return;
    }
    vkCmdEndRendering(cmd_);
    in_render_ = false;
    current_pipeline_ = nullptr;
}

void VulkanCommandList::set_viewport(const rhi_viewport_t& viewport) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || !in_render_) {
        return;
    }
    VkViewport vk_viewport{};
    vk_viewport.x = viewport.x;
    vk_viewport.y = viewport.y;
    vk_viewport.width = viewport.width;
    vk_viewport.height = viewport.height;
    vk_viewport.minDepth = viewport.min_depth;
    vk_viewport.maxDepth = viewport.max_depth;
    vkCmdSetViewport(cmd_, 0, 1, &vk_viewport);
}

void VulkanCommandList::set_scissor(const rhi_scissor_t& scissor) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || !in_render_) {
        return;
    }
    VkRect2D vk_scissor{};
    vk_scissor.offset = {scissor.x, scissor.y};
    vk_scissor.extent = {scissor.width, scissor.height};
    vkCmdSetScissor(cmd_, 0, 1, &vk_scissor);
}

void VulkanCommandList::bind_pipeline(BackendPipeline* pipeline) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || pipeline == nullptr) {
        return;
    }
    auto* vk_pipeline = static_cast<VulkanPipeline*>(pipeline);
    current_pipeline_ = vk_pipeline;
    vkCmdBindPipeline(cmd_, vk_pipeline->is_compute() ? VK_PIPELINE_BIND_POINT_COMPUTE
                                                      : VK_PIPELINE_BIND_POINT_GRAPHICS,
                      vk_pipeline->vk_pipeline());
}

void VulkanCommandList::bind_vertex_buffer(BackendResource* buffer, uint64_t offset) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || buffer == nullptr) {
        return;
    }
    auto* resource = static_cast<VulkanResource*>(buffer);
    VkBuffer vk_buffer = resource->vk_buffer();
    const VkDeviceSize vk_offset = static_cast<VkDeviceSize>(offset);
    vkCmdBindVertexBuffers(cmd_, 0, 1, &vk_buffer, &vk_offset);
}

void VulkanCommandList::bind_index_buffer(BackendResource* buffer, uint64_t offset,
                                          uint32_t index_type) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || buffer == nullptr) {
        return;
    }
    auto* resource = static_cast<VulkanResource*>(buffer);
    const VkIndexType vk_type = index_type == RHI_INDEX_TYPE_UINT32 ? VK_INDEX_TYPE_UINT32
                                                                    : VK_INDEX_TYPE_UINT16;
    vkCmdBindIndexBuffer(cmd_, resource->vk_buffer(), static_cast<VkDeviceSize>(offset), vk_type);
}

void VulkanCommandList::push_constants(uint32_t stage_mask, uint32_t offset, uint32_t size,
                                       const void* data) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || current_pipeline_ == nullptr || data == nullptr) {
        return;
    }
    vkCmdPushConstants(cmd_, current_pipeline_->vk_layout(), to_vk_shader_stages(stage_mask),
                       offset, size, data);
}

void VulkanCommandList::draw(uint32_t vertex_count, uint32_t instance_count,
                             uint32_t first_vertex, uint32_t first_instance) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || !in_render_) {
        return;
    }
    if (!bind_bindless_sets(VK_PIPELINE_BIND_POINT_GRAPHICS).ok()) {
        return;
    }
    vkCmdDraw(cmd_, vertex_count, instance_count, first_vertex, first_instance);
}

void VulkanCommandList::draw_indexed(uint32_t index_count, uint32_t instance_count,
                                     uint32_t first_index, int32_t vertex_offset,
                                     uint32_t first_instance) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || !in_render_) {
        return;
    }
    if (!bind_bindless_sets(VK_PIPELINE_BIND_POINT_GRAPHICS).ok()) {
        return;
    }
    vkCmdDrawIndexed(cmd_, index_count, instance_count, first_index, vertex_offset,
                     first_instance);
}

base::Status VulkanCommandList::dispatch(uint32_t group_count_x, uint32_t group_count_y,
                                         uint32_t group_count_z) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: command buffer is not recording");
    }
    if (current_pipeline_ == nullptr || !current_pipeline_->is_compute()) {
        return make_status(RHI_ERR_VALIDATION,
                           "vulkan: dispatch requires a bound compute pipeline");
    }
    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
    const base::Status status = materialize_descriptor_set(current_pipeline_, &descriptor_set);
    if (!status.ok()) {
        return status;
    }
    if (descriptor_set != VK_NULL_HANDLE) {
        vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE,
                                current_pipeline_->vk_layout(), 0, 1, &descriptor_set, 0,
                                nullptr);
    }
    const base::Status bind_status = bind_bindless_sets(VK_PIPELINE_BIND_POINT_COMPUTE);
    if (!bind_status.ok()) {
        return bind_status;
    }
    vkCmdDispatch(cmd_, group_count_x, group_count_y, group_count_z);
    return base::Status::success();
}

void VulkanCommandList::copy_texture_to_buffer(BackendResource* texture, BackendResource* buffer,
                                               uint64_t buffer_offset) {
    if (!recording_ || cmd_ == VK_NULL_HANDLE || texture == nullptr || buffer == nullptr ||
        in_render_) {
        return;
    }
    auto* vk_texture = static_cast<VulkanResource*>(texture);
    auto* vk_buffer = static_cast<VulkanResource*>(buffer);
    if (vk_texture->vk_image() == VK_NULL_HANDLE || vk_buffer->vk_buffer() == VK_NULL_HANDLE) {
        return;
    }
    const rhi_resource_info_t info = vk_texture->info();
    VkBufferImageCopy region{};
    region.bufferOffset = static_cast<VkDeviceSize>(buffer_offset);
    region.bufferRowLength = 0;
    region.bufferImageHeight = 0;
    region.imageSubresource.aspectMask = vk_texture->aspect_mask();
    region.imageSubresource.mipLevel = 0;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount = 1;
    region.imageOffset = {0, 0, 0};
    region.imageExtent = {info.width, info.height, 1};
    vkCmdCopyImageToBuffer(cmd_, vk_texture->vk_image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           vk_buffer->vk_buffer(), 1, &region);
}

}  // namespace rookie::rhi::vk
