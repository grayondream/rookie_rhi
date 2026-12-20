#include "backends/vulkan/vulkan_internal.h"

#include <algorithm>
#include <cstdint>
#include <string>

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

VkFormat to_vk_format(uint32_t format) {
    switch (format) {
        case RHI_FORMAT_R8_UNORM:
            return VK_FORMAT_R8_UNORM;
        case RHI_FORMAT_R8_SNORM:
            return VK_FORMAT_R8_SNORM;
        case RHI_FORMAT_R8_UINT:
            return VK_FORMAT_R8_UINT;
        case RHI_FORMAT_RG8_UNORM:
            return VK_FORMAT_R8G8_UNORM;
        case RHI_FORMAT_RG8_SNORM:
            return VK_FORMAT_R8G8_SNORM;
        case RHI_FORMAT_RG8_UINT:
            return VK_FORMAT_R8G8_UINT;
        case RHI_FORMAT_RGBA8_UNORM:
            return VK_FORMAT_R8G8B8A8_UNORM;
        case RHI_FORMAT_RGBA8_SRGB:
            return VK_FORMAT_R8G8B8A8_SRGB;
        case RHI_FORMAT_BGRA8_UNORM:
            return VK_FORMAT_B8G8R8A8_UNORM;
        case RHI_FORMAT_BGRA8_SRGB:
            return VK_FORMAT_B8G8R8A8_SRGB;
        case RHI_FORMAT_RGBA16_UNORM:
            return VK_FORMAT_R16G16B16A16_UNORM;
        case RHI_FORMAT_RGBA16_FLOAT:
            return VK_FORMAT_R16G16B16A16_SFLOAT;
        case RHI_FORMAT_R32_FLOAT:
            return VK_FORMAT_R32_SFLOAT;
        case RHI_FORMAT_RG16_FLOAT:
            return VK_FORMAT_R16G16_SFLOAT;
        case RHI_FORMAT_RGBA32_FLOAT:
            return VK_FORMAT_R32G32B32A32_SFLOAT;
        case RHI_FORMAT_D32_FLOAT:
            return VK_FORMAT_D32_SFLOAT;
        case RHI_FORMAT_D24_UNORM_S8_UINT:
            return VK_FORMAT_D24_UNORM_S8_UINT;
        default:
            return VK_FORMAT_UNDEFINED;
    }
}

VkImageUsageFlags to_vk_image_usage(uint32_t usage) {
    VkImageUsageFlags flags = 0;
    if ((usage & RHI_USAGE_SAMPLED) != 0u) {
        flags |= VK_IMAGE_USAGE_SAMPLED_BIT;
    }
    if ((usage & RHI_USAGE_STORAGE) != 0u) {
        flags |= VK_IMAGE_USAGE_STORAGE_BIT;
    }
    if ((usage & RHI_USAGE_COLOR_ATTACHMENT) != 0u) {
        flags |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    if ((usage & RHI_USAGE_DEPTH_STENCIL) != 0u) {
        flags |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    }
    if ((usage & RHI_USAGE_TRANSFER_SRC) != 0u) {
        flags |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    if ((usage & RHI_USAGE_TRANSFER_DST) != 0u) {
        flags |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }
    return flags;
}

VkBufferUsageFlags to_vk_buffer_usage(uint32_t usage) {
    VkBufferUsageFlags flags = 0;
    if ((usage & RHI_USAGE_VERTEX) != 0u) {
        flags |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    }
    if ((usage & RHI_USAGE_INDEX) != 0u) {
        flags |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    }
    if ((usage & RHI_USAGE_UNIFORM) != 0u) {
        flags |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    }
    if ((usage & RHI_USAGE_STORAGE) != 0u) {
        flags |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    }
    if ((usage & RHI_USAGE_INDIRECT) != 0u) {
        flags |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    }
    if ((usage & RHI_USAGE_TRANSFER_SRC) != 0u) {
        flags |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    }
    if ((usage & RHI_USAGE_TRANSFER_DST) != 0u) {
        flags |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    }
    if ((usage & RHI_USAGE_SAMPLED) != 0u) {
        flags |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    }
    if (flags == 0) {
        flags = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    }
    return flags;
}

VkImageAspectFlags to_vk_aspect(VkFormat format) {
    switch (format) {
        case VK_FORMAT_D32_SFLOAT:
        case VK_FORMAT_D32_SFLOAT_S8_UINT:
            return VK_IMAGE_ASPECT_DEPTH_BIT;
        case VK_FORMAT_D24_UNORM_S8_UINT:
            return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        default:
            return VK_IMAGE_ASPECT_COLOR_BIT;
    }
}

VkSampleCountFlagBits to_vk_samples(uint32_t count) {
    switch (count) {
        case 2:
            return VK_SAMPLE_COUNT_2_BIT;
        case 4:
            return VK_SAMPLE_COUNT_4_BIT;
        case 8:
            return VK_SAMPLE_COUNT_8_BIT;
        default:
            return VK_SAMPLE_COUNT_1_BIT;
    }
}

VkImageCreateInfo make_image_info(const rhi_texture_desc_t& desc, bool aliasable,
                                  bool external) {
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = desc.depth > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    info.format = to_vk_format(desc.format);
    info.extent.width = desc.width;
    info.extent.height = desc.height;
    info.extent.depth = desc.depth;
    info.mipLevels = desc.mip_levels;
    info.arrayLayers = desc.array_layers;
    info.samples = to_vk_samples(desc.sample_count);
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = to_vk_image_usage(desc.usage);
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (aliasable) {
        info.flags |= VK_IMAGE_CREATE_ALIAS_BIT;
    }
    if (external) {
        info.flags |= VK_IMAGE_CREATE_ALIAS_BIT;
    }
    return info;
}

}  // namespace

VulkanMemory::VulkanMemory(VulkanDevice* device, VulkanMemoryAllocation allocation,
                           uint32_t memory_type, uint32_t flags)
    : device_(device), allocation_(allocation), memory_type_(memory_type), flags_(flags) {}

VulkanMemory::~VulkanMemory() {
    if (allocation_.memory != VK_NULL_HANDLE && device_ != nullptr) {
        vkFreeMemory(device_->vk_device(), allocation_.memory, nullptr);
    }
}

VulkanResource::VulkanResource(VulkanDevice* device, uint32_t kind) : device_(device), kind_(kind) {
    info_.struct_size = sizeof(rhi_resource_info_t);
    info_.kind = kind;
}

VulkanResource::~VulkanResource() {
    if (device_ == nullptr) {
        return;
    }
    VkDevice vk = device_->vk_device();
    if (sampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(vk, sampler_, nullptr);
    }
    if (image_view_ != VK_NULL_HANDLE) {
        vkDestroyImageView(vk, image_view_, nullptr);
    }
    if (buffer_ != VK_NULL_HANDLE) {
        vkDestroyBuffer(vk, buffer_, nullptr);
    }
    if (image_ != VK_NULL_HANDLE) {
        vkDestroyImage(vk, image_, nullptr);
    }
    if (memory_ != VK_NULL_HANDLE && owns_memory_) {
        vkFreeMemory(vk, memory_, nullptr);
    }
}

uint32_t VulkanResource::aspect_mask() const {
    switch (vk_format_) {
        case VK_FORMAT_D32_SFLOAT:
        case VK_FORMAT_D32_SFLOAT_S8_UINT:
            return VK_IMAGE_ASPECT_DEPTH_BIT;
        case VK_FORMAT_D24_UNORM_S8_UINT:
            return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        default:
            return VK_IMAGE_ASPECT_COLOR_BIT;
    }
}

base::Status VulkanResource::map(uint64_t offset, uint64_t size, void** out_ptr) {
    if (memory_ == VK_NULL_HANDLE || device_ == nullptr) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: resource is not host visible");
    }
    if (mapped_) {
        return base::Status::error(base::ErrorCode::kAlreadyExists, "buffer is already mapped");
    }
    void* ptr = nullptr;
    const VkResult result = vkMapMemory(device_->vk_device(), memory_, memory_offset_ + offset,
                                        static_cast<VkDeviceSize>(size), 0, &ptr);
    if (result != VK_SUCCESS) {
        return vk_error("vkMapMemory", result);
    }
    if (!host_coherent_) {
        VkMappedMemoryRange range{};
        range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
        range.memory = memory_;
        range.offset = 0;
        range.size = VK_WHOLE_SIZE;
        vkInvalidateMappedMemoryRanges(device_->vk_device(), 1, &range);
    }
    mapped_ = true;
    mapped_ptr_ = ptr;
    map_offset_ = offset;
    map_size_ = size;
    *out_ptr = ptr;
    return base::Status::success();
}

void VulkanResource::unmap() {
    if (!mapped_ || memory_ == VK_NULL_HANDLE || device_ == nullptr) {
        return;
    }
    if (!host_coherent_) {
        VkMappedMemoryRange range{};
        range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
        range.memory = memory_;
        range.offset = 0;
        range.size = VK_WHOLE_SIZE;
        vkFlushMappedMemoryRanges(device_->vk_device(), 1, &range);
    }
    vkUnmapMemory(device_->vk_device(), memory_);
    mapped_ = false;
    mapped_ptr_ = nullptr;
    map_offset_ = 0;
    map_size_ = 0;
}

base::Status VulkanResource::bindless_write(uint32_t /*slot*/, uint32_t /*kind*/) {
    // Descriptor writes are attached to pipeline binding in future pipeline support; the logical
    // slot allocation is tracked by the core layer.
    return base::Status::success();
}

base::Status VulkanResource::export_external(uint32_t handle_type,
                                             rhi_external_memory_desc_t* out) {
#if defined(__unix__) || defined(__APPLE__)
    if (device_ == nullptr || memory_ == VK_NULL_HANDLE) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: resource has no exportable memory");
    }
    if (handle_type != RHI_HANDLE_VULKAN_FD || !device_->external_memory_fd() ||
        device_->get_memory_fd() == nullptr) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           "external:handle export unsupported on vulkan");
    }
    VkMemoryGetFdInfoKHR fd_info{};
    fd_info.sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR;
    fd_info.memory = memory_;
    fd_info.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
    int fd = -1;
    const VkResult result =
        device_->get_memory_fd()(device_->vk_device(), &fd_info, &fd);
    if (result != VK_SUCCESS) {
        return vk_error("vkGetMemoryFdKHR", result);
    }
    if (fd < 0) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: vkGetMemoryFdKHR returned invalid fd");
    }
    out->native_handle = reinterpret_cast<void*>(static_cast<intptr_t>(fd));
    out->handle_type = handle_type;
    out->plane_index = 0;
    out->external_fence = nullptr;
    out->wait_value = 0;
    out->plane.struct_size = sizeof(rhi_plane_layout_t);
    out->plane.width = info_.width;
    out->plane.height = info_.height;
    out->plane.format = info_.format;
    out->plane.row_pitch = 0;
    out->plane.plane_offset = 0;
    out->plane.reserved0 = 0;
    out->plane.modifier = 0;
    return base::Status::success();
#else
    (void)handle_type;
    (void)out;
    return make_status(RHI_ERR_UNSUPPORTED, "external:fd export unsupported on this platform");
#endif
}

base::Result<BackendMemoryRequirements> VulkanDevice::texture_memory_requirements(
    const rhi_texture_desc_t& desc) {
    const VkImageCreateInfo info = make_image_info(desc, true, false);
    if (info.format == VK_FORMAT_UNDEFINED || info.usage == 0) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: unsupported texture format/usage");
    }
    VkImage image = VK_NULL_HANDLE;
    VkResult result = vkCreateImage(device_, &info, nullptr, &image);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateImage", result);
    }
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device_, image, &requirements);
    vkDestroyImage(device_, image, nullptr);
    BackendMemoryRequirements out{};
    out.size = requirements.size;
    out.alignment = requirements.alignment;
    out.memory_type = RHI_MEMORY_DEVICE_LOCAL;
    return out;
}

base::Result<BackendMemoryRequirements> VulkanDevice::buffer_memory_requirements(
    const rhi_buffer_desc_t& desc) {
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = desc.size;
    info.usage = to_vk_buffer_usage(desc.usage);
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buffer = VK_NULL_HANDLE;
    const VkResult result = vkCreateBuffer(device_, &info, nullptr, &buffer);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateBuffer", result);
    }
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device_, buffer, &requirements);
    vkDestroyBuffer(device_, buffer, nullptr);
    BackendMemoryRequirements out{};
    out.size = requirements.size;
    out.alignment = requirements.alignment;
    out.memory_type = (desc.memory_type == RHI_MEMORY_HOST_VISIBLE ||
                       (desc.usage & RHI_USAGE_HOST_MAPPED) != 0u)
                          ? RHI_MEMORY_HOST_VISIBLE
                          : RHI_MEMORY_DEVICE_LOCAL;
    return out;
}

base::Result<std::unique_ptr<BackendResource>> VulkanDevice::create_texture(
    const rhi_texture_desc_t& desc, BackendMemory* alias_memory, uint64_t offset) {
    const bool external = (desc.flags & RHI_TEXTURE_SHARE_EXTERNAL) != 0u;
    if (external && !external_memory_fd_) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           "vulkan: external memory sharing is not supported");
    }
    VkImageCreateInfo info = make_image_info(desc, alias_memory != nullptr, external);
    if (info.format == VK_FORMAT_UNDEFINED || info.usage == 0) {
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: unsupported texture format/usage");
    }
    VkExternalMemoryImageCreateInfo external_info{};
    if (external) {
        external_info.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
        external_info.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
        info.pNext = &external_info;
    }
    VkImage image = VK_NULL_HANDLE;
    VkResult result = vkCreateImage(device_, &info, nullptr, &image);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateImage", result);
    }
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device_, image, &requirements);

    VkDeviceMemory memory = VK_NULL_HANDLE;
    bool owns_memory = false;
    uint64_t memory_offset = 0;
    if (alias_memory != nullptr) {
        auto* vk_memory = dynamic_cast<VulkanMemory*>(alias_memory);
        if (vk_memory == nullptr) {
            vkDestroyImage(device_, image, nullptr);
            return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: invalid alias memory object");
        }
        if (offset % requirements.alignment != 0 || offset > vk_memory->size() ||
            requirements.size > vk_memory->size() - offset) {
            vkDestroyImage(device_, image, nullptr);
            return make_status(RHI_ERR_INVALID_ARGUMENT,
                               "vulkan: alias offset/size does not fit memory object");
        }
        result = vkBindImageMemory(device_, image, vk_memory->vk_memory(), offset);
        if (result != VK_SUCCESS) {
            vkDestroyImage(device_, image, nullptr);
            return vk_error("vkBindImageMemory", result);
        }
        memory = vk_memory->vk_memory();
        memory_offset = offset;
    } else {
        auto allocation = allocate_memory(requirements, RHI_MEMORY_DEVICE_LOCAL, desc.flags);
        if (!allocation.ok()) {
            vkDestroyImage(device_, image, nullptr);
            return allocation.status();
        }
        memory = allocation.value().memory;
        owns_memory = true;
        result = vkBindImageMemory(device_, image, memory, 0);
        if (result != VK_SUCCESS) {
            vkFreeMemory(device_, memory, nullptr);
            vkDestroyImage(device_, image, nullptr);
            return vk_error("vkBindImageMemory", result);
        }
    }

    auto resource = std::make_unique<VulkanResource>(this, RHI_RESOURCE_TEXTURE);
    resource->image_ = image;
    resource->memory_ = memory;
    resource->owns_memory_ = owns_memory;
    resource->memory_offset_ = memory_offset;
    resource->vk_format_ = info.format;
    resource->usage_ = desc.usage;
    resource->flags_ = desc.flags;
    resource->device_size_ = requirements.size;
    resource->external_ = external;
    resource->info_.kind = RHI_RESOURCE_TEXTURE;
    resource->info_.size_bytes = requirements.size;
    resource->info_.format = desc.format;
    resource->info_.width = desc.width;
    resource->info_.height = desc.height;
    resource->info_.depth = desc.depth;
    resource->info_.plane_group = desc.plane_group;

    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = image;
    view_info.viewType = desc.depth > 1
                             ? VK_IMAGE_VIEW_TYPE_3D
                             : (desc.array_layers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY
                                                      : VK_IMAGE_VIEW_TYPE_2D);
    view_info.format = info.format;
    view_info.subresourceRange.aspectMask = to_vk_aspect(info.format);
    view_info.subresourceRange.baseMipLevel = 0;
    view_info.subresourceRange.levelCount = desc.mip_levels;
    view_info.subresourceRange.baseArrayLayer = 0;
    view_info.subresourceRange.layerCount = desc.array_layers;
    result = vkCreateImageView(device_, &view_info, nullptr, &resource->image_view_);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateImageView", result);
    }

    std::unique_ptr<BackendResource> out = std::move(resource);
    return out;
}

base::Result<std::unique_ptr<BackendResource>> VulkanDevice::create_buffer(
    const rhi_buffer_desc_t& desc, BackendMemory* alias_memory, uint64_t offset) {
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = desc.size;
    info.usage = to_vk_buffer_usage(desc.usage);
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkResult result = vkCreateBuffer(device_, &info, nullptr, &buffer);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateBuffer", result);
    }
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device_, buffer, &requirements);
    VkDeviceMemory memory = VK_NULL_HANDLE;
    bool owns_memory = false;
    uint64_t memory_offset = 0;
    bool host_visible = false;
    bool host_coherent = true;
    const uint32_t rhi_mem_type = (desc.memory_type == RHI_MEMORY_HOST_VISIBLE ||
                                   (desc.usage & RHI_USAGE_HOST_MAPPED) != 0u)
                                      ? RHI_MEMORY_HOST_VISIBLE
                                      : RHI_MEMORY_DEVICE_LOCAL;
    if (alias_memory != nullptr) {
        auto* vk_memory = dynamic_cast<VulkanMemory*>(alias_memory);
        if (vk_memory == nullptr) {
            vkDestroyBuffer(device_, buffer, nullptr);
            return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: invalid alias memory object");
        }
        if (offset % requirements.alignment != 0 || offset > vk_memory->size() ||
            requirements.size > vk_memory->size() - offset) {
            vkDestroyBuffer(device_, buffer, nullptr);
            return make_status(RHI_ERR_INVALID_ARGUMENT,
                               "vulkan: alias offset/size does not fit memory object");
        }
        result = vkBindBufferMemory(device_, buffer, vk_memory->vk_memory(), offset);
        if (result != VK_SUCCESS) {
            vkDestroyBuffer(device_, buffer, nullptr);
            return vk_error("vkBindBufferMemory", result);
        }
        memory = vk_memory->vk_memory();
        memory_offset = offset;
        host_visible = vk_memory->host_visible();
        host_coherent = vk_memory->host_coherent();
    } else {
        auto allocation = allocate_memory(requirements, rhi_mem_type, 0);
        if (!allocation.ok()) {
            vkDestroyBuffer(device_, buffer, nullptr);
            return allocation.status();
        }
        memory = allocation.value().memory;
        owns_memory = true;
        host_visible = allocation.value().host_visible;
        host_coherent = allocation.value().property_flags != 0 &&
                        (allocation.value().property_flags &
                         VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0u;
        result = vkBindBufferMemory(device_, buffer, memory, 0);
        if (result != VK_SUCCESS) {
            vkFreeMemory(device_, memory, nullptr);
            vkDestroyBuffer(device_, buffer, nullptr);
            return vk_error("vkBindBufferMemory", result);
        }
    }
    auto resource = std::make_unique<VulkanResource>(this, RHI_RESOURCE_BUFFER);
    resource->buffer_ = buffer;
    resource->memory_ = memory;
    resource->owns_memory_ = owns_memory;
    resource->memory_offset_ = memory_offset;
    resource->usage_ = desc.usage;
    resource->flags_ = 0;
    resource->device_size_ = requirements.size;
    resource->host_visible_ = host_visible;
    resource->host_coherent_ = host_coherent;
    resource->info_.kind = RHI_RESOURCE_BUFFER;
    resource->info_.size_bytes = desc.size;
    resource->info_.format = 0;
    resource->info_.width = 0;
    resource->info_.height = 0;
    resource->info_.depth = 0;
    resource->info_.plane_group = 0;
    std::unique_ptr<BackendResource> out = std::move(resource);
    return out;
}

base::Result<std::unique_ptr<BackendResource>> VulkanDevice::import_texture(
    const rhi_external_memory_desc_t& desc, uint32_t usage, uint32_t /*color_space*/) {
    if (desc.handle_type != RHI_HANDLE_VULKAN_FD || !external_memory_fd_) {
        return make_status(RHI_ERR_UNSUPPORTED,
                           "external:handle import unsupported on vulkan");
    }
#if defined(__unix__) || defined(__APPLE__)
    if (desc.plane.width == 0 || desc.plane.height == 0) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: invalid external image extent");
    }
    const int fd = static_cast<int>(reinterpret_cast<intptr_t>(desc.native_handle));
    if (fd < 0) {
        return make_status(RHI_ERR_INVALID_ARGUMENT, "vulkan: invalid external fd");
    }
    const int dup_fd = dup(fd);
    if (dup_fd < 0) {
        return make_status(RHI_ERR_BACKEND, "vulkan: dup(external fd) failed");
    }
    VkExternalMemoryImageCreateInfo external_info{};
    external_info.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
    external_info.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;

    const VkFormat format = to_vk_format(desc.plane.format);
    if (format == VK_FORMAT_UNDEFINED) {
        close(dup_fd);
        return make_status(RHI_ERR_UNSUPPORTED, "vulkan: unsupported external image format");
    }
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.pNext = &external_info;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent.width = desc.plane.width;
    info.extent.height = desc.plane.height;
    info.extent.depth = 1;
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = to_vk_image_usage(usage);
    if (info.usage == 0) {
        info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage image = VK_NULL_HANDLE;
    VkResult result = vkCreateImage(device_, &info, nullptr, &image);
    if (result != VK_SUCCESS) {
        close(dup_fd);
        return vk_error("vkCreateImage", result);
    }
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device_, image, &requirements);

    VkImportMemoryFdInfoKHR import_info{};
    import_info.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR;
    import_info.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
    import_info.fd = dup_fd;
    VkMemoryDedicatedAllocateInfo dedicated{};
    dedicated.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
    dedicated.image = image;
    import_info.pNext = &dedicated;

    VkMemoryAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc_info.pNext = &import_info;
    alloc_info.allocationSize = requirements.size;
    uint32_t memory_type_index = find_memory_type(requirements.memoryTypeBits,
                                                   RHI_MEMORY_DEVICE_LOCAL, 0);
    if (memory_type_index == 0xFFFFFFFFu) {
        vkDestroyImage(device_, image, nullptr);
        close(dup_fd);
        return make_status(RHI_ERR_UNSUPPORTED,
                           "vulkan: no memory type for external image import");
    }
    alloc_info.memoryTypeIndex = memory_type_index;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    result = vkAllocateMemory(device_, &alloc_info, nullptr, &memory);
    if (result != VK_SUCCESS) {
        vkDestroyImage(device_, image, nullptr);
        close(dup_fd);
        return vk_error("vkAllocateMemory(import fd)", result);
    }
    result = vkBindImageMemory(device_, image, memory, 0);
    if (result != VK_SUCCESS) {
        vkFreeMemory(device_, memory, nullptr);
        vkDestroyImage(device_, image, nullptr);
        return vk_error("vkBindImageMemory", result);
    }
    auto resource = std::make_unique<VulkanResource>(this, RHI_RESOURCE_TEXTURE);
    resource->image_ = image;
    resource->memory_ = memory;
    resource->owns_memory_ = true;
    resource->vk_format_ = format;
    resource->usage_ = usage;
    resource->external_ = true;
    resource->device_size_ = requirements.size;
    resource->info_.kind = RHI_RESOURCE_TEXTURE;
    resource->info_.size_bytes = requirements.size;
    resource->info_.format = desc.plane.format;
    resource->info_.width = desc.plane.width;
    resource->info_.height = desc.plane.height;
    resource->info_.depth = 1;
    resource->info_.plane_group = 0;

    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = format;
    view_info.subresourceRange.aspectMask = to_vk_aspect(format);
    view_info.subresourceRange.baseMipLevel = 0;
    view_info.subresourceRange.levelCount = 1;
    view_info.subresourceRange.baseArrayLayer = 0;
    view_info.subresourceRange.layerCount = 1;
    result = vkCreateImageView(device_, &view_info, nullptr, &resource->image_view_);
    if (result != VK_SUCCESS) {
        return vk_error("vkCreateImageView", result);
    }

    std::unique_ptr<BackendResource> out = std::move(resource);
    return out;
#else
    return make_status(RHI_ERR_UNSUPPORTED,
                       "external:fd import unsupported on this platform");
#endif
}

}  // namespace rookie::rhi::vk
